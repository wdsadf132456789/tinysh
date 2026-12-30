# tinysh Windows setup (`tinysh-setup.exe`)

A setup wizard written in Python (tkinter). It does a **global install** for
all users of the computer:

- copies `tinysh.exe` and docs to `C:\Program Files\tinysh`
- adds the install folder to the **system PATH** (machine-wide, HKLM)
- creates Start Menu shortcuts in `%ProgramData%` and an optional Public
  Desktop shortcut
- registers an entry in **Apps & features** with an uninstaller
- asks for administrator rights (UAC) and relaunches elevated

## Files

| File | Purpose |
| --- | --- |
| `setup_wizard.py` | the wizard (GUI + install/uninstall logic) |
| `build_exe.py` | builds `tinysh-setup.exe` with PyInstaller |
| `build-exe.sh` | wrapper that calls `build_exe.py` |
| `payload/` | put the Windows build of tinysh here as `tinysh.exe` |

## Build the .exe

Run on Windows:

```sh
python -m pip install pyinstaller
# put the Windows tinysh binary at packaging\windows\payload\tinysh.exe
python packaging\windows\build_exe.py
```

The result is `packaging\windows\dist\tinysh-setup.exe`.
`README.md`, `LICENSE`, and `tinysh.1` are copied from the repo root into the
payload at build time.

You can also run the wizard directly from source on Windows with
`python packaging\windows\setup_wizard.py`.

## Note

The repo does not yet contain a native Windows build of `tinysh`. The C shell
uses POSIX calls (`fork`, `pipe`, `termios`, `poll`), so a Windows port is a
separate task. The wizard needs `payload\tinysh.exe` to install.
