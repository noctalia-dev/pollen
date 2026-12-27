"""Stage the login service for each init system without touching the host."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import tomllib
import unittest
import xml.etree.ElementTree as ET


class GreeterService(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.stage = self.root / 'stage'
        self.config = self.stage / 'etc/greetd/pollen-greeter.toml'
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

    def test_opt_in_and_preservation(self):
        self.meson('setup', 'build', '--prefix=/usr')
        self.install()
        self.assertFalse(self.config.exists())
        self.meson('setup', 'build', '--reconfigure', '-Dgreeter_init=custom',
                   f'-Dgreeter_umbriel={self.root}/umbriel')
        self.install('pollen-session')
        self.assertFalse(self.config.exists())
        stock = self.config.with_name('config.toml')
        stock.parent.mkdir(parents=True, exist_ok=True)
        stock.write_text('other greeter')
        self.install()
        session = tomllib.loads(self.config.read_text())['default_session']
        self.assertEqual(session['user'], 'greeter')
        # greetd prefixes the shell command with exec. A bare guard would exit before starting Umbriel.
        probe = self.root / 'umbriel'
        probe.write_text('#!/bin/sh\ntest "$UMBRIEL_GREETER_OUTPUTS" = /var/lib/pollen-login-appearance/outputs.toml || exit 1\necho "$@"\n')
        probe.chmod(0o755)
        identity = self.root / 'id'
        identity.write_text('#!/bin/sh\necho "$TEST_UID"\n')
        identity.chmod(0o755)
        for uid in ('0', '999'):
            result = subprocess.run(['/bin/sh', '-c', 'exec ' + session['command']],
                                    env=dict(PATH=str(self.root), TEST_UID=uid), capture_output=True, text=True)
            self.assertEqual(result.returncode == 0, uid != '0', result.stderr)
            self.assertEqual(result.stdout.strip(), '--greeter /usr/bin/pollen-greeter' if uid != '0' else '')
        self.assertEqual(stock.read_text(), 'other greeter')
        self.config.write_text('local settings')
        self.install()
        self.assertEqual(self.config.read_text(), 'local settings')
        self.config.unlink()
        self.config.symlink_to('declarative-config')
        self.install()
        self.assertTrue(self.config.is_symlink())
        self.assertFalse(self.config.exists())

    def test_systemd(self):
        self.meson('setup', 'build', '--prefix=/opt/pollen', '-Dgreeter_init=systemd',
                   '-Dgreeter_service_dir=/lib/systemd/system', '-Dgreeter_dependencies=dbus.service',
                   '-Dgreeter_user=_greetd', '-Dgreeter_group=display', '-Dgreeter_vt=7',
                   '-Dgreeter_state_dir=/var/lib/pollen-login', '-Dgreeter_tmpfiles_dir=/lib/tmpfiles.d',
                   '-Dgreeter_config=/etc/seat/pollen.toml', '-Dgreeter_greetd=/sbin/greetd',
                   '-Dgreeter_umbriel=/usr/bin/umbriel', '-Dgreeter_pam_service=screen',
                   '-Dgreeter_user_pam_service=login')
        self.install()
        config = tomllib.loads((self.stage / 'etc/seat/pollen.toml').read_text())
        self.assertEqual(config['terminal']['vt'], 7)
        self.assertEqual(config['general']['service'], 'login')
        session = config['default_session']
        self.assertEqual(session['service'], 'screen')
        self.assertEqual(session['user'], '_greetd')
        self.assertIn('/usr/bin/umbriel --greeter /opt/pollen/bin/pollen-greeter', session['command'])
        unit = (self.stage / 'lib/systemd/system/pollen-greeter.service').read_text()
        self.assertIn('Conflicts=getty@tty7.service kmsconvt@tty7.service greetd.service', unit)
        self.assertIn('Requires=dbus.service\nAfter=dbus.service', unit)
        self.assertIn('ExecStart=/sbin/greetd --config /etc/seat/pollen.toml', unit)
        rule = self.stage / 'lib/tmpfiles.d/pollen-greeter.conf'
        self.assertEqual(rule.read_text().strip(), 'd /var/lib/pollen-login :0700 :_greetd :display - -')
        self.assertFalse((self.stage / 'var/lib/pollen-login').exists())

    def test_other_services(self):
        stub = self.root / 'greetd'
        stub.write_text('#!/bin/sh\necho "$@"\n')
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
                           f'-Dgreeter_greetd={stub}', f'-Dgreeter_runit_sv={checker}',
                           '-Dgreeter_openrc_run=/usr/sbin/openrc-run')
                self.install()
                service = self.stage / directory[1:] / 'pollen-greeter'
                if init == 'runit':
                    for script in ['run', 'finish', 'log/run']:
                        self.assertTrue(os.access(service / script, os.X_OK))
                        subprocess.run(['sh', '-n', service / script], check=True)
                    self.assertIn('exec /bin/logger', (service / 'log/run').read_text())
                    service = service / 'run'
                    for status in (0, 1):
                        result = subprocess.run([service], env=dict(CHECK_STATUS=str(status)), text=True,
                                                capture_output=True)
                        self.assertEqual(result.returncode, status)
                        self.assertIn('-w 30 check /run/service/dbus', result.stdout)
                        self.assertEqual('--config' in result.stdout, status == 0)
                elif init == 'openrc':
                    self.assertTrue(os.access(service, os.X_OK))
                    subprocess.run(['sh', '-n', service], check=True)
                    self.assertTrue(service.read_text().startswith('#!/usr/sbin/openrc-run\n'))
                    script = '''need() { echo "$1"; }
provide() { echo "$1"; }
. "$1"
depend
"$command" $command_args
'''
                    output = subprocess.check_output(['sh', '-c', script, 'test', service], text=True)
                    self.assertEqual(output.splitlines(), ['localmount', 'dbus', 'display-manager',
                                                           '--config /etc/greetd/pollen-greeter.toml'])
                else:
                    self.assertIn('depends-on: login.target', service.read_text())
                self.assertIn('--config /etc/greetd/pollen-greeter.toml', service.read_text())

    def test_invalid_options(self):
        for option, message in [('user=root', 'unprivileged'), ('group=root', 'unprivileged'),
                                ('user=bad;name', 'simple account'), ('config=/etc/greetd/config.toml', 'stock'),
                                ('greetd=relative', 'absolute'), ('dependencies=bad;service', 'dependency')]:
            with self.subTest(option=option):
                self.meson('setup', 'build', '-Dgreeter_init=systemd', '-Dgreeter_service_dir=/lib/systemd/system',
                           '-Dgreeter_state_dir=/var/lib/pollen', '-Dgreeter_' + option, error=message)


if __name__ == '__main__':
    unittest.main()
