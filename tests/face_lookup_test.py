"""Integration check using OpenCV's sample portrait, supplied on the command line."""

import json
from contextlib import closing
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import tempfile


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

    first = lookup()
    assert first["student"]["id"] == 1 and first["indexed"] == 1 and first["skipped"] == 1, first
    cache = root / ".face-index.json"
    timestamp = cache.stat().st_mtime_ns
    assert lookup() == first and cache.stat().st_mtime_ns == timestamp
    with closing(sqlite3.connect(database)) as db, db:
        db.execute("INSERT INTO students VALUES (3, 'Duplicate', 'A', 'B', '', '', 'portrait.jpg')")
    assert "相似" in lookup()["error"]
    with closing(sqlite3.connect(database)) as db, db:
        db.execute("DELETE FROM students WHERE id = 3")
        db.execute("UPDATE students SET name = 'Updated' WHERE id = 1")
    assert lookup()["student"]["name"] == "Updated"
    (root / "portrait.jpg").write_bytes(b"corrupt image")
    assert "未找到可用" in lookup()["error"]
    assert "无法读取照片" in lookup(b"corrupt query")["error"]

print("Face lookup integration checks passed")
