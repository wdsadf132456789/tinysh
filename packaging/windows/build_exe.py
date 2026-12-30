#!/usr/bin/env python3
"""Build the Windows setup .exe (tinysh-setup.exe) with PyInstaller.

Requirements:
  * Windows (PyInstaller cannot cross-compile to Windows)
  * Python 3 with tkinter
  * PyInstaller:  python -m pip install pyinstaller

Payload:
  Put the Windows build of tinysh at packaging/windows/payload/tinysh.exe
  before running this script. README.md, LICENSE and tinysh.1 are copied from
  the repository root automatically.

Run:
  python packaging/windows/build_exe.py
"""

import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
PAYLOAD_SRC = os.path.join(HERE, "payload")
BUILD_DIR = os.path.join(HERE, ".build")
PAYLOAD_OUT = os.path.join(BUILD_DIR, "payload")
DIST_DIR = os.path.join(HERE, "dist")
EXE_NAME = "tinysh-setup"


def main():
    if sys.platform != "win32":
        print("build_exe: run this script on Windows.", file=sys.stderr)
        print("PyInstaller cannot cross-compile a Windows .exe from this system.", file=sys.stderr)
        return 1

    tinysh_exe = os.path.join(PAYLOAD_SRC, "tinysh.exe")
    if not os.path.isfile(tinysh_exe):
        print("build_exe: missing payload:", tinysh_exe, file=sys.stderr)
        print("Build the Windows tinysh binary first and put it there.", file=sys.stderr)
        return 1

    if shutil.which("pyinstaller") is None:
        probe = subprocess.run([sys.executable, "-m", "PyInstaller", "--version"],
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if probe.returncode != 0:
            print("build_exe: PyInstaller is not installed.", file=sys.stderr)
            print("Install it with: python -m pip install pyinstaller", file=sys.stderr)
            return 1

    shutil.rmtree(BUILD_DIR, ignore_errors=True)
    os.makedirs(PAYLOAD_OUT, exist_ok=True)
    shutil.copy2(tinysh_exe, os.path.join(PAYLOAD_OUT, "tinysh.exe"))
    for name in ("README.md", "LICENSE", "tinysh.1"):
        src = os.path.join(ROOT, name)
        if os.path.isfile(src):
            shutil.copy2(src, os.path.join(PAYLOAD_OUT, name))

    os.makedirs(DIST_DIR, exist_ok=True)
    sep = os.pathsep  # ';' on Windows, ':' elsewhere
    cmd = [
        sys.executable, "-m", "PyInstaller",
        "--noconfirm",
        "--clean",
        "--onefile",
        "--windowed",
        "--name", EXE_NAME,
        "--add-data", f"{PAYLOAD_OUT}{sep}payload",
        "--distpath", DIST_DIR,
        "--workpath", os.path.join(BUILD_DIR, "work"),
        "--specpath", BUILD_DIR,
        os.path.join(HERE, "setup_wizard.py"),
    ]
    print("running:", " ".join(cmd))
    rc = subprocess.call(cmd)
    if rc != 0:
        print("build_exe: PyInstaller failed", file=sys.stderr)
        return rc

    out = os.path.join(DIST_DIR, EXE_NAME + ".exe")
    if not os.path.isfile(out):
        print("build_exe: expected output not found:", out, file=sys.stderr)
        return 1
    print("built", out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
