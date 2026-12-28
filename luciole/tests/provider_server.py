"""Shared by the tests that run the provider suites against a private server on the loopback interface.

The server, the session bus and GVfs all live in one temporary folder; nothing of the user's session is used.
"""

import os
from pathlib import Path
import shutil
import signal
import socket
import subprocess
import time

SKIP = 77


def find(*names):
    path = os.environ.get("PATH", "") + ":/usr/sbin:/usr/local/sbin"
    return next((found for name in names if (found := shutil.which(name, path=path))), None)


def backend_installed(name):
    return Path(f"/usr/share/gvfs/mounts/{name}.mount").exists()


def free_port():
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


def listening(server, port):
    """Wait until `server` accepts connections; False when it exits instead."""
    for _ in range(100):
        if server.poll() is not None:
            return False
        with socket.socket() as probe:
            if probe.connect_ex(("127.0.0.1", port)) == 0:
                return True
        time.sleep(0.05)
    return False


def run_suites(root, commands):
    """Run each test program in its own session, with `root`/bin first in PATH. Returns the first failure, or 0."""
    for name in ("run", "home", "local"):
        (root / name).mkdir(mode=0o700, exist_ok=True)
    env = dict(os.environ, HOME=str(root / "home"), XDG_RUNTIME_DIR=str(root / "run"), GVFS_DISABLE_FUSE="1")
    for name in ("CONFIG", "CACHE", "DATA", "STATE"):
        env[f"XDG_{name}_HOME"] = str(root / "home" / name.lower())
    env["PATH"] = f"{root}/bin:{env['PATH']}"
    env["TMPDIR"] = str(root / "local")
    for name in ("DISPLAY", "WAYLAND_DISPLAY", "SSH_AUTH_SOCK", "GIO_USE_VFS", "DBUS_SESSION_BUS_ADDRESS"):
        env.pop(name, None)
    for command in commands:
        print("Running", Path(command[0]).name, command[1], flush=True)
        result = subprocess.run(["dbus-run-session", "--", *command], env=env, check=False, timeout=120)
        if result.returncode != 0:
            return result.returncode
    return 0


def clean_up(root, server):
    if server is not None:
        server.terminate()
        server.wait()
    # GVfs daemons outlive their bus, so find them by their runtime folder.
    marker = f"XDG_RUNTIME_DIR={root / 'run'}".encode()
    for process in Path("/proc").iterdir():
        try:
            if process.name.isdigit() and marker in (process / "environ").read_bytes().split(b"\0"):
                os.kill(int(process.name), signal.SIGTERM)
        except OSError:
            pass
    shutil.rmtree(root, ignore_errors=True)
