"""Integration check using OpenCV's sample portrait, supplied on the command line."""

import base64
import json
from contextlib import closing
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import tempfile

import cv2
import numpy as np


models, portrait = (Path(arg).resolve() for arg in sys.argv[1:3])
worker = Path(__file__).resolve().parents[1] / "tools/face_lookup.py"

with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    database = root / "students.db"
    with closing(sqlite3.connect(database)) as db, db:
        db.execute("CREATE TABLE students (id, name, department, class_name, gender, boarding, photo_path)")
        db.execute("INSERT INTO students VALUES (1, 'Test', 'A', 'B', '', '', 'portrait.jpg')")
        db.execute("INSERT INTO students VALUES (2, 'Missing', 'A', 'B', '', '', 'missing.jpg')")
    shutil.copyfile(portrait, root / "portrait.jpg")
    query = portrait.read_bytes()

    def lookup(image=query):
        run = subprocess.run([sys.executable, str(worker), str(database), str(models)],
                             input=image, capture_output=True, check=True, timeout=30)
        return json.loads(run.stdout)

    def live(*frames):
        data = b"".join(base64.b64encode(frame) + b"\n" for frame in frames)
        run = subprocess.run([sys.executable, str(worker), str(database), str(models), "live"],
                             input=data, capture_output=True, check=True, timeout=30)
        ready, *replies = [json.loads(line) for line in run.stdout.splitlines()]
        assert ready == {"ready": True} and len(replies) == len(frames)
        return replies

    # The live worker does not build missing indexes on the camera path.
    assert "索引" in live(query)[0]["error"]
    assert not (root / ".face-index.json").exists()
    def index():
        run = subprocess.run([sys.executable, str(worker), str(database), str(models), "index"],
                             capture_output=True, check=True, timeout=30)
        start, *updates, summary = [json.loads(line) for line in run.stdout.splitlines()]
        assert start["progress"] == 0 and start["total"] == 2
        assert updates[-1]["progress"] == 2 and updates[-1]["skipped"] == 1
        assert summary == {"indexed": 1, "skipped": 1}, summary
        return updates[-1]

    assert index()["processed"] == 1
    first = lookup()
    assert first["student"]["id"] == 1 and first["indexed"] == 1 and first["skipped"] == 1, first
    cache = root / ".face-index.json"
    timestamp = cache.stat().st_mtime_ns
    restarted = index()
    assert restarted["processed"] == 0 and restarted["reused"] == 1
    assert lookup() == first and cache.stat().st_mtime_ns == timestamp
    blank = cv2.imencode(".jpg", np.zeros((480, 640, 3), np.uint8))[1].tobytes()
    first_frame, empty_frame, next_frame = live(query, blank, query)
    for match in (first_frame, next_frame):
        assert match["student"]["id"] == 1 and len(match["boxes"]) == 1, match
        x, y, width, height = match["boxes"][0]
        assert 0 <= x < 1 and 0 <= y < 1 and 0 < width < 1 and 0 < height < 1
    assert empty_frame == {"boxes": []}
    # Exercise a camera-like wide frame with the same resize and JPEG quality
    # used by registration, then compare both entry points.
    image = cv2.imdecode(np.frombuffer(query, np.uint8), cv2.IMREAD_COLOR)
    height, width = image.shape[:2]
    wide = cv2.copyMakeBorder(image, 40, 40, width // 2, width // 2, cv2.BORDER_CONSTANT)
    scale = 960 / max(wide.shape[:2])
    wide = cv2.resize(wide, (960, round(wide.shape[0] * scale)))
    camera_frame = cv2.imencode(".jpg", wide, [cv2.IMWRITE_JPEG_QUALITY, 90])[1].tobytes()
    assert lookup(camera_frame)["student"]["id"] == live(camera_frame)[0]["student"]["id"] == 1
    def burst(*frames):
        data = json.dumps([base64.b64encode(frame).decode() for frame in frames]).encode()
        run = subprocess.run([sys.executable, str(worker), str(database), str(models), "web-burst"],
                             input=data, capture_output=True, check=True, timeout=30)
        return json.loads(run.stdout)

    assert burst(query, blank, camera_frame)["student"]["id"] == 1
    assert burst(query, blank, blank)["retry"]
    assert burst(query, blank, camera_frame, blank, query)["student"]["id"] == 1
    dark = cv2.imencode(".jpg", (image * 0.12).astype(np.uint8))[1].tobytes()
    assert burst(query, dark, dark)["retry"]
    assert burst(query, dark, camera_frame, dark, query)["student"]["id"] == 1
    assert burst(query, blank, query, blank, blank)["retry"]
    assert cache.stat().st_mtime_ns == timestamp
    with closing(sqlite3.connect(database)) as db, db:
        db.execute("INSERT INTO students VALUES (3, 'Duplicate', 'A', 'B', '', '', 'portrait.jpg')")
    assert "相似" in lookup()["error"]
    assert "相似" in live(query)[0]["error"]
    assert "相似" in burst(query, query, camera_frame)["error"]
    assert "相似" in burst(query, query, camera_frame, query, blank)["error"]
    with closing(sqlite3.connect(database)) as db, db:
        db.execute("DELETE FROM students WHERE id = 3")
        db.execute("UPDATE students SET name = 'Updated' WHERE id = 1")
    assert lookup()["student"]["name"] == "Updated"
    (root / "portrait.jpg").write_bytes(b"corrupt image")
    assert "索引" in live(query)[0]["error"]
    assert "未找到可用" in lookup()["error"]
    assert "无法读取照片" in lookup(b"corrupt query")["error"]

print("Face lookup integration checks passed")
