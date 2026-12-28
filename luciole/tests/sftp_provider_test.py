"""Run the provider suites against a private SFTP server. The user's SSH files are not used."""

import getpass
from pathlib import Path
import subprocess
import sys
import tempfile

from provider_server import SKIP, backend_installed, clean_up, find, free_port, listening, run_suites


def main():
    copy, move, transfer = sys.argv[1:]
    sshd = find("sshd")
    needed = [sshd, find("ssh"), find("ssh-keygen"), find("dbus-run-session")]
    if not all(needed) or not backend_installed("sftp"):
        print("sshd, ssh, dbus-run-session and the GVfs SFTP backend are needed; skipped")
        return SKIP
    root = Path(tempfile.mkdtemp(prefix="luciole-sftp-"))
    remote, local = root / "remote", root / "local"
    server = None
    try:
        remote.mkdir()
        (root / "bin").mkdir()
        for key in ("host", "user"):
            subprocess.run(["ssh-keygen", "-qt", "ed25519", "-N", "", "-f", root / key], check=True)
        port = free_port()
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
        if not listening(server, port):
            print(f"sshd cannot run here; skipped: {log.read_text() if log.exists() else ''}")
            return SKIP
        uri = f"sftp://{getpass.getuser()}@127.0.0.1:{port}{remote}"
        return run_suites(root, [
            [copy, "--provider", uri, remote, local],
            [copy, "--links", uri, remote, local],
            [move, "--provider", uri, remote],
            [transfer, "--provider", uri, remote, local],
        ])
    finally:
        clean_up(root, server)


if __name__ == "__main__":
    sys.exit(main())
