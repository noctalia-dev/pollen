"""Stage the login service for each init system without touching the host."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET


class GreeterService(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.stage = self.root / 'stage'
        greeter = Path(__file__).resolve().parents[1]
        # Only the packaging rules are needed. Never build or start a login screen in this test.
        shutil.copytree(greeter / 'service', self.root / 'service')
        shutil.copy(greeter.parent / 'meson.options', self.root)
        (self.root / 'meson.build').write_text("project('service-test')\nsubdir('service')\n")

    def meson(self, *args, error=None):
        result = subprocess.run(['meson', *args], cwd=self.root, text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if error:
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(error, result.stdout)
        else:
            self.assertEqual(result.returncode, 0, result.stdout)

    def install(self, tag='pollen-greeter'):
        self.meson('install', '-C', 'build', '--no-rebuild', '--destdir', self.stage, '--tags', tag)

    def test_appearance_service(self):
        self.meson('setup', 'build', '--prefix=/usr', '--libexecdir=lib/pollen')
        self.install()
        share = self.stage / 'usr/share'
        name = 'dev.noctalia.Pollen.Greeter'
        entry = (share / 'dbus-1/system-services' / (name + '.service')).read_text().splitlines()
        self.assertIn('Name=' + name, entry)
        self.assertIn('User=root', entry)
        self.assertIn('Exec=/usr/lib/pollen/pollen-login-appearance', entry)
        bus = ET.parse(share / 'dbus-1/system.d' / (name + '.conf'))
        owners = [p.get('user') for p in bus.findall('policy') if p.find(f"allow[@own='{name}']") is not None]
        self.assertEqual(owners, ['root'])
        policy = ET.parse(share / 'polkit-1/actions/dev.noctalia.pollen.greeter.policy')
        for action, active in [('configure', 'auth_admin'), ('disable', 'auth_admin'), ('update', 'yes')]:
            defaults = policy.find(f"action[@id='dev.noctalia.pollen.greeter.{action}']/defaults")
            self.assertEqual(defaults.findtext('allow_any'), 'no')
            self.assertEqual(defaults.findtext('allow_inactive'), 'no')
            self.assertEqual(defaults.findtext('allow_active'), active)
        self.meson('setup', 'build', '--reconfigure', '-Dgreeter_init=custom',
                   '-Dgreeter_state_dir=/var/lib/pollen-login-appearance', error='private session history')

    def test_opt_in_and_custom(self):
        for init in ('none', 'custom'):
            with self.subTest(init=init):
                reconfigure = ['--reconfigure'] if (self.root / 'build').exists() else []
                self.meson('setup', 'build', '--prefix=/usr', *reconfigure, '-Dgreeter_init=' + init)
                self.install()
                self.assertFalse((self.stage / 'etc').exists())
                self.assertFalse(list(self.stage.rglob('pollen-login*')))
        self.meson('setup', 'build', '--reconfigure', '-Dgreeter_service_dir=/etc/sv',
                   error='Select a native init system')

    def test_systemd(self):
        self.meson('setup', 'build', '--prefix=/opt/pollen', '-Dgreeter_init=systemd',
                   '-Dgreeter_service_dir=/lib/systemd/system', '-Dgreeter_dependencies=dbus.service',
                   '-Dgreeter_user=_greeter', '-Dgreeter_group=display', '-Dgreeter_vt=7',
                   '-Dgreeter_state_dir=/var/lib/pollen-login', '-Dgreeter_tmpfiles_dir=/lib/tmpfiles.d',
                   '-Dgreeter_umbriel=/usr/bin/umbriel', '-Dgreeter_pam_service=screen',
                   '-Dgreeter_user_pam_service=login')
        self.install('pollen-session')
        service = self.stage / 'lib/systemd/system/pollen-login.service'
        self.assertFalse(service.exists())
        self.install()
        unit = service.read_text().splitlines()
        self.assertIn('Conflicts=getty@tty7.service kmsconvt@tty7.service', unit)
        self.assertIn('Requires=dbus.service', unit)
        self.assertIn('After=dbus.service', unit)
        self.assertIn('ExecStart=/opt/pollen/bin/pollen-login', unit)
        self.assertFalse((self.stage / 'etc').exists())
        self.assertFalse((service.parent / 'display-manager.service').exists())
        rule = self.stage / 'lib/tmpfiles.d/pollen-greeter.conf'
        self.assertEqual(rule.read_text().strip(), 'd /var/lib/pollen-login :0700 :_greeter :display - -')
        self.assertFalse((self.stage / 'var/lib/pollen-login').exists())

    def test_other_services(self):
        stub = self.root / 'pollen-login'
        stub.write_text('#!/bin/sh\ntest "$#" = 0 || exit 2\necho started\n')
        stub.chmod(0o755)
        checker = self.root / 'sv'
        checker.write_text('#!/bin/sh\necho "$@"\nexit "$CHECK_STATUS"\n')
        checker.chmod(0o755)
        for init, deps in [('openrc', 'localmount,dbus'), ('dinit', 'login.target'), ('runit', '/run/service/dbus')]:
            with self.subTest(init=init):
                directory = '/etc/' + init
                reconfigure = ['--reconfigure'] if (self.root / 'build').exists() else []
                self.meson('setup', 'build', '--prefix=/usr', *reconfigure,
                           '-Dgreeter_init=' + init, '-Dgreeter_service_dir=' + directory,
                           '-Dgreeter_dependencies=' + deps, '-Dgreeter_logger=/bin/logger',
                           f'--bindir={self.root}', f'-Dgreeter_runit_sv={checker}',
                           '-Dgreeter_openrc_run=/usr/sbin/openrc-run')
                self.install()
                service = self.stage / directory[1:] / 'pollen-login'
                if init == 'runit':
                    for script in ['run', 'finish', 'log/run']:
                        self.assertTrue(os.access(service / script, os.X_OK))
                        subprocess.run(['sh', '-n', service / script], check=True)
                    self.assertIn('exec /bin/logger', (service / 'log/run').read_text())
                    service = service / 'run'
                    for status in (0, 1):
                        result = subprocess.run([service], cwd=service.parent, env=dict(CHECK_STATUS=str(status)),
                                                text=True, capture_output=True)
                        self.assertEqual(result.returncode, status)
                        self.assertIn('-w 30 check /run/service/dbus', result.stdout)
                        self.assertEqual('started' in result.stdout, status == 0)
                elif init == 'openrc':
                    self.assertTrue(os.access(service, os.X_OK))
                    subprocess.run(['sh', '-n', service], check=True)
                    self.assertTrue(service.read_text().startswith('#!/usr/sbin/openrc-run\n'))
                    script = '''need() { echo "$1"; }
provide() { echo "$1"; }
. "$1"
depend
"$command" ${command_args:-}
'''
                    output = subprocess.check_output(['sh', '-c', script, 'test', service], text=True)
                    self.assertEqual(output.splitlines(), ['localmount', 'dbus', 'display-manager',
                                                           'started'])
                else:
                    self.assertIn('depends-on: login.target', service.read_text())
                    self.assertIn(f'command = {stub}', service.read_text().splitlines())
                self.assertNotIn('greetd', service.read_text())

    def test_runit_retries(self):
        self.meson('setup', 'build', '-Dgreeter_init=runit', '-Dgreeter_service_dir=/etc/sv',
                   f'--bindir={self.root}')
        self.install()
        service = self.stage / 'etc/sv/pollen-login'
        (service / 'supervise').mkdir()
        # Give the staged hooks a deterministic clock and record delays without sleeping.
        for script in (service / 'run', service / 'finish'):
            script.write_text(script.read_text().replace('/proc/uptime', './uptime'))
        for name, body in [('pollen-login', 'exit 1'), ('sleep', 'echo "$1"')]:
            stub = self.root / name
            stub.write_text('#!/bin/sh\n' + body + '\n')
            stub.chmod(0o755)
        env = dict(os.environ, PATH=f'{self.root}:{os.environ["PATH"]}')

        def attempt(start, stop, delay, code=1, signal=0):
            (service / 'uptime').write_text(f'{start} 0.00\n')
            self.assertEqual(subprocess.run(['./run'], cwd=service, env=env).returncode, 1)
            (service / 'uptime').write_text(f'{stop} 0.00\n')
            result = subprocess.run(['./finish', str(code), str(signal)], cwd=service, env=env,
                                    check=True, capture_output=True, text=True)
            self.assertEqual(result.stdout.strip(), delay, result.stderr)

        attempt('1.00', '2.00', '1', -1, 9)
        attempt('3.50', '33.49', '5')
        attempt('38.50', '39.00', '5', -1, 9)
        attempt('44.00', '74.00', '1')
        attempt('75.00', '76.00', '', 0)
        attempt('77.00', '78.00', '1')

    def test_invalid_options(self):
        self.meson('setup', 'build', '-Dpam_service=pollen-unlock-face', error='separate PAM service')
        self.meson('setup', 'build', '-Dpam_service=pollen-login-face', error='separate PAM service')
        for option, message in [('user=root', 'unprivileged'), ('group=root', 'unprivileged'),
                                ('user=bad;name', 'simple account'), ('pam_service=../login', 'simple account'),
                                ('user_pam_service=other', 'dedicated lowercase'),
                                ('user_pam_service=pollen-unlock-face', 'dedicated lowercase'),
                                ('user_pam_service=pollen-login-face', 'dedicated lowercase'),
                                ('pam_service=pollen-login-face', 'dedicated lowercase'),
                                ('user_pam_service=pollen-login-greeter', 'separate PAM'),
                                ('umbriel=relative', 'absolute'), ('dependencies=bad;service', 'dependency')]:
            with self.subTest(option=option):
                self.meson('setup', 'build', '-Dgreeter_init=systemd', '-Dgreeter_service_dir=/lib/systemd/system',
                           '-Dgreeter_state_dir=/var/lib/pollen', '-Dgreeter_' + option, error=message)


if __name__ == '__main__':
    unittest.main()
