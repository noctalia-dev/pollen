"""Run the provider suites against a private SFTP server on the loopback interface.

The server, its keys, the session bus and GVfs all live in one temporary folder; the user's SSH files are not used.
"""

import getpass
import os
from pathlib import Path
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time

SKIP = 77


def find(name):
    return shutil.which(name, path=os.environ.get("PATH", "") + ":/usr/sbin:/usr/local/sbin")


def stop_session(runtime):
    """GVfs daemons outlive their bus, so find them by their runtime folder."""
    marker = f"XDG_RUNTIME_DIR={runtime}".encode()
    for process in Path("/proc").iterdir():
        try:
            if process.name.isdigit() and marker in (process / "environ").read_bytes().split(b"\0"):
                os.kill(int(process.name), signal.SIGTERM)
        except OSError:
            pass


def main():
    copy, move, transfer = sys.argv[1:]
    sshd = find("sshd")
    needed = [sshd, find("ssh"), find("ssh-keygen"), find("dbus-run-session")]
    if not all(needed) or not Path("/usr/share/gvfs/mounts/sftp.mount").exists():
        print("sshd, ssh, dbus-run-session and the GVfs SFTP backend are needed; skipped")
        return SKIP
    root = Path(tempfile.mkdtemp(prefix="luciole-sftp-"))
    runtime = root / "run"
    server = None
    try:
        for name in ("run", "bin", "home", "remote", "local"):
            (root / name).mkdir(mode=0o700)
        for key in ("host", "user"):
            subprocess.run(["ssh-keygen", "-qt", "ed25519", "-N", "", "-f", root / key], check=True)
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        (root / "sshd.conf").write_text(
            f"Port {port}\nListenAddress 127.0.0.1\nHostKey {root}/host\nPidFile none\n"
            f"AuthorizedKeysFile {root}/user.pub\nStrictModes no\nUsePAM no\nPasswordAuthentication no\n"
            "Subsystem sftp internal-sftp\n"
        )
        host_key = " ".join((root / "host.pub").read_text().split()[:2])
        (root / "known_hosts").write_text(f"[127.0.0.1]:{port} {host_key}\n")
        (root / "ssh.conf").write_text(
            f"Host *\n  IdentityFile {root}/user\n  IdentitiesOnly yes\n"
            f"  UserKnownHostsFile {root}/known_hosts\n  GlobalKnownHostsFile /dev/null\n"
        )
        # GVfs runs `ssh` from PATH, and ssh ignores HOME.
        wrapper = root / "bin/ssh"
        wrapper.write_text(f'#!/bin/sh\nexec {find("ssh")} -F {root}/ssh.conf "$@"\n')
        wrapper.chmod(0o700)
        log = root / "sshd.log"
        server = subprocess.Popen([sshd, "-D", "-E", log, "-f", root / "sshd.conf"])
        for _ in range(100):
            if server.poll() is not None:
                print(f"sshd cannot run here; skipped: {log.read_text() if log.exists() else ''}")
                return SKIP
            with socket.socket() as probe:
                if probe.connect_ex(("127.0.0.1", port)) == 0:
                    break
            time.sleep(0.05)
        env = dict(os.environ, HOME=str(root / "home"), XDG_RUNTIME_DIR=str(runtime), GVFS_DISABLE_FUSE="1")
        env["PATH"] = f"{root}/bin:{env['PATH']}"
        env["TMPDIR"] = str(root / "local")
        for name in ("DISPLAY", "WAYLAND_DISPLAY", "SSH_AUTH_SOCK", "GIO_USE_VFS", "DBUS_SESSION_BUS_ADDRESS"):
            env.pop(name, None)
        remote, local = root / "remote", root / "local"
        uri = f"sftp://{getpass.getuser()}@127.0.0.1:{port}{remote}"
        for command in (
            [copy, "--provider", uri, remote, local],
            [copy, "--links", uri, remote, local],
            [move, "--provider", uri, remote],
            [transfer, "--provider", uri, remote, local],
        ):
            print("Running", Path(command[0]).name, command[1], flush=True)
            result = subprocess.run(["dbus-run-session", "--", *command], env=env, check=False, timeout=120)
            if result.returncode != 0:
                return result.returncode
        return 0
    finally:
        if server is not None:
            server.terminate()
            server.wait()
        stop_session(runtime)
        shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
