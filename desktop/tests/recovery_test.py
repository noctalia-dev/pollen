"""Exercise Desktop recovery without starting a compositor or Desktop."""

from pathlib import Path
import signal
import socket
import stat
import subprocess
import sys
import tempfile
import unittest


class Recovery(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.env = dict(HOME=temp.name, XDG_STATE_HOME=str(root / 'state'), XDG_CACHE_HOME=str(root / 'cache'))
        self.reports = root / 'state/pollen/crashes'
        self.log = root / 'cache/pollen-desktop/pollen-desktop.log'

    def record(self, pid, success=True, start='100'):
        result = subprocess.run([helper, '--record', start, str(pid), '137', '2'],
                                env=self.env, capture_output=True, timeout=5)
        self.assertEqual(result.returncode == 0, success, result.stderr)

    def test_watch_session_end(self):
        # A closed heartbeat socket ends monitoring, even with unread beats.
        desktop, monitor = socket.socketpair()
        compositor, display = socket.socketpair()
        with desktop, monitor, compositor, display:
            compositor.sendall(b'pending Wayland data')
            desktop.sendall(b'...')
            desktop.shutdown(socket.SHUT_WR)
            result = subprocess.run([helper, '--watch', str(display.fileno())], stdin=monitor,
                                    pass_fds=(display.fileno(),), env=self.env, capture_output=True, timeout=5)
            display.settimeout(1)
            self.assertEqual(display.recv(64), b'pending Wayland data')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertFalse(self.reports.exists())

    def test_watch_frozen_logout(self):
        # Give the watcher a disposable parent that never responds to logout.
        # Only the compositor goes away, leaving both heartbeat ends open.
        result = subprocess.run([sys.executable, '-c', '''
import socket, subprocess, sys
desktop, monitor = socket.socketpair()
compositor, display = socket.socketpair()
watcher = subprocess.Popen([sys.argv[1], '--watch', str(display.fileno())],
                           stdin=monitor, pass_fds=(display.fileno(),))
compositor.close()
sys.exit(watcher.wait())
''', helper], env=self.env, capture_output=True, timeout=6)
        self.assertEqual(result.returncode, -signal.SIGKILL, result.stderr)
        self.assertFalse(self.reports.exists())

    def test_watch_requires_parent_socket(self):
        compositor, display = socket.socketpair()
        with compositor, display:
            result = subprocess.run([helper, '--watch', str(display.fileno())], stdin=subprocess.DEVNULL,
                                    pass_fds=(display.fileno(),), env=self.env, capture_output=True, timeout=5)
        self.assertNotEqual(result.returncode, 0)

    def test_reports(self):
        # A startup failure can precede log initialization.
        self.record(1, success=False, start='9999999999999999999')
        self.assertFalse(self.reports.exists())
        self.record(1)
        latest = self.reports / 'desktop-1.txt'
        self.assertIn('Started: 1970-01-01 00:01:40 UTC', latest.read_text())
        self.assertNotIn('Restart requested', latest.read_text())
        self.assertIn('Wait status: 137', latest.read_text())
        self.assertEqual(stat.S_IMODE(self.reports.stat().st_mode), 0o700)
        self.log.parent.mkdir(parents=True)
        self.log.write_bytes(b'[100-4] ' + b'x' * 1023 + b'\n' + (b'[100-4] ' + b'y' * 1023 + b'\n') * 64
                             + b'[101-4] different launch\n[100-5] different process\n')
        for pid in (2, 3, 4):
            self.record(pid)
        self.assertEqual(len(list(self.reports.iterdir())), 3)
        for slot, pid in enumerate((4, 3, 2), 1):
            path = self.reports / f'desktop-{slot}.txt'
            self.assertEqual(stat.S_IMODE(path.stat().st_mode), 0o600)
            header, log = path.read_bytes().split(b'\n\n', 1)
            self.assertIn(f'PID: {pid}\n'.encode(), header)
            self.assertEqual(log, (b'y' * 1023 + b'\n') * 64 if pid == 4 else b'')

        before = {path: path.read_bytes() for path in self.reports.iterdir()}
        (self.reports / 'pending').mkdir()
        self.record(5, success=False)
        self.assertEqual(before, {path: path.read_bytes() for path in before})

    def test_report_privacy(self):
        self.log.parent.mkdir(parents=True)
        messages = [
            'file error /home/alex/Documents/private project',
            f'avatar {self.env["HOME"]}/private avatar.png',
            'GET https://private.test/query',
            'GetSecrets prompt ssid="private network"',
            'Connect failed for private network: timeout',
            'Connect dispatch failed for private network: timeout',
            'ActivateConnection(vpn) failed name=private office path=/network',
            'google account private-id refresh token lookup failed',
            "caldav account private-id: calendar 'Private appointment calendar' failed to load",
            "caldav calendar 'Alex's schedule': skipped resource uid=private summary='private meeting'",
            "caldav REPORT for calendar 'private' failed http=403",
            'ignoring invalid last sync time for calendar account private-id',
            'events parse error for calendar private calendar: invalid event',
            'vdir account private-id found no calendar collections',
            'vdir collection private-id exceeded the per-account event limit',
            'ics account private-id is missing server_url',
            'iCalendar parsing was cancelled for id private-id',
            'iCalendar recurrence expansion exceeded the work limit for /srv/private.ics',
            'The URL for private-id returned an invalid ICS calendar',
            'The file /srv/private.ics contains an invalid ICS calendar',
            'command failed to launch: echo private',
            'Authorization: Bearer private',
            '{"access_token":"private"}',
            'api_token=private',
            'address private@test.example 192.168.10.1 00:11:22:33:44:55 2001:db8::1',
            'renderer failed to initialize',
        ]
        original = ''.join(f'[100-1] {line}\n' for line in messages)
        self.log.write_text(original)
        self.record(1)
        report = (self.reports / 'desktop-1.txt').read_text()
        for value in ('private', 'alex', '192.168', '00:11:22', '2001:db8'):
            self.assertNotIn(value, report)
        self.assertIn('renderer failed to initialize', report)
        self.assertEqual(self.log.read_text(), original)

    def test_symlinks(self):
        self.reports.parent.mkdir(parents=True)
        target = self.reports.parent / 'other'
        target.mkdir()
        self.reports.symlink_to(target)
        self.record(1, success=False)
        self.assertFalse(list(target.iterdir()))
        self.reports.unlink()
        self.log.parent.mkdir(parents=True)
        private = target / 'private'
        private.write_text('[100-1] private\n')
        self.log.symlink_to(private)
        self.record(1)
        self.assertNotIn('private', (self.reports / 'desktop-1.txt').read_text())


if __name__ == '__main__':
    helper = Path(sys.argv.pop(1))
    unittest.main()
