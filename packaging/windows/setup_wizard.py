#!/usr/bin/env python3
"""tinysh setup wizard for Windows.

Installs tinysh for all users (global install):
  * copies the payload (tinysh.exe + docs) to Program Files\\tinysh
  * adds the install folder to the system PATH (HKLM)
  * creates Start Menu / Public Desktop shortcuts
  * registers an uninstall entry in "Apps & features"

Run with --uninstall to remove the install.
The script is bundled into a Windows .exe with PyInstaller (see build_exe.py).
"""

import os
import shutil
import subprocess
import sys

APP_NAME = "tinysh"
APP_VERSION = "0.5"

try:
    import tkinter as tk
    from tkinter import ttk, filedialog, messagebox
except Exception:  # pragma: no cover - only fails on headless Python builds
    tk = None

if sys.platform == "win32":
    import ctypes
    import winreg
else:
    ctypes = None
    winreg = None

ENV_KEY = r"SYSTEM\CurrentControlSet\Control\Session Manager\Environment"
UNINSTALL_KEY = r"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\tinysh"
CREATE_NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)


# ---------------------------------------------------------------------------
# Platform helpers
# ---------------------------------------------------------------------------

def is_admin():
    if sys.platform != "win32":
        return False
    try:
        return bool(ctypes.windll.shell32.IsUserAnAdmin())
    except Exception:
        return False


def elevate():
    """Relaunch this program elevated (UAC). Returns True if a new process started."""
    if sys.platform != "win32":
        return False
    exe = sys.executable
    if getattr(sys, "frozen", False):
        params = subprocess.list2cmdline(sys.argv[1:])
    else:
        params = subprocess.list2cmdline([os.path.abspath(sys.argv[0])] + sys.argv[1:])
    try:
        rc = ctypes.windll.shell32.ShellExecuteW(None, "runas", exe, params, None, 1)
        return rc > 32
    except Exception:
        return False


def resource_path(rel):
    base = getattr(sys, "_MEIPASS", os.path.dirname(os.path.abspath(__file__)))
    return os.path.join(base, rel)


def payload_dir():
    return resource_path("payload")


def default_install_dir():
    base = os.environ.get("ProgramFiles") or os.environ.get("ProgramW6432") or r"C:\Program Files"
    return os.path.join(base, APP_NAME)


def start_menu_dir():
    base = os.environ.get("ProgramData") or r"C:\ProgramData"
    return os.path.join(base, "Microsoft", "Windows", "Start Menu", "Programs", APP_NAME)


def public_desktop_dir():
    base = os.environ.get("PUBLIC") or r"C:\Users\Public"
    return os.path.join(base, "Desktop")


# ---------------------------------------------------------------------------
# Registry / PATH helpers
# ---------------------------------------------------------------------------

def read_system_path():
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, ENV_KEY, 0, winreg.KEY_READ) as k:
            value, _ = winreg.QueryValueEx(k, "Path")
            return value
    except OSError:
        return ""


def write_system_path(value):
    with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, ENV_KEY, 0, winreg.KEY_SET_VALUE) as k:
        winreg.SetValueEx(k, "Path", 0, winreg.REG_EXPAND_SZ, value)
    try:
        res = ctypes.c_ulong()
        ctypes.windll.user32.SendMessageTimeoutW(0xFFFF, 0x001A, 0, "Environment", 0x0002, 5000, ctypes.byref(res))
    except Exception:
        pass


def _norm(path):
    return os.path.normcase(path.strip().rstrip("\\/"))


def add_dir_to_system_path(dir_path):
    current = read_system_path()
    parts = [p for p in current.split(";") if p.strip()]
    if any(_norm(p) == _norm(dir_path) for p in parts):
        return False
    parts.append(dir_path)
    write_system_path(";".join(parts))
    return True


def remove_dir_from_system_path(dir_path):
    current = read_system_path()
    if not current:
        return False
    parts = [p for p in current.split(";") if p.strip()]
    keep = [p for p in parts if _norm(p) != _norm(dir_path)]
    if len(keep) == len(parts):
        return False
    write_system_path(";".join(keep))
    return True


def read_registry_str(name):
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, UNINSTALL_KEY, 0, winreg.KEY_READ) as k:
            value, _ = winreg.QueryValueEx(k, name)
            return str(value)
    except OSError:
        return ""


# ---------------------------------------------------------------------------
# Shortcuts
# ---------------------------------------------------------------------------

def create_shortcut(lnk_path, target, args="", workdir="", description=""):
    if sys.platform != "win32":
        return False

    def q(s):
        return "'" + str(s).replace("'", "''") + "'"

    ps = (
        "$w = New-Object -ComObject WScript.Shell; "
        f"$s = $w.CreateShortcut({q(lnk_path)}); "
        f"$s.TargetPath = {q(target)}; "
    )
    if args:
        ps += f"$s.Arguments = {q(args)}; "
    if workdir:
        ps += f"$s.WorkingDirectory = {q(workdir)}; "
    if description:
        ps += f"$s.Description = {q(description)}; "
    ps += "$s.Save();"
    try:
        subprocess.run(
            ["powershell", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-Command", ps],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            check=False,
            creationflags=CREATE_NO_WINDOW,
        )
        return os.path.exists(lnk_path)
    except Exception:
        return False


# ---------------------------------------------------------------------------
# Install / uninstall
# ---------------------------------------------------------------------------

def perform_install(target_dir, add_path, add_start_menu, add_desktop, log):
    src = payload_dir()
    exe_src = os.path.join(src, "tinysh.exe")
    if not os.path.isfile(exe_src):
        raise RuntimeError(
            "tinysh.exe was not found in the setup payload.\n"
            f"Expected: {exe_src}"
        )

    target_dir = os.path.abspath(target_dir)
    os.makedirs(target_dir, exist_ok=True)

    for name in sorted(os.listdir(src)):
        path = os.path.join(src, name)
        if os.path.isfile(path):
            shutil.copy2(path, os.path.join(target_dir, name))
            log(f"Installed {name}")

    # Uninstaller: copy this setup program into the install folder.
    uninstaller = os.path.join(target_dir, "tinysh-uninstall.exe")
    if getattr(sys, "frozen", False):
        try:
            shutil.copy2(sys.executable, uninstaller)
            uninstall_cmd = f'"{uninstaller}" --uninstall'
            log("Installed tinysh-uninstall.exe")
        except Exception as exc:
            script = os.path.abspath(sys.argv[0])
            uninstall_cmd = f'"{sys.executable}" "{script}" --uninstall'
            log(f"Could not copy uninstaller ({exc}); using script path")
    else:
        script = os.path.abspath(sys.argv[0])
        uninstall_cmd = f'"{sys.executable}" "{script}" --uninstall'

    # Uninstall entry (machine-wide).
    with winreg.CreateKeyEx(winreg.HKEY_LOCAL_MACHINE, UNINSTALL_KEY, 0, winreg.KEY_WRITE) as k:
        winreg.SetValueEx(k, "DisplayName", 0, winreg.REG_SZ, APP_NAME)
        winreg.SetValueEx(k, "DisplayVersion", 0, winreg.REG_SZ, APP_VERSION)
        winreg.SetValueEx(k, "Publisher", 0, winreg.REG_SZ, "tinysh contributors")
        winreg.SetValueEx(k, "InstallLocation", 0, winreg.REG_SZ, target_dir)
        winreg.SetValueEx(k, "DisplayIcon", 0, winreg.REG_SZ, os.path.join(target_dir, "tinysh.exe"))
        winreg.SetValueEx(k, "UninstallString", 0, winreg.REG_SZ, uninstall_cmd)
        winreg.SetValueEx(k, "NoModify", 0, winreg.REG_DWORD, 1)
        winreg.SetValueEx(k, "NoRepair", 0, winreg.REG_DWORD, 1)
    log("Registered tinysh in Apps & features")

    # System PATH (global).
    if add_path:
        try:
            if add_dir_to_system_path(target_dir):
                log("Added install folder to the system PATH")
            else:
                log("Install folder is already in the system PATH")
        except Exception as exc:
            log(f"Could not update system PATH: {exc}")

    # Shortcuts.
    exe_path = os.path.join(target_dir, "tinysh.exe")
    if add_start_menu:
        menu_dir = start_menu_dir()
        try:
            os.makedirs(menu_dir, exist_ok=True)
            lnk = os.path.join(menu_dir, "tinysh.lnk")
            if create_shortcut(lnk, exe_path, workdir=target_dir, description="tinysh shell"):
                log("Created Start Menu shortcut (all users)")
            else:
                log("Could not create Start Menu shortcut")
        except Exception as exc:
            log(f"Could not create Start Menu shortcut: {exc}")

    if add_desktop:
        lnk = os.path.join(public_desktop_dir(), "tinysh.lnk")
        if create_shortcut(lnk, exe_path, workdir=target_dir, description="tinysh shell"):
            log("Created Desktop shortcut (all users)")
        else:
            log("Could not create Desktop shortcut")

    log("Installation complete.")
    return target_dir


def perform_uninstall(log):
    target_dir = read_registry_str("InstallLocation") or default_install_dir()
    log(f"Removing {target_dir}")

    # System PATH.
    try:
        if remove_dir_from_system_path(target_dir):
            log("Removed install folder from the system PATH")
        else:
            log("Install folder was not in the system PATH")
    except Exception as exc:
        log(f"Could not update system PATH: {exc}")

    # Shortcuts.
    for lnk in (
        os.path.join(start_menu_dir(), "tinysh.lnk"),
        os.path.join(public_desktop_dir(), "tinysh.lnk"),
    ):
        try:
            if os.path.exists(lnk):
                os.remove(lnk)
                log(f"Removed {lnk}")
        except OSError:
            pass
    try:
        os.rmdir(start_menu_dir())
    except OSError:
        pass

    # Registry entry.
    try:
        winreg.DeleteKey(winreg.HKEY_LOCAL_MACHINE, UNINSTALL_KEY)
        log("Removed Apps & features entry")
    except OSError:
        pass

    # Files. If this program runs from inside the install folder, schedule
    # deletion after exit.
    running_inside = (
        getattr(sys, "frozen", False)
        and os.path.normcase(os.path.dirname(os.path.abspath(sys.executable)))
        == os.path.normcase(os.path.abspath(target_dir))
    )
    if running_inside:
        cmd = f'ping -n 3 127.0.0.1 >nul & rmdir /s /q "{target_dir}"'
        try:
            subprocess.Popen(["cmd", "/c", cmd], creationflags=CREATE_NO_WINDOW)
        except Exception:
            pass
        log("Scheduled removal of the install folder")
    else:
        shutil.rmtree(target_dir, ignore_errors=True)
        log("Removed install folder")
    log("Uninstall complete.")


# ---------------------------------------------------------------------------
# GUI
# ---------------------------------------------------------------------------

if tk is not None:
    class SetupWizard(tk.Tk):
        def __init__(self):
            super().__init__()
            self.title(f"tinysh {APP_VERSION} Setup")
            self.geometry("640x460")
            self.minsize(560, 400)

            self.install_dir = tk.StringVar(value=default_install_dir())
            self.opt_path = tk.BooleanVar(value=True)
            self.opt_start = tk.BooleanVar(value=True)
            self.opt_desktop = tk.BooleanVar(value=False)
            self.open_folder = tk.BooleanVar(value=True)

            self.content = None
            self.log_widget = None
            self.installing = False
            self.install_done = False
            self.install_failed = False
            self.page_index = 0

            self.container = ttk.Frame(self, padding=16)
            self.container.pack(fill="both", expand=True)

            nav = ttk.Frame(self, padding=(16, 0, 16, 16))
            nav.pack(fill="x")
            self.btn_back = ttk.Button(nav, text="< Back", command=self.go_back)
            self.btn_next = ttk.Button(nav, text="Next >", command=self.go_next)
            self.btn_cancel = ttk.Button(nav, text="Cancel", command=self.cancel)
            self.btn_cancel.pack(side="right")
            self.btn_next.pack(side="right", padx=(0, 8))
            self.btn_back.pack(side="left")

            self.show_page(0)

        # -- navigation ----------------------------------------------------
        def show_page(self, index):
            if self.content is not None:
                self.content.destroy()
                self.content = None
            self.page_index = index
            builders = [
                self._page_welcome,
                self._page_dir,
                self._page_options,
                self._page_install,
                self._page_done,
            ]
            self.content = builders[index]()
            self.content.pack(fill="both", expand=True)

            self.btn_back.config(state="normal" if index == 1 else "disabled")
            if index == 0:
                self.btn_next.config(text="Next >", state="normal")
                self.btn_cancel.config(text="Cancel", state="normal")
            elif index in (1, 2):
                self.btn_next.config(text="Next >", state="normal")
                self.btn_cancel.config(text="Cancel", state="normal")
            elif index == 3:
                self.btn_next.config(text="Install", state="disabled")
                self.btn_cancel.config(text="Cancel", state="disabled")
            elif index == 4:
                self.btn_next.config(text="Finish", state="normal")
                self.btn_cancel.config(text="Cancel", state="disabled")
                self.btn_back.config(state="disabled")

        def go_back(self):
            if self.page_index == 1 and not self.installing:
                self.show_page(0)

        def go_next(self):
            if self.page_index == 0:
                self.show_page(1)
            elif self.page_index == 1:
                path = self.install_dir.get().strip()
                if not path:
                    messagebox.showerror("tinysh Setup", "Enter an install folder.")
                    return
                self.install_dir.set(os.path.abspath(path))
                self.show_page(2)
            elif self.page_index == 2:
                self.show_page(3)
            elif self.page_index == 4:
                if self.open_folder.get():
                    self._open_install_folder()
                self.destroy()

        def cancel(self):
            if not self.installing:
                self.destroy()

        # -- pages ---------------------------------------------------------
        def _title(self, parent, text):
            lbl = ttk.Label(parent, text=text, font=("Segoe UI", 15, "bold"))
            lbl.pack(anchor="w", pady=(0, 12))
            return lbl

        def _page_welcome(self):
            f = ttk.Frame(self.container)
            self._title(f, f"Welcome to tinysh {APP_VERSION} Setup")
            ttk.Label(
                f,
                text=(
                    "This wizard installs tinysh for all users of this computer "
                    "(global install)."
                ),
                wraplength=580,
                justify="left",
            ).pack(anchor="w", pady=(0, 10))
            ttk.Label(
                f,
                text=(
                    f"tinysh will be installed to:\n    {default_install_dir()}\n\n"
                    "The setup can add the install folder to the system PATH, "
                    "create Start Menu shortcuts for all users, and add an "
                    "uninstall entry in Apps & features.\n\n"
                    "Administrator rights are required. Continue to Start."
                ),
                wraplength=580,
                justify="left",
            ).pack(anchor="w")
            return f

        def _page_dir(self):
            f = ttk.Frame(self.container)
            self._title(f, "Choose install folder")
            ttk.Label(f, text="Install tinysh to this folder:").pack(anchor="w", pady=(0, 6))
            row = ttk.Frame(f)
            row.pack(fill="x")
            entry = ttk.Entry(row, textvariable=self.install_dir)
            entry.pack(side="left", fill="x", expand=True)

            def browse():
                chosen = filedialog.askdirectory(initialdir=self.install_dir.get() or "C:\\")
                if chosen:
                    self.install_dir.set(os.path.join(chosen, APP_NAME) if os.path.basename(chosen).lower() != APP_NAME else chosen)

            ttk.Button(row, text="Browse...", command=browse).pack(side="left", padx=(8, 0))
            ttk.Label(
                f,
                text="This setting applies to every user of this computer.",
                wraplength=580,
                justify="left",
            ).pack(anchor="w", pady=(14, 0))
            return f

        def _page_options(self):
            f = ttk.Frame(self.container)
            self._title(f, "Setup options")
            ttk.Label(
                f,
                text="These options apply to all users (global install):",
            ).pack(anchor="w", pady=(0, 10))
            ttk.Checkbutton(
                f,
                text="Add the install folder to the system PATH",
                variable=self.opt_path,
            ).pack(anchor="w", pady=4)
            ttk.Checkbutton(
                f,
                text="Create Start Menu shortcuts (all users)",
                variable=self.opt_start,
            ).pack(anchor="w", pady=4)
            ttk.Checkbutton(
                f,
                text="Create a Desktop shortcut (all users)",
                variable=self.opt_desktop,
            ).pack(anchor="w", pady=4)
            return f

        def _page_install(self):
            f = ttk.Frame(self.container)
            self._title(f, "Installing tinysh")
            self.log_widget = tk.Text(f, height=12, state="disabled", wrap="word")
            self.log_widget.pack(fill="both", expand=True)
            self.installing = True
            self.install_done = False
            self.install_failed = False
            self.after(150, self._run_install)
            return f

        def _log(self, msg):
            if self.log_widget is None:
                return
            self.log_widget.config(state="normal")
            self.log_widget.insert("end", msg + "\n")
            self.log_widget.see("end")
            self.log_widget.config(state="disabled")
            self.update_idletasks()

        def _run_install(self):
            try:
                perform_install(
                    self.install_dir.get(),
                    self.opt_path.get(),
                    self.opt_start.get(),
                    self.opt_desktop.get(),
                    self._log,
                )
                self.install_done = True
            except Exception as exc:
                self.install_failed = True
                self._log(f"Install failed: {exc}")
                messagebox.showerror("tinysh Setup", f"Install failed:\n{exc}")
            self.installing = False
            if self.install_done:
                self.show_page(4)
            else:
                # Stay on the log page; allow retry/close.
                self.btn_cancel.config(text="Close", state="normal")
                self.btn_next.config(text="Retry", state="normal")

        def _page_done(self):
            f = ttk.Frame(self.container)
            self._title(f, "tinysh is installed")
            ttk.Label(
                f,
                text=(
                    f"tinysh was installed to:\n    {self.install_dir.get()}\n\n"
                    "Open a new terminal to use the updated PATH.\n"
                    "Run 'tinysh' to start the shell."
                ),
                wraplength=580,
                justify="left",
            ).pack(anchor="w", pady=(0, 12))
            ttk.Checkbutton(
                f,
                text="Open the install folder",
                variable=self.open_folder,
            ).pack(anchor="w")
            return f

        def _open_install_folder(self):
            if sys.platform != "win32":
                return
            try:
                os.startfile(self.install_dir.get())
            except Exception:
                pass


# ---------------------------------------------------------------------------
# Entry point
# ---------------------------------------------------------------------------

USAGE = """usage: tinysh-setup.exe [--uninstall]

  (no options)  run the setup wizard (global install)
  --uninstall   remove tinysh from this computer
  --help        show this help
"""


def main():
    args = sys.argv[1:]

    if "--help" in args or "-h" in args:
        print(USAGE, end="")
        return 0

    if sys.platform != "win32":
        print("tinysh setup wizard runs on Windows only.")
        return 1

    if "--uninstall" in args:
        if not is_admin():
            if elevate():
                return 0
            print("Administrator rights are required to uninstall tinysh.", file=sys.stderr)
            return 1
        if "--yes" not in args:
            if not messagebox.askyesno("tinysh Setup", "Remove tinysh and its system PATH entry?"):
                return 0
        perform_uninstall(lambda m: None)
        messagebox.showinfo("tinysh Setup", "tinysh was removed.")
        return 0

    if tk is None:
        print("tkinter is not available in this Python.", file=sys.stderr)
        return 1

    if not is_admin():
        if elevate():
            return 0
        messagebox.showerror("tinysh Setup", "Administrator rights are required for a global install.")
        return 1

    app = SetupWizard()
    app.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
