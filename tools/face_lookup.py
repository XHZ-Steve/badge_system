"""Local photo index and lookup. Qt sends the camera image over stdin."""

import base64
import hashlib
from contextlib import closing
import json
import os
from pathlib import Path
import sqlite3
import sys
import tempfile
import time

if __name__ == "__main__" and sys.argv[3:] in (["web"], ["web-burst"]):
    os.environ.setdefault("OPENCV_IO_MAX_IMAGE_PIXELS", "16000000")

import cv2
import numpy as np

DETECTOR = "face_detection_yunet_2023mar.onnx"
RECOGNIZER = "face_recognition_sface_2021dec.onnx"
MIN_SIMILARITY = 0.45
MIN_MARGIN = 0.08
FIELDS = ("id", "name", "department", "class_name", "gender", "boarding", "photo_path")


class FaceError(ValueError):
    pass


class RetryFace(FaceError):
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

    def detect(self, data, *, recover_low_light=False):
        image = cv2.imdecode(np.frombuffer(data, np.uint8), cv2.IMREAD_COLOR)
        if image is None:
            raise FaceError("无法读取照片")
        height, width = image.shape[:2]
        scale = min(1.0, 960 / max(height, width))
        if scale < 1:
            image = cv2.resize(image, (max(1, int(width * scale)), max(1, int(height * scale))))
        self.detector.setInputSize((image.shape[1], image.shape[0]))
        _, faces = self.detector.detect(image)
        if recover_low_light and faces is None:
            height, width = image.shape[:2]
            center = image[height // 4:height - height // 4, width // 4:width - width // 4]
            if center.size and cv2.cvtColor(center, cv2.COLOR_BGR2GRAY).mean() < 65:
                # Brighten shadow detail for detection. Extract features from the original frame.
                lookup = np.rint(255 * (np.arange(256) / 255) ** 0.65).astype(np.uint8)
                _, faces = self.detector.detect(cv2.LUT(image, lookup))
        return image, faces

    def encode(self, data):
        image, faces = self.detect(data)
        if faces is None or len(faces) != 1:
            raise FaceError("请使用仅有一张清晰人脸的照片")
        return self.feature(image, faces[0])

    def feature(self, image, face):
        if min(face[2:4]) < 40:
            raise FaceError("人脸太小，请靠近摄像头")
        aligned = self.recognizer.alignCrop(image, face)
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


def update_index(database, encoder, *, read_only=False, progress=None):
    index = database.with_name(".face-index.json")
    previous = {}
    compatible = False
    try:
        saved = json.loads(index.read_text(encoding="utf-8"))
        if saved["version"] == encoder.version and isinstance(saved["photos"], dict):
            previous = saved["photos"]
            compatible = True
    except (OSError, ValueError, KeyError, TypeError):
        pass

    entries = {}
    candidates = []
    skipped = 0
    reused = 0
    processed = 0
    roster = photos(database)
    total = len(roster)
    next_report = 0.0

    def report(done):
        nonlocal next_report
        now = time.monotonic()
        if progress and (done == 0 or done == total or now >= next_report):
            progress({"progress": done, "total": total, "reused": reused,
                      "processed": processed, "skipped": skipped})
            next_report = now + 0.1

    report(0)
    for done, student in enumerate(roster, 1):
        path = Path(student.pop("photo_path"))
        if not path.is_absolute():
            path = database.parent / path
        try:
            stat = path.stat()
            if stat.st_size > 20 * 1024 * 1024:
                raise FaceError("照片过大")
            key = str(path)
            stamp = [stat.st_size, stat.st_mtime_ns, stat.st_ctime_ns]
            if key not in entries:
                record = previous.get(key)
                if (isinstance(record, dict) and record.get("stamp") == stamp and "vector" in record
                        and (record["vector"] is None or valid_vector(record["vector"]))):
                    entries[key] = record
                    reused += 1
                elif not read_only:
                    try:
                        vector = encoder.encode(path.read_bytes())
                    except (FaceError, cv2.error):
                        vector = None
                    entries[key] = {"stamp": stamp, "vector": vector}
                    processed += 1
            vector = entries.get(key, {}).get("vector")
            if vector is None:
                skipped += 1
            else:
                candidates.append((student, vector))
        except (OSError, FaceError):
            skipped += 1
        report(done)

    if not read_only and (entries != previous or not compatible):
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
    return best_student(query, [student for student, _ in candidates],
                        np.asarray([vector for _, vector in candidates], dtype=np.float32))


def best_student(query, students, vectors):
    if not students:
        raise FaceError("索引准备中，或没有可用的人员照片")
    scores = vectors @ query
    best = int(np.argmax(scores))
    if scores[best] < MIN_SIMILARITY:
        raise FaceError("未找到匹配人员，请重拍或按姓名登记")
    if len(scores) > 1 and scores[best] - np.partition(scores, -2)[-2] < MIN_MARGIN:
        raise FaceError("有多名相似人员，请按姓名登记")
    return students[best]


def burst_match(frames, encoder, candidates):
    if not candidates:
        raise FaceError("未找到可用的人员照片，请先完成管理端索引")
    students, vectors = zip(*candidates)
    gallery = np.asarray(vectors, dtype=np.float32)
    features = []
    guided = len(frames) == 5
    for frame in frames:
        image, faces = encoder.detect(base64.b64decode(frame, validate=True), recover_low_light=guided)
        if faces is None:
            continue
        if len(faces) != 1:
            raise FaceError("请确保画面中只有一人")
        try:
            features.append(encoder.feature(image, faces[0]))
        except FaceError:
            continue
    if len(features) < (3 if guided else 2):
        raise RetryFace("请靠近摄像头，保持正脸后重试")
    similarities = np.asarray(features, dtype=np.float32) @ gallery.T
    votes = similarities.argmax(axis=1)
    counts = np.bincount(votes, minlength=len(students))
    best = int(counts.argmax())
    minimum = max(3, len(votes) - 1) if guided else len(votes)
    if counts[best] < minimum:
        raise RetryFace("本次识别结果不一致，请调整光线后重试")
    scores = similarities[votes == best].mean(axis=0)
    if scores[best] < MIN_SIMILARITY:
        raise RetryFace("未找到匹配人员，请保持正脸后重试")
    if len(scores) > 1 and scores[best] - np.partition(scores, -2)[-2] < MIN_MARGIN:
        raise RetryFace("有多名相似人员，请调整光线后重试或到管理端登记")
    return students[best]


def emit(result):
    print(json.dumps(result, ensure_ascii=True), flush=True)


def live(database, encoder):
    last_refresh = float("-inf")
    students = []
    vectors = None
    emit({"ready": True})
    for line in sys.stdin.buffer:
        try:
            image, faces = encoder.detect(base64.b64decode(line.rstrip(b"\r\n"), validate=True))
        except (ValueError, cv2.error):
            emit({"error": "无法读取摄像头画面", "boxes": []})
            continue
        height, width = image.shape[:2]
        if faces is None:
            emit({"boxes": []})
            continue
        result = {"boxes": [[float(x / width), float(y / height), float(w / width), float(h / height)]
                            for x, y, w, h, *_ in faces]}
        try:
            if len(faces) != 1:
                raise FaceError("请让一人进入画面")
            if time.monotonic() - last_refresh >= 1:
                candidates, _ = update_index(database, encoder, read_only=True)
                students = [student for student, _ in candidates]
                vectors = np.asarray([vector for _, vector in candidates], dtype=np.float32)
                last_refresh = time.monotonic()
            query = np.asarray(encoder.feature(image, faces[0]), dtype=np.float32)
            result["student"] = best_student(query, students, vectors)
        except (FaceError, OSError, sqlite3.Error, cv2.error) as error:
            result["error"] = str(error) if isinstance(error, FaceError) else "暂时无法读取人脸索引"
        emit(result)


def main():
    cv2.setNumThreads(2)
    database, models = map(Path, sys.argv[1:3])
    if not database.is_file():
        raise FaceError("当前数据目录未找到管理端人员库 students.db")
    encoder = Encoder(models)
    mode = sys.argv[3] if len(sys.argv) > 3 else ""
    if mode == "index":
        candidates, skipped = update_index(database, encoder, progress=emit)
        return {"indexed": len(candidates), "skipped": skipped}
    if mode == "live":
        return live(database, encoder)
    image = sys.stdin.buffer.read(12 * 1024 * 1024 + 1)
    if not image or len(image) > 12 * 1024 * 1024:
        raise FaceError("未收到有效的摄像头照片")
    if mode == "web-burst":
        frames = json.loads(image)
        if not isinstance(frames, list) or len(frames) not in (3, 5) or not all(isinstance(f, str) for f in frames):
            raise FaceError("未收到完整的人脸画面")
        candidates, skipped = update_index(database, encoder, read_only=True)
        return {"student": burst_match(frames, encoder, candidates),
                "indexed": len(candidates), "skipped": skipped}
    query = np.asarray(encoder.encode(image), dtype=np.float32)
    candidates, skipped = update_index(database, encoder, read_only=(mode == "web"))
    return {"student": find_match(query, candidates), "indexed": len(candidates), "skipped": skipped}


if __name__ == "__main__":
    try:
        result = main()
    except RetryFace as error:
        result = {"error": str(error), "retry": True}
    except FaceError as error:
        result = {"error": str(error)}
    except (OSError, ValueError, sqlite3.Error, cv2.error):
        result = {"error": "无法读取人员库、写入索引或加载人脸模型，请检查本机配置"}
    if result is not None:
        emit(result)
