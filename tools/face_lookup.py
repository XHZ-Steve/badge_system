"""Local photo index and lookup. Qt sends the camera image over stdin."""

import hashlib
from contextlib import closing
import json
import os
from pathlib import Path
import sqlite3
import sys
import tempfile

import cv2
import numpy as np

DETECTOR = "face_detection_yunet_2023mar.onnx"
RECOGNIZER = "face_recognition_sface_2021dec.onnx"
MIN_SIMILARITY = 0.45
MIN_MARGIN = 0.08
FIELDS = ("id", "name", "department", "class_name", "gender", "boarding", "photo_path")


class FaceError(ValueError):
    pass


class Encoder:
    def __init__(self, models):
        detector, recognizer = (models / name for name in (DETECTOR, RECOGNIZER))
        detector_data, recognizer_data = detector.read_bytes(), recognizer.read_bytes()
        self.version = "1:" + cv2.__version__ + ":" + ":".join(
            hashlib.sha256(data).hexdigest() for data in (detector_data, recognizer_data)
        )
        empty = np.empty(0, np.uint8)
        self.detector = cv2.FaceDetectorYN.create(
            "onnx", np.frombuffer(detector_data, np.uint8), empty, (320, 320)
        )
        self.recognizer = cv2.FaceRecognizerSF.create(
            "onnx", np.frombuffer(recognizer_data, np.uint8), empty
        )

    def encode(self, data):
        image = cv2.imdecode(np.frombuffer(data, np.uint8), cv2.IMREAD_COLOR)
        if image is None:
            raise FaceError("无法读取照片")
        height, width = image.shape[:2]
        scale = min(1.0, 960 / max(height, width))
        if scale < 1:
            image = cv2.resize(image, (max(1, int(width * scale)), max(1, int(height * scale))))
        self.detector.setInputSize((image.shape[1], image.shape[0]))
        _, faces = self.detector.detect(image)
        if faces is None or len(faces) != 1:
            raise FaceError("请使用仅有一张清晰人脸的照片")
        if min(faces[0][2:4]) < 40:
            raise FaceError("人脸太小，请靠近摄像头")
        aligned = self.recognizer.alignCrop(image, faces[0])
        vector = self.recognizer.feature(aligned).ravel()
        norm = np.linalg.norm(vector)
        if not np.isfinite(norm) or norm == 0:
            raise FaceError("无法提取人脸特征")
        return (vector / norm).tolist()


def photos(database):
    with closing(sqlite3.connect(database.resolve().as_uri() + "?mode=ro", uri=True)) as db:
        db.row_factory = sqlite3.Row
        return [dict(row) for row in db.execute(
            "SELECT " + ", ".join(FIELDS) + " FROM students WHERE trim(photo_path) <> ''"
        )]


def update_index(database, encoder):
    index = database.with_name(".face-index.json")
    previous = {}
    try:
        saved = json.loads(index.read_text(encoding="utf-8"))
        if saved["version"] == encoder.version and isinstance(saved["photos"], dict):
            previous = saved["photos"]
    except (OSError, ValueError, KeyError, TypeError):
        pass

    entries = {}
    candidates = []
    skipped = 0
    for student in photos(database):
        path = Path(student.pop("photo_path"))
        if not path.is_absolute():
            path = database.parent / path
        try:
            if path.stat().st_size > 20 * 1024 * 1024:
                raise FaceError("照片过大")
            data = path.read_bytes()
            key = hashlib.sha256(data).hexdigest()
            if key not in entries:
                if key in previous:
                    entries[key] = previous[key]
                cached = entries.get(key)
                if key not in entries or (cached is not None and not valid_vector(cached)):
                    try:
                        entries[key] = encoder.encode(data)
                    except (FaceError, cv2.error):
                        entries[key] = None
            vector = entries[key]
            if vector is None:
                skipped += 1
            else:
                candidates.append((student, vector))
        except (OSError, FaceError):
            skipped += 1

    if entries != previous or not index.exists():
        temporary = None
        try:
            with tempfile.NamedTemporaryFile("w", encoding="utf-8", dir=index.parent, delete=False) as f:
                temporary = Path(f.name)
                json.dump({"version": encoder.version, "photos": entries}, f, separators=(",", ":"))
            os.replace(temporary, index)
        finally:
            if temporary is not None:
                temporary.unlink(missing_ok=True)
    return candidates, skipped


def valid_vector(vector):
    return (isinstance(vector, list) and len(vector) == 128
            and all(type(value) in (int, float) and -1 <= value <= 1 for value in vector))


def find_match(query, candidates):
    if not candidates:
        raise FaceError("未找到可用的人员照片，请先在管理端关联单人正脸照片")
    scores = np.asarray([vector for _, vector in candidates], dtype=np.float32) @ query
    best = int(np.argmax(scores))
    if scores[best] < MIN_SIMILARITY:
        raise FaceError("未找到匹配人员，请重拍或按姓名登记")
    if len(scores) > 1 and scores[best] - np.partition(scores, -2)[-2] < MIN_MARGIN:
        raise FaceError("有多名相似人员，请按姓名登记")
    return candidates[best][0]


def main():
    cv2.setNumThreads(2)
    database, models = map(Path, sys.argv[1:3])
    if not database.is_file():
        raise FaceError("当前数据目录未找到管理端人员库 students.db")
    encoder = Encoder(models)
    image = sys.stdin.buffer.read(12 * 1024 * 1024 + 1)
    if not image or len(image) > 12 * 1024 * 1024:
        raise FaceError("未收到有效的摄像头照片")
    query = np.asarray(encoder.encode(image), dtype=np.float32)
    candidates, skipped = update_index(database, encoder)
    return {"student": find_match(query, candidates), "indexed": len(candidates), "skipped": skipped}


if __name__ == "__main__":
    try:
        result = main()
    except FaceError as error:
        result = {"error": str(error)}
    except (OSError, ValueError, sqlite3.Error, cv2.error):
        result = {"error": "无法读取人员库、写入索引或加载人脸模型，请检查本机配置"}
    print(json.dumps(result, ensure_ascii=True))
