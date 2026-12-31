"""Talk to the real Assuan server without a compositor or a running GnuPG agent."""

from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


class Protocol(unittest.TestCase):
    def exchange(self, *commands):
        with tempfile.TemporaryDirectory() as home:
            env = dict(HOME=home, XDG_RUNTIME_DIR=home, WAYLAND_DISPLAY="missing",
                       XDG_CONFIG_HOME=home, XDG_DATA_HOME=home, XDG_CACHE_HOME=home, XDG_STATE_HOME=home)
            process = subprocess.Popen([binary], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                       stderr=subprocess.PIPE, env=env)
            self.addCleanup(process.kill)
            stdout, stderr = process.communicate(b'\n'.join((*commands, b'BYE', b'')), timeout=5)
        self.assertEqual(process.returncode, 0, stderr)
        responses = stdout.splitlines()
        self.assertTrue(responses.pop(0).startswith(b'OK '))
        self.assertTrue(responses.pop().startswith(b'OK'))
        return process.pid, responses

    def test_agent_setup(self):
        pid, lines = self.exchange(b'GETINFO flavor', b'GETINFO pid', b'OPTION ttyname=/dev/tty1',
                                   b'OPTION default-ok=_Unlock', b'OPTION default-prompt=Your%20PIN',
                                   b'SETTITLE GnuPG', b'SETKEYINFO n/demo', b'SETDESC %C3%A9%0A100%25',
                                   b'SETPROMPT PIN:', b'SETCANCEL _Cancel', b'SETERROR Try again',
                                   b'SETTIMEOUT 0', b'RESET')
        self.assertEqual(lines, [b'D pollen', b'OK', f'D {pid}'.encode()] + [b'OK'] * 12)

    def test_invalid_commands_do_not_desynchronize_session(self):
        _, lines = self.exchange(b'SETDESC %ff', b'SETDESC %00', b'SETDESC incomplete%2', b'SETTIMEOUT 6s',
                                 b'SETTIMEOUT -1', b'SETTIMEOUT 4294967296', b'OPTION nonexistent',
                                 b'GETINFO flavor')
        self.assertEqual(len(lines), 9)
        self.assertTrue(all(line.startswith(b'ERR ') for line in lines[:-2]))
        self.assertEqual(lines[-2:], [b'D pollen', b'OK'])

    def test_missing_display_never_returns_data(self):
        _, lines = self.exchange(b'GETPIN', b'RESET', b'GETPIN')
        self.assertEqual(len(lines), 3)
        for line in (lines[0], lines[2]):
            # GPG_ERR_SOURCE_PINENTRY and GPG_ERR_NO_PIN_ENTRY
            self.assertEqual(line.split()[:2], [b'ERR', str((5 << 24) | 85).encode()])
        self.assertEqual(lines[1], b'OK')


if __name__ == '__main__':
    binary = Path(sys.argv.pop(1)).absolute()
    unittest.main()
