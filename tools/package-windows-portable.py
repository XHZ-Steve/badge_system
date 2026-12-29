"""Package build-codex using the interpreter in its face-runtime virtual environment."""

import importlib.util
from pathlib import Path
import shutil
import sys
import tempfile
import zipfile


def package(build):
    python = Path(sys.base_prefix)
    if sys.platform != "win32" or sys.maxsize <= 2**32 or not (python / "DLLs").is_dir():
        raise SystemExit("Run with the build's 64-bit Windows Python virtual environment.")
    app = build / "BadgeSystem.exe"
    models = build / "face-models"
    for required in (app, models / "face_detection_yunet_2023mar.onnx",
                     models / "face_recognition_sface_2021dec.onnx", build / "tools/face_lookup.py"):
        if not required.is_file():
            raise SystemExit(f"Missing required file: {required}")
    ignored = shutil.ignore_patterns("__pycache__", "*.pyc", "site-packages", "ensurepip", "test", "tests")
    output = build / "BadgeSystem-portable-windows-x64.zip"
    temporary = output.with_suffix(".zip.tmp")
    with tempfile.TemporaryDirectory(prefix="portable-", dir=build) as directory:
        stage = Path(directory) / "BadgeSystem"
        runtime = stage / "face-runtime"
        runtime.mkdir(parents=True)
        for file in [app, *build.glob("*.dll")]:
            shutil.copy2(file, stage)
        for name in ("generic", "iconengines", "imageformats", "multimedia", "networkinformation",
                     "platforms", "sqldrivers", "styles", "tls"):
            if (build / name).is_dir():
                shutil.copytree(build / name, stage / name)
        (stage / "tools").mkdir()
        shutil.copy2(build / "tools/face_lookup.py", stage / "tools")
        (stage / "face-models").mkdir()
        for name in ("face_detection_yunet_2023mar.onnx", "face_recognition_sface_2021dec.onnx"):
            shutil.copy2(models / name, stage / "face-models")
        if (models / "genderage.onnx").is_file():
            shutil.copy2(models / "genderage.onnx", stage / "face-models")
        resources = stage / "resources"
        resources.mkdir()
        for name in ("住宿.jpg", "走读.jpg", "空白.png"):
            shutil.copy2(build / "resources" / name, resources)
        for name in ("python.exe", "python3.dll", "LICENSE.txt"):
            shutil.copy2(python / name, runtime)
        for file in [*python.glob("python3*.dll"), *python.glob("vcruntime*.dll")]:
            shutil.copy2(file, runtime)
        shutil.copytree(python / "DLLs", runtime / "DLLs", ignore=ignored)
        shutil.copytree(python / "Lib", runtime / "Lib", ignore=ignored)
        site = runtime / "Lib/site-packages"
        site.mkdir()
        for name in ("cv2", "numpy"):
            spec = importlib.util.find_spec(name)
            if not spec or not spec.origin:
                raise SystemExit(f"Missing package: {name}")
            source = Path(spec.origin).parent
            shutil.copytree(source, site / name, ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))
            for extra in source.parent.glob(f"{name}*.libs"):
                shutil.copytree(extra, site / extra.name)
            dist = "opencv_python_headless" if name == "cv2" else name
            for metadata in source.parent.glob(f"{dist}-*.dist-info"):
                shutil.copytree(metadata, site / metadata.name)
        (runtime / f"python{sys.version_info.major}{sys.version_info.minor}._pth").write_text(
            ".\nDLLs\nLib\nLib/site-packages\n", encoding="ascii"
        )
        with zipfile.ZipFile(temporary, "w", zipfile.ZIP_DEFLATED) as archive:
            for path in stage.rglob("*"):
                if path.is_file():
                    archive.write(path, path.relative_to(stage.parent))
        temporary.replace(output)
    return output


if __name__ == "__main__":
    print(package(Path(sys.argv[1] if len(sys.argv) > 1 else "build-codex").resolve()))
