#!/bin/sh
# Build the Windows setup .exe (tinysh-setup.exe) with PyInstaller.
# This must run on Windows (PyInstaller cannot cross-compile to Windows).
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
exec python3 "$ROOT/packaging/windows/build_exe.py" "$@"
