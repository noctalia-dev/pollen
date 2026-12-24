"""Exercise the built-in color templates without accessing session preferences."""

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
                subprocess.run([binary, '--builtin', 'Pollen', *args], env=env, check=True,
                               stdout=subprocess.DEVNULL, timeout=10)

            for version in ('4', '3'):
                template = 'gtk' + version
                folder = root / 'CONFIG_HOME' / ('gtk-' + version + '.0')
                folder.mkdir()
                css = folder / 'gtk.css'
                original = '/* user overrides */\nbutton { padding: 3px; }\n'
                css.write_text(original)
                generated = folder / 'pollen-theme.css'
                for mode in ('light', 'dark'):
                    render('--apply-templates', '--builtin-id', template, '--default-mode', mode)
                    self.assertEqual(css.read_text().count('@import url("pollen-theme.css");'), 1)
                    self.assertTrue(css.read_text().startswith(original))
                    self.assertIn('@define-color accent_bg_color', generated.read_text())
                    self.assertTrue((folder / 'pollen-extensions.css').exists())
                    if mode == 'light':
                        light = generated.read_text()
                    else:
                        self.assertNotEqual(light, generated.read_text())
                render('--undo-builtin', template)
                self.assertEqual(css.read_text(), original)
                self.assertFalse(generated.exists())
                self.assertFalse((root / 'writes').exists())


if __name__ == '__main__':
    binary = sys.argv.pop(1)
    unittest.main()
