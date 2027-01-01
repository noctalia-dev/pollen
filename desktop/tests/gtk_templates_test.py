"""Exercise the built-in color templates without accessing session preferences."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


class GtkTemplates(unittest.TestCase):
    def test_apply_and_undo(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            env = dict(os.environ, HOME=tmp, PATH=tmp + os.pathsep + os.environ['PATH'],
                       GSETTINGS_BACKEND='memory', DBUS_SESSION_BUS_ADDRESS='unix:path=' + tmp + '/no-bus')
            for name in ('CONFIG_HOME', 'DATA_HOME', 'CACHE_HOME', 'STATE_HOME', 'RUNTIME_DIR', 'DATA_DIRS'):
                directory = root / name
                directory.mkdir(mode=0o700)
                env['XDG_' + name] = str(directory)
            for name in ('adw-gtk3', 'adw-gtk3-dark'):
                theme = root / 'DATA_HOME/themes' / name / 'gtk-3.0'
                theme.mkdir(parents=True)
                (theme / 'gtk.css').touch()
            for name in ('gsettings', 'dconf'):
                tool = root / name
                tool.write_text('#!/bin/sh\necho "$@" >> "$HOME/writes"\n')
                tool.chmod(0o700)

            def render(*args):
                return subprocess.run([binary, *args], env=env, check=True, stdout=subprocess.PIPE, timeout=10).stdout

            # One catalog entry covers both toolkits and lists every file it touches.
            catalog = {entry['id']: entry['outputs'] for entry in json.loads(render('--list-templates'))}
            self.assertCountEqual(catalog['gtk'], [
                f'$XDG_CONFIG_HOME/gtk-{version}.0/{name}'
                for version in (3, 4) for name in ('pollen-theme.css', 'gtk.css')])
            self.assertFalse({'gtk3', 'gtk4'} & catalog.keys())

            folders = [root / 'CONFIG_HOME' / name for name in ('gtk-3.0', 'gtk-4.0')]
            original = '/* user overrides */\nbutton { padding: 3px; }\n'
            for folder in folders:
                folder.mkdir()
                (folder / 'gtk.css').write_text(original)
            light = {}
            for mode in ('light', 'dark'):
                render('--builtin', 'Pollen', '--apply-templates', '--builtin-id', 'gtk', '--default-mode', mode)
                for folder in folders:
                    css = (folder / 'gtk.css').read_text()
                    generated = (folder / 'pollen-theme.css').read_text()
                    self.assertEqual(css.count('@import url("pollen-theme.css");'), 1)
                    self.assertTrue(css.startswith(original))
                    self.assertIn('@define-color accent_bg_color', generated)
                    self.assertTrue((folder / 'pollen-extensions.css').exists())
                    self.assertNotEqual(light.get(folder), generated)
                    if mode == 'light':
                        light[folder] = generated
            self.assertFalse((root / 'DATA_HOME/color-schemes').exists())
            render('--builtin', 'Pollen', '--undo-builtin', 'gtk')
            for folder in folders:
                self.assertEqual((folder / 'gtk.css').read_text(), original)
                self.assertFalse((folder / 'pollen-theme.css').exists())
            self.assertFalse((root / 'writes').exists())


if __name__ == '__main__':
    binary = sys.argv.pop(1)
    unittest.main()
