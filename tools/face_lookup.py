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
GENDER_MODEL = "genderage.onnx"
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

    def detect(self, data, *, recover_low_light=False, max_side=960):
        image = cv2.imdecode(np.frombuffer(data, np.uint8), cv2.IMREAD_COLOR)
        if image is None:
            raise FaceError("无法读取照片")
        height, width = image.shape[:2]
        scale = min(1.0, max_side / max(height, width))
        if scale < 1:
            image = cv2.resize(image, (max(1, int(width * scale)), max(1, int(height * scale))))
        faces = self.detect_pixels(image)
        if recover_low_light and faces is None:
            height, width = image.shape[:2]
            center = image[height // 4:height - height // 4, width // 4:width - width // 4]
            if center.size and cv2.cvtColor(center, cv2.COLOR_BGR2GRAY).mean() < 65:
                # Brighten shadow detail for detection. Extract features from the original frame.
                lookup = np.rint(255 * (np.arange(256) / 255) ** 0.65).astype(np.uint8)
                _, faces = self.detector.detect(cv2.LUT(image, lookup))
        return image, faces

    def detect_pixels(self, image):
        self.detector.setInputSize((image.shape[1], image.shape[0]))
        return self.detector.detect(image)[1]

    def encode(self, data):
        image, faces = self.detect(data)
        if faces is None or len(faces) != 1:
            raise FaceError("请使用仅有一张清晰人脸的照片")
        return self.feature(image, faces[0])

    def feature(self, image, face):
        if min(face[2:4]) < 40:
            raise FaceError("人脸太小，请靠近摄像头")
        aligned = self.recognizer.alignCrop(image, face)
        return self.aligned_feature(aligned)

    def aligned_feature(self, aligned):
        vector = self.recognizer.feature(aligned).ravel()
        norm = np.linalg.norm(vector)
        if not np.isfinite(norm) or norm == 0:
            raise FaceError("无法提取人脸特征")
        return (vector / norm).tolist()


def normalize_printed_contrast(image):
    lab = cv2.cvtColor(image, cv2.COLOR_BGR2LAB)
    luma = lab[:, :, 0]
    adjusted = cv2.createCLAHE(clipLimit=2.0, tileGridSize=(8, 8)).apply(luma)
    lab[:, :, 0] = cv2.addWeighted(luma, 0.35, adjusted, 0.65, 0)
    return cv2.cvtColor(lab, cv2.COLOR_LAB2BGR)


def printed_photo_features(encoder, image, face):
    if min(face[2:4]) < 40:
        raise FaceError("照片上的人脸太小，请将照片移近摄像头")
    aligned = encoder.recognizer.alignCrop(image, face)
    smoothed = cv2.bilateralFilter(aligned, 5, 18, 18)
    return [encoder.aligned_feature(aligned),
            encoder.aligned_feature(normalize_printed_contrast(smoothed))]


def match_printed_photo(queries, students, gallery):
    if not students:
        raise FaceError("索引准备中，或没有可用的人员照片")
    similarities = np.asarray(queries, dtype=np.float32) @ gallery.T
    scores = similarities.mean(axis=0)
    best = int(scores.argmax())
    if np.any(similarities.argmax(axis=1) != best):
        raise FaceError("匹配结果不一致，请摆正照片并避开反光后重拍")
    if scores[best] < MIN_SIMILARITY:
        raise FaceError("未找到匹配人员，请移近照片并避开反光后重拍")
    if len(scores) > 1 and scores[best] - np.partition(scores, -2)[-2] < MIN_MARGIN:
        raise FaceError("有多名相似人员，请改用姓名查找")
    return students[best]


def photos(database):
    with closing(sqlite3.connect(database.resolve().as_uri() + "?mode=ro", uri=True)) as db:
        db.row_factory = sqlite3.Row
        return [dict(row) for row in db.execute(
            "SELECT " + ", ".join(FIELDS) + " FROM students WHERE trim(photo_path) <> ''"
        )]


def update_index(database, encoder, *, read_only=False, progress=None, include_photo_path=False,
                 collect_hashes=False):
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
    hash_by_norm = {}
    students_by_norm = {}
    students_by_hash = {}

    def report(done):
        nonlocal next_report
        now = time.monotonic()
        if progress and (done == 0 or done == total or now >= next_report):
            progress({"progress": done, "total": total, "reused": reused,
                      "processed": processed, "skipped": skipped})
            next_report = now + 0.1

    report(0)
    for done, student in enumerate(roster, 1):
        original_path = student.pop("photo_path")
        path = Path(original_path)
        if not path.is_absolute():
            path = database.parent / path
        norm_key = os.path.normcase(os.path.abspath(str(path)))
        student_with_path = dict(student, photo_path=original_path)
        if collect_hashes:
            students_by_norm.setdefault(norm_key, []).append(student_with_path)
        try:
            stat = path.stat()
            if stat.st_size > 20 * 1024 * 1024:
                raise FaceError("照片过大")
            key = str(path)
            stamp = [stat.st_size, stat.st_mtime_ns, stat.st_ctime_ns]
            if key not in entries:
                record = previous.get(key)
                has_valid_vec = (
                    isinstance(record, dict) and record.get("stamp") == stamp
                    and "vector" in record
                    and (record["vector"] is None or valid_vector(record["vector"]))
                )
                has_hash = (
                    isinstance(record, dict) and isinstance(record.get("sha256"), str)
                    and len(record["sha256"]) == 64
                )
                if has_valid_vec and (not collect_hashes or has_hash):
                    entries[key] = record
                    reused += 1
                elif not read_only:
                    raw_bytes = path.read_bytes()
                    digest = hashlib.sha256(raw_bytes).hexdigest() if collect_hashes else (
                        record.get("sha256") if has_hash else None
                    )
                    if has_valid_vec:
                        vector = record["vector"]
                        reused += 1
                    else:
                        try:
                            vector = encoder.encode(raw_bytes)
                        except (FaceError, cv2.error):
                            vector = None
                        processed += 1
                    new_entry = {"stamp": stamp, "vector": vector}
                    if digest:
                        new_entry["sha256"] = digest
                    entries[key] = new_entry
            if collect_hashes:
                digest = entries.get(key, {}).get("sha256")
                if digest:
                    hash_by_norm[norm_key] = digest
                    students_by_hash.setdefault(digest, []).append(student_with_path)
            vector = entries.get(key, {}).get("vector")
            if vector is None:
                skipped += 1
            else:
                if include_photo_path:
                    student["photo_path"] = original_path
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
    if collect_hashes:
        return candidates, skipped, students_by_norm, students_by_hash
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


def live(database, encoder, *, printed_photo=False):
    last_refresh = float("-inf")
    students = []
    vectors = None
    emit({"ready": True})
    for line in sys.stdin.buffer:
        try:
            image, faces = encoder.detect(base64.b64decode(line.rstrip(b"\r\n"), validate=True),
                                          max_side=1280 if printed_photo else 960)
            if printed_photo and faces is None:
                faces = encoder.detect_pixels(normalize_printed_contrast(image))
        except (ValueError, cv2.error):
            emit({"error": "无法读取摄像头画面", "boxes": []})
            continue
        height, width = image.shape[:2]
        if faces is None:
            emit({"boxes": [], "error": "未找到清晰人脸，请摆正照片并避开反光"}
                 if printed_photo else {"boxes": []})
            continue
        result = {"boxes": [[float(x / width), float(y / height), float(w / width), float(h / height)]
                            for x, y, w, h, *_ in faces]}
        try:
            if len(faces) != 1:
                raise FaceError("请让画面中只有一张照片和一张人脸" if printed_photo else "请让一人进入画面")
            if time.monotonic() - last_refresh >= 1:
                candidates, _ = update_index(database, encoder, read_only=True, include_photo_path=printed_photo)
                students = [student for student, _ in candidates]
                vectors = np.asarray([vector for _, vector in candidates], dtype=np.float32)
                last_refresh = time.monotonic()
            if printed_photo:
                result["student"] = match_printed_photo(printed_photo_features(encoder, image, faces[0]),
                                                         students, vectors)
            else:
                query = np.asarray(encoder.feature(image, faces[0]), dtype=np.float32)
                result["student"] = best_student(query, students, vectors)
        except (FaceError, OSError, sqlite3.Error, cv2.error) as error:
            result["error"] = str(error) if isinstance(error, FaceError) else "暂时无法读取人脸索引"
        emit(result)


class GenderPredictor:
    def __init__(self, models, candidates):
        self.net = None
        self.male_centroid = None
        self.female_centroid = None
        self.method = "none"
        model_path = models / GENDER_MODEL
        if model_path.is_file():
            try:
                data = model_path.read_bytes()
                self.net = cv2.dnn.readNetFromONNX(np.frombuffer(data, np.uint8))
                self.method = "onnx"
                return
            except (OSError, cv2.error):
                self.net = None
        male_vecs = [v for s, v in candidates if s.get("gender") == "男"]
        female_vecs = [v for s, v in candidates if s.get("gender") == "女"]
        if len(male_vecs) >= 5 and len(female_vecs) >= 5:
            mc = np.asarray(male_vecs, dtype=np.float32).mean(axis=0)
            fc = np.asarray(female_vecs, dtype=np.float32).mean(axis=0)
            mn, fn = np.linalg.norm(mc), np.linalg.norm(fc)
            if mn > 0 and fn > 0:
                self.male_centroid = mc / mn
                self.female_centroid = fc / fn
                self.method = "embedding"

    @property
    def available(self):
        return self.method != "none"

    def predict(self, image, face, feature=None):
        if self.method == "onnx" and self.net is not None:
            x, y, w, h = (float(v) for v in face[:4])
            cx, cy = x + w / 2.0, y + h / 2.0
            side = max(w, h) * 1.5
            if side <= 1.0:
                return "", 0.0
            scale = 96.0 / side
            matrix = np.array([
                [scale, 0.0, 48.0 - cx * scale],
                [0.0, scale, 48.0 - cy * scale],
            ], dtype=np.float32)
            crop = cv2.warpAffine(image, matrix, (96, 96), borderValue=0.0)
            blob = cv2.dnn.blobFromImage(crop, 1.0, (96, 96), (0.0, 0.0, 0.0), swapRB=True)
            self.net.setInput(blob)
            out = self.net.forward().ravel()
            if out.size < 2 or not np.all(np.isfinite(out[:2])):
                return "", 0.0
            logits = out[:2].astype(np.float64)
            shifted = logits - np.max(logits)
            probs = np.exp(shifted)
            probs /= np.sum(probs)
            if probs[1] >= probs[0]:
                return "男", float(probs[1])
            return "女", float(probs[0])
        if self.method == "embedding" and feature is not None:
            query = np.asarray(feature, dtype=np.float32)
            m_score = float(query @ self.male_centroid)
            f_score = float(query @ self.female_centroid)
            diff = (m_score - f_score) * 10.0
            prob_male = float(1.0 / (1.0 + np.exp(-np.clip(diff, -20.0, 20.0))))
            if prob_male >= 0.5:
                return "男", prob_male
            return "女", 1.0 - prob_male
        return "", 0.0


def _pick_preferred_student(matches, hint_name):
    if not matches:
        return None
    clean_hint = hint_name.strip()
    if clean_hint:
        for student in matches:
            if str(student.get("name", "")).strip() == clean_hint:
                return student
    return matches[0]


def analyze_photos(database, encoder, models, payload):
    raw_items = payload.get("photos", [])
    predict_gender = bool(payload.get("predict_gender", True))
    if not isinstance(raw_items, list):
        raise FaceError("无效的待分析图片列表")
    photo_requests = []
    for item in raw_items:
        if isinstance(item, str):
            photo_requests.append((item, ""))
        elif isinstance(item, dict) and isinstance(item.get("path"), str):
            photo_requests.append((item["path"], str(item.get("name", "")).strip()))
        else:
            raise FaceError("无效的待分析图片列表")

    candidates, _, students_by_norm, students_by_hash = update_index(
        database, encoder, read_only=False,
        progress=lambda p: emit({"phase": "index", **p}),
        include_photo_path=True,
        collect_hashes=True,
    )
    students = [student for student, _ in candidates]
    vectors = (np.asarray([vector for _, vector in candidates], dtype=np.float32)
               if candidates else np.empty((0, 128), dtype=np.float32))
    predictor = GenderPredictor(models, candidates) if predict_gender else GenderPredictor(models, [])
    if not predict_gender:
        predictor.method = "none"
    batch_hashes = {}
    batch_gallery = []
    results = []
    total = len(photo_requests)
    next_report = 0.0
    for done, (raw_path, hint_name) in enumerate(photo_requests, 1):
        entry = {
            "path": raw_path,
            "status": "error",
            "error": "",
            "same_image": False,
            "same_image_student": None,
            "similar_face": False,
            "duplicate": False,
            "matched_student": None,
            "similarity": 0.0,
            "batch_duplicate_of": "",
            "batch_duplicate_reason": "",
            "batch_similarity": 0.0,
            "predicted_gender": "",
            "gender_confidence": 0.0,
        }
        try:
            path = Path(raw_path)
            if not path.is_file():
                raise FaceError("图片文件不存在")
            if path.stat().st_size > 20 * 1024 * 1024:
                raise FaceError("图片过大")
            raw_bytes = path.read_bytes()
            norm_key = os.path.normcase(os.path.abspath(str(path)))
            digest = hashlib.sha256(raw_bytes).hexdigest()

            same_candidates = []
            seen_ids = set()
            for st in students_by_norm.get(norm_key, []) + students_by_hash.get(digest, []):
                sid = st.get("id")
                if sid not in seen_ids:
                    seen_ids.add(sid)
                    same_candidates.append(st)
            if same_candidates:
                entry["same_image"] = True
                entry["same_image_student"] = _pick_preferred_student(same_candidates, hint_name)

            if digest in batch_hashes:
                entry["batch_duplicate_of"] = batch_hashes[digest]
                entry["batch_duplicate_reason"] = "same_image"
                entry["batch_similarity"] = 1.0
            else:
                batch_hashes[digest] = raw_path

            image, faces = encoder.detect(raw_bytes)
            if faces is None or len(faces) == 0:
                entry["status"] = "no_face"
                entry["error"] = "未检测到人脸"
            elif len(faces) > 1:
                entry["status"] = "multi_face"
                entry["error"] = "检测到多张人脸"
            else:
                face = faces[0]
                if min(face[2:4]) < 24:
                    raise FaceError("人脸过小")
                aligned = encoder.recognizer.alignCrop(image, face)
                vec = encoder.aligned_feature(aligned)
                query = np.asarray(vec, dtype=np.float32)
                if len(students) > 0:
                    scores = vectors @ query
                    best = int(np.argmax(scores))
                    best_score = float(scores[best])
                    if best_score >= MIN_SIMILARITY:
                        # Prefer a same-name student within 0.05 of the top score.
                        if hint_name:
                            for idx_s, st in enumerate(students):
                                if (str(st.get("name", "")).strip() == hint_name
                                        and float(scores[idx_s]) >= MIN_SIMILARITY
                                        and float(scores[idx_s]) >= best_score - 0.05):
                                    best = idx_s
                                    best_score = float(scores[idx_s])
                                    break
                        entry["similar_face"] = True
                        entry["duplicate"] = True
                        entry["matched_student"] = students[best]
                        entry["similarity"] = round(best_score, 4)
                if not entry["same_image"] and not entry["similar_face"] and not entry["batch_duplicate_of"] and batch_gallery:
                    best_batch_path = ""
                    best_batch_score = 0.0
                    for prev_path, prev_vec in batch_gallery:
                        score = float(prev_vec @ query)
                        if score > best_batch_score:
                            best_batch_score = score
                            best_batch_path = prev_path
                    if best_batch_score >= MIN_SIMILARITY:
                        entry["batch_duplicate_of"] = best_batch_path
                        entry["batch_duplicate_reason"] = "similar_face"
                        entry["batch_similarity"] = round(best_batch_score, 4)
                batch_gallery.append((raw_path, query))
                if predict_gender and predictor.available:
                    gender, conf = predictor.predict(image, face, query)
                    entry["predicted_gender"] = gender
                    entry["gender_confidence"] = round(conf, 4)
                entry["status"] = "ok"
        except FaceError as error:
            entry["error"] = str(error)
        except (OSError, cv2.error):
            entry["error"] = "无法读取图片"
        results.append(entry)
        now = time.monotonic()
        if done == 1 or done == total or now >= next_report:
            emit({"phase": "analyze", "progress": done, "total": total})
            next_report = now + 0.08
    emit({
        "done": True,
        "gender_available": predictor.available,
        "gender_method": predictor.method,
        "indexed_count": len(students),
        "results": results,
    })
    return None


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
    if mode in ("live", "printed-photo"):
        return live(database, encoder, printed_photo=mode == "printed-photo")
    if mode == "analyze-photos":
        raw = sys.stdin.buffer.read(16 * 1024 * 1024 + 1)
        if not raw or len(raw) > 16 * 1024 * 1024:
            raise FaceError("未收到有效的图片分析请求")
        payload = json.loads(raw)
        if not isinstance(payload, dict):
            raise FaceError("无效的图片分析请求")
        return analyze_photos(database, encoder, models, payload)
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
