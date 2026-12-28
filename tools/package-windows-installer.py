"""Build the Windows x64 Inno Setup installer (.exe) directly from the latest portable zip."""

import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile


def find_iscc() -> Path:
    candidates = [
        shutil.which("iscc"),
        shutil.which("ISCC"),
        os.path.expandvars(r"%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"),
        r"C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
        r"C:\Program Files\Inno Setup 6\ISCC.exe",
    ]
    for item in candidates:
        if item and Path(item).is_file():
            return Path(item)
    raise SystemExit("Inno Setup 6 (ISCC.exe) not found.")


def main():
    repo_root = Path(__file__).resolve().parent.parent
    build_dir = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else (repo_root / "build-codex")
    portable_zip = build_dir / "BadgeSystem-portable-windows-x64.zip"
    if not portable_zip.is_file():
        raise SystemExit(f"Portable zip not found: {portable_zip}")

    iss_file = repo_root / "tools" / "windows-installer.iss"
    icon_file = repo_root / "resources" / "app-icon" / "badge-system.ico"
    iscc = find_iscc()

    with tempfile.TemporaryDirectory(prefix="inno-stage-", dir=build_dir) as tmp:
        stage_root = Path(tmp)
        with zipfile.ZipFile(portable_zip, "r") as zf:
            zf.extractall(stage_root)
        app_dir = stage_root / "BadgeSystem"
        if not (app_dir / "BadgeSystem.exe").is_file():
            raise SystemExit("Extracted portable zip missing BadgeSystem/BadgeSystem.exe")

        cmd = [
            str(iscc),
            f"/DSourceDir={app_dir}",
            f"/DOutputDir={build_dir}",
            f"/DSetupIcon={icon_file}",
            str(iss_file),
        ]
        subprocess.run(cmd, check=True)

    output_exe = build_dir / "ZhengHaoBan-Setup-windows-x64.exe"
    print(f"Installer ready: {output_exe}")


if __name__ == "__main__":
    main()
