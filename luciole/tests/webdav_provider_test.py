"""Run the provider suites against a private WebDAV server: Apache, with one writable and one read-only folder."""

from pathlib import Path
import subprocess
import sys
import tempfile

from provider_server import SKIP, backend_installed, clean_up, find, free_port, listening, run_suites

MODULES = ("mpm_event", "unixd", "authz_core", "dav", "dav_fs", "mime", "dir")


def main():
    copy, transfer = sys.argv[1:]
    httpd = find("httpd", "apache2")
    folders = [Path(name) for name in ("/usr/lib64/httpd/modules", "/usr/lib/httpd/modules", "/usr/lib/apache2/modules")]
    modules = next((folder for folder in folders if (folder / "mod_dav_fs.so").exists()), None)
    if not httpd or not modules or not find("dbus-run-session") or not backend_installed("dav"):
        print("Apache with mod_dav_fs, dbus-run-session and the GVfs WebDAV backend are needed; skipped")
        return SKIP
    root = Path(tempfile.mkdtemp(prefix="luciole-webdav-"))
    files, local = root / "files", root / "local"
    server = None
    try:
        for folder in (files / "writable", files / "readonly"):
            folder.mkdir(parents=True)
        port = free_port()
        # Some distributions build a few of these into the server.
        load = "".join(
            f"LoadModule {name}_module {modules}/mod_{name}.so\n"
            for name in MODULES
            if (modules / f"mod_{name}.so").exists()
        )
        (root / "mime.types").touch()
        (root / "httpd.conf").write_text(
            f"ServerRoot {root}\nServerName 127.0.0.1\nListen 127.0.0.1:{port}\n{load}"
            f"PidFile {root}/httpd.pid\nErrorLog {root}/error.log\nTypesConfig {root}/mime.types\n"
            f"DavLockDB {root}/lock\nDocumentRoot {files}\nDirectoryIndex disabled\n"
            f"<Directory {files}>\nRequire all granted\nDav On\n</Directory>\n"
            f"<Directory {files}/readonly>\n<LimitExcept GET HEAD OPTIONS PROPFIND>\n"
            "Require all denied\n</LimitExcept>\n</Directory>\n"
        )
        server = subprocess.Popen([httpd, "-f", root / "httpd.conf", "-DFOREGROUND"])
        if not listening(server, port):
            log = root / "error.log"
            print(f"Apache cannot run here; skipped: {log.read_text() if log.exists() else ''}")
            return SKIP
        uri = f"dav://127.0.0.1:{port}"
        arguments = [f"{uri}/writable", files / "writable", local, f"{uri}/readonly", files / "readonly"]
        return run_suites(root, [
            [copy, "--portable-provider", *arguments],
            [transfer, "--portable-provider", *arguments],
        ])
    finally:
        clean_up(root, server)


if __name__ == "__main__":
    sys.exit(main())
