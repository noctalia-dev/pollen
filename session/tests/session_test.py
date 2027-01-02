"""Run the session with a private launcher, compositor and Desktop."""

import json
from pathlib import Path
import re
import socket
import subprocess
import sys
import tempfile
import unittest


class SessionEntry(unittest.TestCase):
    def test_desktop_entry(self):
        lines = desktop_entry.read_text().splitlines()
        command, = [line.removeprefix('Exec=') for line in lines if line.startswith('Exec=')]
        expected = session_path.replace('%', '%%')
        if re.search(r"""[ \t\n\r"'\\><~|&;$*?#()`]""", expected):
            escaped = re.sub(r'(["`$\\])', r'\\\1', expected)
            expected = '"' + escaped.replace('\\', '\\\\').replace('\n', r'\n').replace('\r', r'\r') + '"'
        self.assertEqual(command, expected)


class Session(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        bindir = self.root / 'session bin $HOME'
        bindir.mkdir()
        self.session = bindir / 'pollen-session'
        self.desktop = bindir / 'pollen-desktop'
        self.agent = bindir / 'pollen-polkit'
        self.recovery = bindir / 'pollen-desktop-recovery'
        self.launcher = bindir / 'start-umbriel-desktop'
        self.compositor = bindir / 'umbriel'
        self.profile = Path(__file__).resolve().parents[1] / 'umbriel.toml'
        self.env = dict(HOME=temp.name, PATH=str(bindir), UMBRIEL_DEFAULT_CONFIG=str(self.root / 'base.toml'))
        (self.root / 'base.toml').touch()
        template = self.profile.with_name('pollen-session.in').read_text()
        codes = self.profile.parents[1] / 'protocols/pollen-desktop-ipc/recovery.ini'
        self.codes = dict(line.split('=', 1) for line in codes.read_text().splitlines())
        for name, code in self.codes.items():
            template = template.replace(f'@{name}@', code)
        self.program(self.session, template.replace('@SESSION@', str(self.session))
                     .replace('@DESKTOP@', str(self.desktop)).replace('@PROFILE@', str(self.profile))
                     .replace('@POLKIT@', str(self.agent)).replace('@RECOVERY@', str(self.recovery)))
        self.program(self.agent, '#!/bin/sh\nexit 0\n')
        self.program(self.recovery, '#!/bin/sh\nexit 1\n')
        self.program(self.desktop, '#!/bin/sh\nexit 0\n')
        self.program(self.compositor, f'''#!{sys.executable}
import json, os, sys
print(json.dumps([os.environ['UMBRIEL_DESKTOP_CONFIG'], *sys.argv[1:]]))
''')

    def program(self, path, source):
        path.write_text(source)
        path.chmod(0o700)

    def launch(self, *args, status=0, **env):
        result = subprocess.run([self.session, *args], env=self.env | env, timeout=10,
                                text=True, capture_output=True)
        self.assertEqual(result.returncode, status, result.stderr)
        return result.stdout

    def test_entry(self):
        self.launch(status=1)
        self.program(self.launcher, '#!/bin/sh\n[ "$#" = 2 ] && [ "$1" = pollen ] || exit 2\n'
                                    'exec "$2" direct "${2%/*}/umbriel"\n')
        *args, startup = json.loads(self.launch())
        self.assertEqual(args, [str(self.profile), '--overrides',
                         str(self.root / '.local/state/pollen/umbriel.toml'), '-s'])
        # A compositor profile can replace PATH or select a different installation.
        tools = self.root / 'tools'
        tools.mkdir()
        self.program(tools / 'pollen-session', '#!/bin/sh\nexit 2\n')
        self.program(self.desktop, '''#!/bin/sh
if [ "$1" = --session-autostart ]; then
    echo autostart
    exit 0
fi
echo started
if [ ! -f "$HOME/retried" ]; then
    : > "$HOME/retried"
    exit 1
fi
''')
        with socket.socket(socket.AF_UNIX) as sock:
            path = str(self.root / 'ipc')
            sock.bind(path)
            result = subprocess.run(['/bin/sh', '-c', startup], check=True, timeout=5,
                                    env=self.env | dict(PATH=str(tools), UMBRIEL_SOCKET=path),
                                    capture_output=True, text=True)
            self.assertCountEqual(result.stdout.splitlines(), ['autostart', 'started', 'started'])
        self.desktop.unlink()
        self.launch(status=1)

    def test_per_account_state(self):
        self.program(self.desktop, '#!/bin/sh\nif [ "$1" = --session-autostart ]; then echo autostart; fi\n')
        custom = self.root / "custom 'state' $HOME"
        saved = custom / 'pollen/umbriel.toml'
        saved.parent.mkdir(parents=True)
        saved.write_text('[keybinds]\n"Mod+u" = "screenshot-output"\n')
        for mode in ('systemd', 'dinit'):
            for state in ('', 'relative', str(custom)):
                home = self.root / mode
                target = saved if state == str(custom) else home / '.local/state/pollen/umbriel.toml'
                output = self.launch(mode, self.compositor, XDG_STATE_HOME=state, HOME=str(home))
                args = json.loads(output)
                if mode == 'dinit':
                    startup = args.pop()
                    self.assertEqual(args.pop(), '-s')
                    self.assertEqual(subprocess.check_output(['/bin/sh', '-c', startup], env=self.env,
                                                            text=True, timeout=5), 'autostart\n')
                self.assertEqual(args, [str(self.profile), '--overrides', str(target)])
                self.assertFalse(home.exists())
        self.assertIn('Mod+u', saved.read_text())
        self.launch('direct', self.compositor, HOME='', status=1)
        self.launch('direct', self.compositor, UMBRIEL_DEFAULT_CONFIG='', status=1)
        self.launch('direct', 'umbriel', status=2)
        self.launch('unknown', self.compositor, status=2)

    def test_kwallet(self):
        env = dict(PAM_KWALLET5_LOGIN=str(self.root / "wallet socket"))
        args = json.loads(self.launch('systemd', self.compositor, **env))
        self.assertEqual(args[-2:], ['-s', 'systemctl --user start plasma-kwallet-pam.service'])
        for mode in ('direct', 'dinit'):
            self.assertEqual(self.launch(mode, self.compositor, **env), self.launch(mode, self.compositor))
        self.program(self.launcher.with_name('systemctl'), '#!/bin/sh\necho "$@"\n')
        self.assertEqual(self.launch('--logout', **env), '--user unset-environment PAM_KWALLET5_LOGIN\n')

    def test_theme_location(self):
        self.program(self.compositor, '#!/bin/sh\necho "$POLLEN_CONFIG_HOME"\n')
        custom = str(self.root / 'custom config')
        for config, expected in (('', f'{self.root}/.config'), ('relative', f'{self.root}/.config'), (custom, custom)):
            self.assertEqual(self.launch('systemd', self.compositor, XDG_CONFIG_HOME=config), expected + '\n')

    def test_session_appearance(self):
        defaults = dict(QT_STYLE_OVERRIDE='Style $HOME', QT_QPA_PLATFORMTHEME='kde', KDE_SESSION_VERSION='6')
        lines = '\n'.join(f'{key}={value}' for key, value in defaults.items())
        self.program(self.desktop, f"""#!/bin/sh
if [ "${{1:-}}" = --session-appearance ]; then
  printf '%s\\n' '{lines}'
else
  echo "${{QT_STYLE_OVERRIDE-unset}}|${{QT_QPA_PLATFORMTHEME-unset}}|${{KDE_SESSION_VERSION-unset}}"
fi
""")
        self.program(self.compositor, f'''#!{sys.executable}
import json, os
print(json.dumps({{key: os.getenv(key) for key in {tuple(defaults)}}}))
''')
        calls = self.root / 'calls'
        for program in ('systemctl', 'dinitctl', 'dbus-update-activation-environment'):
            self.program(self.session.with_name(program), '''#!/bin/sh
echo "${0##*/} $* [${QT_STYLE_OVERRIDE-unset}]" >> "$HOME/calls"
''')
        bus = dict(DBUS_SESSION_BUS_ADDRESS='unix:path=/unused')
        for mode in ('direct', 'systemd', 'dinit'):
            calls.write_text('')
            self.assertEqual(json.loads(self.launch(mode, self.compositor, **bus)), defaults)
            if mode == 'systemd':
                self.launch('--logout', POLLEN_SESSION_APPEARANCE=lines, **defaults, **bus)
            events = calls.read_text().splitlines()
            updates = [line for line in events if line.startswith('dbus-update-activation-environment ')]
            self.assertEqual(len(updates), 2)
            self.assertTrue(updates[0].endswith(' [Style $HOME]'))
            self.assertTrue(updates[1].endswith(' []'))
            for name in defaults:
                self.assertIn(name, updates[0].split())
                self.assertIn(name, updates[1].split())
            if mode != 'direct':
                self.assertIn('import-environment' if mode == 'systemd' else 'setenv', events[0])
                self.assertIn('unset-environment' if mode == 'systemd' else 'unsetenv', events[2])

        with socket.socket(socket.AF_UNIX) as sock:
            path = str(self.root / 'ipc')
            sock.bind(path)
            for mode in ('--direct', '--desktop'):
                actual = self.launch(mode, UMBRIEL_SOCKET=path, POLLEN_SESSION_APPEARANCE=lines,
                                     **(defaults | {'QT_QPA_PLATFORMTHEME': 'gtk3'}))
                self.assertEqual(actual, 'unset|gtk3|unset\n')

    def test_qt_config_dirs(self):
        private = self.root / 'session colors'
        original = '/custom path:/etc/xdg'
        bus = dict(DBUS_SESSION_BUS_ADDRESS='unix:path=/unused')
        self.program(self.desktop, f"""#!/bin/sh
if [ "${{1:-}}" = --session-appearance ]; then
    echo "XDG_CONFIG_DIRS={private}:${{XDG_CONFIG_DIRS:-/etc/xdg}}"
else
    echo "${{XDG_CONFIG_DIRS-unset}}"
fi
""")
        self.program(self.compositor, f'''#!{sys.executable}
import json, os
print(json.dumps([os.environ['XDG_CONFIG_DIRS'], os.environ['POLLEN_SESSION_APPEARANCE']]))
''')
        calls = self.root / 'calls'
        for program in ('systemctl', 'dinitctl', 'dbus-update-activation-environment'):
            self.program(self.session.with_name(program), '''#!/bin/sh
echo "${0##*/} $* [${XDG_CONFIG_DIRS-unset}]" >> "$HOME/calls"
''')
        with socket.socket(socket.AF_UNIX) as sock:
            path = str(self.root / 'ipc')
            sock.bind(path)
            for mode in ('direct', 'systemd', 'dinit'):
                for inherited in ({}, dict(XDG_CONFIG_DIRS=''), dict(XDG_CONFIG_DIRS=original)):
                    calls.write_text('')
                    dirs, marker = json.loads(self.launch(mode, self.compositor, **inherited, **bus))
                    previous = inherited.get('XDG_CONFIG_DIRS', '')
                    self.assertEqual(dirs, f"{private}:{previous or '/etc/xdg'}")
                    env = dict(XDG_CONFIG_DIRS=dirs, POLLEN_SESSION_APPEARANCE=marker, **bus)
                    if mode == 'systemd':
                        self.launch('--logout', **env)
                    events = calls.read_text().splitlines()
                    updates = [line for line in events if line.startswith('dbus-update-activation-environment ')]
                    self.assertEqual(updates, [f'dbus-update-activation-environment XDG_CONFIG_DIRS [{dirs}]',
                                               f'dbus-update-activation-environment XDG_CONFIG_DIRS [{previous}]'])
                    if mode != 'direct' and inherited:
                        self.assertIn(f' XDG_CONFIG_DIRS [{previous}]', events[-2])
                    self.assertEqual(self.launch('--desktop', UMBRIEL_SOCKET=path, **env),
                                     inherited.get('XDG_CONFIG_DIRS', 'unset') + '\n')
                    env['XDG_CONFIG_DIRS'] = '/override'
                    self.assertEqual(self.launch('--desktop', UMBRIEL_SOCKET=path, **env), '/override\n')

    def test_direct_appearance_from_login(self):
        self.program(self.session.with_name('dbus-update-activation-environment'), '''#!/bin/sh
echo "$*" > "$HOME/activation"
''')
        self.launch('direct', self.compositor, DBUS_SESSION_BUS_ADDRESS='unix:path=/unused',
                    QT_QPA_PLATFORMTHEME='gtk3', GTK_THEME='Adwaita')
        self.assertCountEqual((self.root / 'activation').read_text().split(), ['QT_QPA_PLATFORMTHEME', 'GTK_THEME'])

    def test_direct_agent(self):
        self.program(self.session, self.session.read_text().replace('command -p sleep 1', ':')
                     .replace('now=$(session_seconds)', 'now=100'))
        self.program(self.agent, '#!/bin/sh\necho agent\nexit "$STATUS"\n')
        self.program(self.desktop, '#!/bin/sh\necho desktop\n')
        self.program(self.recovery, '#!/bin/sh\necho unexpected\nexit 1\n')
        with socket.socket(socket.AF_UNIX) as sock:
            path = str(self.root / 'ipc')
            sock.bind(path)
            # A competing agent exits cleanly. Only a crash should consume retries.
            for status, starts in [('0', 1), ('1', 5), (self.codes['POLLEN_RESTART_DESKTOP'], 5)]:
                out = self.launch('--direct', STATUS=status, UMBRIEL_SOCKET=path)
                self.assertCountEqual(out.splitlines(), ['desktop'] + ['agent'] * starts)
            self.assertEqual(self.launch('--desktop', UMBRIEL_SOCKET=path), 'desktop\n')

    def test_terminal_retry(self):
        self.program(self.recovery, '#!/bin/sh\necho "$@"\nexit 1\n')
        self.assertEqual(self.launch('--restart-desktop', status=1), '--restart\n')
        self.launch('--restart-desktop', 'extra', status=2)

    def test_desktop_restart(self):
        # Advance the clock at each failure without depending on worker speed.
        self.program(self.session, self.session.read_text().replace('command -p sleep 1', ':')
                     .replace('now=$(session_seconds)', 'read -r now < "$HOME/clock"'))
        self.program(self.recovery, f'''#!/bin/sh
if [ "$1" = --record ] || [ "$1" = --discard ]; then
    read -r run pid < "$HOME/run"
    [ "$2" = "$run" ] && [ "$3" = "$pid" ] || exit 2
    if [ "$1" = --discard ]; then echo discard; exit 0; fi
    [ "$4" = 42 ] || exit 2
    echo "report $5"
    if [ "$STOP" = disk-full ]; then exit 1; fi
    exit 0
fi
[ "$#" = 0 ] || exit 2
if [ "$POLLEN_DESKTOP_SKIP_PLUGINS" = 1 ]; then
    echo "recovery without plugins"
    exit 0
fi
echo recovery
if [ "$STOP" = plugins ] || [ "$STOP" = plugins-retry ]; then exit {self.codes['POLLEN_RESTART_WITHOUT_PLUGINS']}; fi
if [ "$STOP" = retry ] && [ ! -f "$HOME/restarted" ]; then
    : > "$HOME/restarted"
    exit 0
fi
exit 1
''')
        self.program(self.desktop, rf'''#!{sys.executable}
import os, sys
from pathlib import Path
print('started without plugins' if os.environ['POLLEN_DESKTOP_SKIP_PLUGINS'] == '1' else 'started')
root = Path(os.environ['HOME'])
(root / 'run').write_text(os.environ['POLLEN_DESKTOP_LOG_RUN'] + ' ' + str(os.getpid()) + '\n')
times = (root / 'times').read_text().split()
if not times:
    sys.exit(0)
event = times.pop(0)
(root / 'clock').write_text(event + '\n')
(root / 'times').write_text(' '.join(times))
if event == 'restart':
    sys.exit({self.codes['POLLEN_RESTART_DESKTOP']})
if os.environ['STOP'] == 'logout':
    os.unlink(os.environ['UMBRIEL_SOCKET'])
if os.environ['STOP'] == 'clean' and not times:
    sys.exit(0)
sys.exit(42)
''')
        with socket.socket(socket.AF_UNIX) as sock:
            path = str(self.root / 'ipc')
            sock.bind(path)
            burst = ['started', 'report 1', 'started', 'report 2', 'started', 'report 3', 'recovery']
            skipped = [line + ' without plugins' if line in ('started', 'recovery') else line for line in burst]
            for mode in ('--desktop', '--direct'):
                (self.root / 'restarted').unlink(missing_ok=True)
                for stop, times, expected in [
                    ('clean', '100 101', ['started', 'report 1', 'started']),
                    ('crash', '100 103 106', burst),
                    ('manual', '100 101 restart 103 104 105', burst[:4] + ['started'] + burst),
                    ('plugins', '100 101 102 103 restart', burst + skipped[:3] + ['started']),
                    ('plugins-retry', '100 101 102 103 104 105', burst + skipped + ['started']),
                    ('retry', '100 101 102 103 104 105', burst * 2),
                    ('disk-full', '100 101 102', burst),
                    ('rolling', '100 103 160 163 165', burst[:4] + ['started', 'report 2'] * 2 + burst[4:]),
                ]:
                    with self.subTest(mode=mode, stop=stop):
                        (self.root / 'times').write_text(times)
                        out = self.launch(mode, STOP=stop, UMBRIEL_SOCKET=path)
                        self.assertEqual(out.splitlines(), expected)
            (self.root / 'times').write_text('100')
            self.assertEqual(self.launch('--desktop', STOP='logout', UMBRIEL_SOCKET=path), 'started\ndiscard\n')


if __name__ == '__main__':
    desktop_entry = Path(sys.argv.pop(1))
    session_path = sys.argv.pop(1)
    unittest.main()
