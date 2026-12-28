import configparser
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import tomllib
import unittest


class DesktopConfig(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.env = {k: v for k, v in os.environ.items() if not k.startswith(
            ('POLLEN_DESKTOP_', 'WAYLAND_', 'DBUS_', 'DISPLAY'))}
        self.env['HOME'] = str(self.root)
        self.env.pop('QT_PLUGIN_PATH', None)
        for name in ('RUNTIME_DIR', 'CONFIG_HOME', 'CACHE_HOME', 'DATA_HOME', 'STATE_HOME', 'DATA_DIRS', 'CONFIG_DIRS'):
            directory = self.root / name
            directory.mkdir(mode=0o700)
            self.env['XDG_' + name] = str(directory)
        self.user = self.root / 'CONFIG_HOME/pollen'
        self.overrides = self.root / 'STATE_HOME/pollen/pollen.toml'

    def cli(self, *args, status=0, stdout=subprocess.PIPE):
        result = subprocess.run([binary, *args], env=self.env, stdout=stdout, stderr=subprocess.PIPE,
                                text=True, timeout=5)
        self.assertEqual(result.returncode, status, result.stderr)
        return result

    def test_session_autostart(self):
        user = self.root / 'CONFIG_HOME/autostart'
        system = self.root / 'CONFIG_DIRS/autostart'
        vendor = self.root / 'vendor/autostart'
        for folder in (user, system, vendor):
            folder.mkdir(parents=True)
        self.env.update(XDG_CURRENT_DESKTOP='pollen:umbriel',
                        XDG_CONFIG_DIRS=f'{system.parent}:{vendor.parent}:{system.parent}',
                        PATH=str(self.root))
        probe = self.root / 'probe'
        probe.write_text('#!/bin/sh\nprintf "%s\\n" "$*"\n')
        probe.chmod(0o700)

        def entry(folder, name, flags='', command='probe %c'):
            (folder / f'{name}.desktop').write_text(
                f'[Desktop Entry]\nType=Application\nName={folder.parent.name} {name}\nExec={command}\n{flags}\n')

        for name in ('override', 'hidden', 'unavailable', 'other', 'system'):
            entry(system, name)
        entry(vendor, 'system')
        entry(vendor, 'vendor')
        entry(user, 'override', 'OnlyShowIn=KDE;pollen;')
        (user / 'hidden.desktop').write_text('[Desktop Entry]\nHidden=true\n')
        entry(user, 'unavailable', 'TryExec=missing')
        entry(user, 'other', 'OnlyShowIn=KDE;')
        entry(user, 'excluded', 'NotShowIn=umbriel;')
        entry(user, 'disabled', 'Hidden=true')
        entry(user, 'background', 'NoDisplay=true\nOnlyShowIn=umbriel;\nTryExec=probe')
        entry(user, 'quoted', command='probe "literal $HOME" %%')

        result = self.cli('--session-autostart')
        self.assertCountEqual(result.stdout.splitlines(), ['CONFIG_HOME override', 'CONFIG_HOME background',
                                                           'CONFIG_DIRS system', 'vendor vendor', 'literal $HOME %'])

    def test_session_welcome(self):
        self.env['GSETTINGS_BACKEND'] = 'memory'
        state = self.overrides.with_name('state.toml')
        system = self.root / 'CONFIG_DIRS/pollen'
        system.mkdir()
        (system / 'config.toml').write_text('[shell]\noffline_mode = true\n')

        def sign_in():
            self.cli('--session-appearance')
            data = tomllib.loads(state.read_text()) if state.exists() else {}
            return data.get('welcome', {}).get('status')

        # Distribution defaults are not evidence of an existing user profile.
        self.assertEqual(sign_in(), 'ready')
        self.assertFalse(self.overrides.exists())
        state.write_text('[welcome]\nstatus = "later"\n')
        self.assertEqual(sign_in(), 'ready')

        # Dismissal clears only the welcome section. Older profiles and user
        # configuration without any saved state must also skip setup.
        state.write_text('[other]\ncount = 4\n')
        self.assertIsNone(sign_in())
        self.assertEqual(tomllib.loads(state.read_text())['other']['count'], 4)
        state.unlink()
        self.overrides.write_text('[shell]\noffline_mode = true\n')
        self.assertIsNone(sign_in())
        self.overrides.unlink()
        self.user.mkdir(exist_ok=True)
        (self.user / 'config.toml').write_text('[shell]\noffline_mode = true\n')
        self.assertIsNone(sign_in())

    def test_session_appearance(self):
        for key in ('QT_STYLE_OVERRIDE', 'QT_QPA_PLATFORMTHEME', 'KDE_SESSION_VERSION'):
            self.env.pop(key, None)
        self.env['GSETTINGS_BACKEND'] = 'memory'
        self.assertEqual(self.cli('--session-appearance').stdout, '')
        schemes = self.root / 'DATA_HOME/color-schemes'
        schemes.mkdir()
        (schemes / 'Sky.colors').write_text('[General]\nName=Sky\n[Colors:View]\nBackgroundNormal=12,23,34\n')
        self.overrides.write_text('[theme]\nqt_widget_style = "fusion"\nqt_color_scheme = "Sky"\n')
        defaults = self.cli('--session-appearance').stdout.splitlines()
        self.assertCountEqual(defaults, ['QT_STYLE_OVERRIDE=Fusion', 'QT_QPA_PLATFORMTHEME=kde', 'KDE_SESSION_VERSION=6'])
        self.env.update(QT_STYLE_OVERRIDE='', QT_QPA_PLATFORMTHEME='', KDE_SESSION_VERSION='')
        self.assertCountEqual(self.cli('--session-appearance').stdout.splitlines(), defaults)
        self.env.update(QT_QPA_PLATFORMTHEME='kde', KDE_SESSION_VERSION='5')
        self.assertEqual(self.cli('--session-appearance').stdout.splitlines(), ['QT_STYLE_OVERRIDE=Fusion'])
        del self.env['KDE_SESSION_VERSION']
        colors = self.root / 'CONFIG_HOME/kdeglobals'
        self.assertIn('BackgroundNormal=12,23,34', colors.read_text())
        self.env.update(QT_STYLE_OVERRIDE='Custom', QT_QPA_PLATFORMTHEME='gtk3')
        self.assertEqual(self.cli('--session-appearance').stdout, '')
        del self.env['QT_QPA_PLATFORMTHEME']
        colors.write_text(colors.read_text().replace('12,23,34', '1,2,3'))
        self.assertCountEqual(self.cli('--session-appearance').stdout.splitlines(),
                              ['QT_QPA_PLATFORMTHEME=kde', 'KDE_SESSION_VERSION=6'])
        self.assertIn('BackgroundNormal=1,2,3', colors.read_text())
        self.overrides.unlink()
        self.assertEqual(self.cli('--session-appearance').stdout, '')
        self.assertIn('BackgroundNormal=1,2,3', colors.read_text())

    def test_session_qt_isolation(self):
        self.env.update(GSETTINGS_BACKEND='memory', QT_QPA_PLATFORMTHEME='', KDE_SESSION_VERSION='',
                        QT_STYLE_OVERRIDE='', XDG_CONFIG_DIRS='/custom path:/etc/xdg')
        plugins = self.root / 'plugins'
        (plugins / 'platformthemes').mkdir(parents=True)
        (plugins / 'platformthemes/KDEPlasmaPlatformTheme6.so').touch()
        self.env['QT_PLUGIN_PATH'] = str(plugins)
        account = self.root / 'CONFIG_HOME/kdeglobals'
        account.write_text('[General]\nColorScheme=BreezeLight\n[Icons]\nTheme=Original\n')
        scoped = self.root / 'RUNTIME_DIR/pollen-qt/kdeglobals'
        self.overrides.parent.mkdir()
        self.overrides.write_text('[theme]\nqt_widget_style="Fusion"\nqt_color_scheme="pollen-theme"\n'
                                  '[theme.templates]\nbuiltin_ids=["qt"]\n')
        defaults = ['QT_STYLE_OVERRIDE=Fusion', 'QT_QPA_PLATFORMTHEME=kde', 'KDE_SESSION_VERSION=6']
        path = f'XDG_CONFIG_DIRS={scoped.parent}:'
        self.assertCountEqual(self.cli('--session-appearance').stdout.splitlines(),
                              defaults + [path + '/custom path:/etc/xdg'])
        self.assertIn('ColorScheme[$i]=pollen-theme', scoped.read_text())
        self.assertIn('BackgroundNormal[$i]=', scoped.read_text())
        self.assertNotIn('[UiSettings]', scoped.read_text())
        self.assertEqual(account.read_text(), '[General]\nColorScheme=BreezeLight\n[Icons]\nTheme=Original\n')

        # A later Plasma login must not pause or replace Pollen's colors.
        other = '[General]\nColorScheme=BreezeDark\n[Colors:View]\nBackgroundNormal=1,2,3\n'
        account.write_text(other)
        account.chmod(0o400)
        del self.env['XDG_CONFIG_DIRS']
        self.assertCountEqual(self.cli('--session-appearance').stdout.splitlines(), defaults + [path + '/etc/xdg'])
        self.env.update(QT_QPA_PLATFORMTHEME='qt6ct', QT_STYLE_OVERRIDE='Darkly')
        self.assertEqual(self.cli('--session-appearance').stdout, '')
        self.overrides.unlink()
        self.assertEqual(self.cli('--session-appearance').stdout, '')
        self.assertFalse(scoped.exists())
        self.assertEqual(account.read_text(), other)

    def test_session_qt_icons(self):
        self.env.update(GSETTINGS_BACKEND='memory', QT_QPA_PLATFORMTHEME='', KDE_SESSION_VERSION='',
                        QT_STYLE_OVERRIDE='')
        account = self.root / 'CONFIG_HOME/kdeglobals'
        original = '[Icons]\nTheme=Original\nSize=32\n'
        account.write_text(original)
        scoped = self.root / 'RUNTIME_DIR/pollen-qt/kdeglobals'
        icons = self.root / 'DATA_HOME/icons/Test Icons'
        icons.mkdir(parents=True)
        (icons / 'index.theme').write_text('[Icon Theme]\nName=Test\n')
        self.overrides.parent.mkdir()
        self.overrides.write_text('[shell]\nicon_theme="Test Icons"\n')
        self.assertEqual(self.cli('--session-appearance').stdout, '')
        self.assertEqual(account.read_text(), original)
        self.assertFalse(scoped.exists())

        # An existing KDE platform theme can use icons independently of colors.
        self.env['QT_QPA_PLATFORMTHEME'] = 'kde'
        self.assertEqual(self.cli('--session-appearance').stdout, 'KDE_SESSION_VERSION=6\n')
        self.env['KDE_SESSION_VERSION'] = '6'
        self.assertEqual(self.cli('--session-appearance').stdout, '')
        self.assertEqual(account.read_text(), original.replace('Original', 'Test Icons'))
        plugins = self.root / 'plugins'
        (plugins / 'platformthemes').mkdir(parents=True)
        (plugins / 'platformthemes/KDEPlasmaPlatformTheme6.so').touch()
        self.env['QT_PLUGIN_PATH'] = str(plugins)
        self.assertIn(f'XDG_CONFIG_DIRS={scoped.parent}:', self.cli('--session-appearance').stdout)
        self.assertEqual(scoped.read_text(), '[Icons]\nTheme[$i]=Test Icons\n')
        self.assertEqual(account.read_text(), original)

        self.env['QT_QPA_PLATFORMTHEME'] = 'qt6ct'
        self.assertEqual(self.cli('--session-appearance').stdout, '')
        self.assertFalse(scoped.exists())
        self.assertEqual(account.read_text(), original)
        self.overrides.write_text('[shell]\nicon_theme="Test Icons"\n[theme]\nqt_color_scheme="pollen-theme"\n'
                                  '[theme.templates]\nbuiltin_ids=["qt"]\n')
        self.assertEqual(self.cli('--session-appearance').stdout, '')
        self.assertNotIn('[Icons]', scoped.read_text())
        self.assertEqual(account.read_text(), original)

    def test_session_qt_icon_ownership(self):
        self.env.update(GSETTINGS_BACKEND='memory', QT_QPA_PLATFORMTHEME='')
        account = self.root / 'CONFIG_HOME/kdeglobals'
        account.write_text('[Icons]\nTheme=Original\n')
        icons = self.root / 'DATA_HOME/icons/First'
        icons.mkdir(parents=True)
        (icons / 'index.theme').write_text('[Icon Theme]\nName=First\n')
        schemes = self.root / 'DATA_HOME/color-schemes'
        schemes.mkdir()
        scheme = schemes / 'Sky.colors'
        scheme.write_text('[Colors:View]\nBackgroundNormal=12,23,34\n[Icons]\nTheme=Ignore\n')
        self.overrides.parent.mkdir()

        def select(name):
            self.overrides.write_text(f'[shell]\nicon_theme="{name}"\n[theme]\nqt_color_scheme="Sky"\n')
            self.cli('--session-appearance')
            return account.read_text()

        self.assertIn('Theme=Original', select('Missing'))
        self.assertIn('Theme=First', select('First'))
        account.write_text(account.read_text().replace('Theme=First', 'Theme=External'))
        scheme.write_text('[Colors:View]\nBackgroundNormal=42,43,44\n')
        updated = select('First')
        self.assertIn('Theme=External', updated)
        self.assertIn('BackgroundNormal=42,43,44', updated)
        self.assertIn('Theme=External', select(''))
        self.assertIn('Theme=First', select('First'))
        account.write_text(account.read_text().replace('42,43,44', '9,8,7'))
        reset = select('')
        self.assertIn('Theme=External', reset)
        self.assertIn('BackgroundNormal=9,8,7', reset)
        self.overrides.unlink()
        self.cli('--session-appearance')
        self.assertIn('Theme=External', account.read_text())
        self.assertIn('BackgroundNormal=9,8,7', account.read_text())

    def test_session_qt_fonts(self):
        self.env.update(GSETTINGS_BACKEND='memory', QT_QPA_PLATFORMTHEME='')
        account = self.root / 'CONFIG_HOME/kdeglobals'
        original = '[General]\nfont=Original,10\nfixed=Original Mono,11\nmenuFont=Personal,12\n'
        account.write_text(original)
        scheme = self.root / 'DATA_HOME/color-schemes/Sky.colors'
        scheme.parent.mkdir()
        scheme.write_text('[General]\nfont=Injected,8\n[Colors:View]\nBackgroundNormal=12,23,34\n')
        self.overrides.parent.mkdir()

        def select(size):
            self.overrides.write_text('[theme]\nqt_color_scheme="Sky"\n[shell.font]\n'
                                      f'family="Test UI"\nmonospace="Test Mono"\nsize={size}\n')
            self.cli('--session-appearance')
            return account.read_text()

        colors = select(14)
        self.assertIn('font=Test UI,10.5,', colors)
        self.assertIn('fixed=Test Mono,10.5,', colors)
        self.assertIn('menuFont=Personal,12', colors)
        colors = select(16)
        self.assertIn('font=Test UI,12,', colors)
        self.assertIn('fixed=Test Mono,12,', colors)
        account.write_text(colors.replace('font=Test UI,12,', 'font=External,12,'))
        scheme.write_text('[Colors:View]\nBackgroundNormal=42,43,44\n')
        updated = select(16)
        self.assertIn('font=External,12,', updated)
        self.assertIn('BackgroundNormal=42,43,44', updated)
        self.overrides.unlink()
        self.cli('--session-appearance')
        restored = account.read_text()
        self.assertIn('font=External,12,', restored)
        self.assertIn('fixed=Original Mono,11', restored)
        self.assertNotIn('ColorScheme=', restored)

        plugins = self.root / 'plugins'
        (plugins / 'platformthemes').mkdir(parents=True)
        (plugins / 'platformthemes/KDEPlasmaPlatformTheme6.so').touch()
        self.env['QT_PLUGIN_PATH'] = str(plugins)
        self.assertEqual(select(15), restored)
        scoped = self.root / 'RUNTIME_DIR/pollen-qt/kdeglobals'
        self.assertIn('font[$i]=Test UI,11.25,', scoped.read_text())
        self.assertIn('fixed[$i]=Test Mono,11.25,', scoped.read_text())
        self.env['QT_QPA_PLATFORMTHEME'] = 'gtk3'
        self.cli('--session-appearance')
        self.assertNotIn('font[$i]', scoped.read_text())
        self.assertNotIn('fixed[$i]', scoped.read_text())

    def test_session_qt_upgrade(self):
        self.env.update(GSETTINGS_BACKEND='memory', QT_QPA_PLATFORMTHEME='', KDE_SESSION_VERSION='',
                        QT_STYLE_OVERRIDE='')
        account = self.root / 'CONFIG_HOME/kdeglobals'
        account.write_text('[General]\nColorScheme=BreezeDark\n[Colors:View]\nBackgroundNormal=12,23,34\n')
        self.overrides.parent.mkdir()
        self.overrides.write_text('[theme]\nqt_color_scheme="pollen-theme"\n[theme.templates]\nbuiltin_ids=["qt"]\n')
        self.cli('--session-appearance')
        self.assertIn('[UiSettings]', account.read_text())
        account.write_text(account.read_text().replace('ColorScheme=pollen-theme', 'ColorScheme=Other', 1))

        plugins = self.root / 'plugins'
        (plugins / 'platformthemes').mkdir(parents=True)
        (plugins / 'platformthemes/KDEPlasmaPlatformTheme6.so').touch()
        self.env['QT_PLUGIN_PATH'] = str(plugins)
        scoped = self.root / 'RUNTIME_DIR/pollen-qt'
        self.assertIn(f'XDG_CONFIG_DIRS={scoped}:', self.cli('--session-appearance').stdout)
        self.assertEqual(account.read_text(), '[General]\nColorScheme=Other\n[Colors:View]\nBackgroundNormal=12,23,34\n')
        # A failed private write must never redirect Pollen to the shared file.
        scoped.rename(scoped.with_name('saved'))
        scoped.symlink_to(account.parent)
        self.assertNotIn('XDG_CONFIG_DIRS=', self.cli('--session-appearance').stdout)
        self.overrides.unlink()
        self.assertEqual(self.cli('--session-appearance').stdout, '')
        self.assertIn('ColorScheme=Other', account.read_text())

    def test_session_qt_template(self):
        self.env.update(GSETTINGS_BACKEND='memory', QT_STYLE_OVERRIDE='')
        for key in ('QT_QPA_PLATFORMTHEME', 'KDE_SESSION_VERSION'):
            self.env.pop(key, None)
        style = self.root / 'DATA_DIRS/kstyle/themes/darkly.themerc'
        style.parent.mkdir(parents=True)
        style.write_text('[KDE]\nWidgetStyle=Darkly\n')
        scheme = self.root / 'DATA_HOME/color-schemes/pollen-theme.colors'
        colors = self.root / 'CONFIG_HOME/kdeglobals'
        colors.write_text('[General]\nColorScheme=BreezeDark\n[Icons]\nTheme=Original\n')
        self.overrides.parent.mkdir()
        self.overrides.write_text(
            '[theme]\nqt_widget_style = "Darkly"\nqt_color_scheme = "pollen-theme"\n'
            'mode = "light"\nshell_mode = "dark"\n[theme.templates]\nbuiltin_ids = ["qt", "gtk3"]\n')
        defaults = ['QT_STYLE_OVERRIDE=Darkly', 'QT_QPA_PLATFORMTHEME=kde', 'KDE_SESSION_VERSION=6']
        self.assertCountEqual(self.cli('--session-appearance').stdout.splitlines(), defaults)
        self.assertIn('ColorScheme=pollen-theme', colors.read_text())
        self.assertIn('Theme=Original', colors.read_text())
        self.assertFalse((self.root / 'CONFIG_HOME/gtk-3.0/pollen-theme.css').exists())
        # Startup apps need the light app palette even when the shell stays dark.
        palette = configparser.ConfigParser()
        palette.read(scheme)
        view = palette['Colors:View']
        self.assertGreater(sum(map(int, view['BackgroundNormal'].split(','))),
                           sum(map(int, view['ForegroundNormal'].split(','))))
        self.assertIn(f"BackgroundNormal={view['BackgroundNormal']}", colors.read_text())

        # An existing output belongs to the normal desktop template pass.
        existing = scheme.read_text() + '# already rendered\n'
        scheme.write_text(existing)
        self.assertCountEqual(self.cli('--session-appearance').stdout.splitlines(), defaults)
        self.assertEqual(scheme.read_text(), existing)

    def test_session_qt_template_opt_in(self):
        self.env['GSETTINGS_BACKEND'] = 'memory'
        for key in ('QT_STYLE_OVERRIDE', 'QT_QPA_PLATFORMTHEME', 'KDE_SESSION_VERSION'):
            self.env.pop(key, None)
        self.overrides.parent.mkdir()
        for selection, templates in (
                ('', 'builtin_ids = ["qt"]'),
                ('missing', 'builtin_ids = ["qt"]'),
                ('pollen-theme', 'builtin_ids = ["gtk3"]'),
                ('pollen-theme', 'builtin_ids = ["qt"]\nenable_builtin_templates = false')):
            with self.subTest(selection=selection, templates=templates):
                self.overrides.write_text(
                    f'[theme]\nqt_color_scheme = "{selection}"\n[theme.templates]\n{templates}\n')
                self.assertEqual(self.cli('--session-appearance').stdout, '')
                self.assertFalse((self.root / 'DATA_HOME/color-schemes/pollen-theme.colors').exists())
                self.assertFalse((self.root / 'CONFIG_HOME/kdeglobals').exists())

    @unittest.skipUnless(shutil.which('glib-compile-schemas'), 'requires the GLib schema compiler')
    def test_session_color_scheme(self):
        schemas = self.root / 'schemas'
        schemas.mkdir()
        (schemas / 'interface.gschema.xml').write_text("""
<schemalist>
  <schema id="org.gnome.desktop.interface" path="/org/gnome/desktop/interface/">
    <key name="color-scheme" type="s"><default>'default'</default></key>
  </schema>
</schemalist>
""")
        subprocess.run(['glib-compile-schemas', '--strict', schemas], check=True)
        self.env.update(GSETTINGS_SCHEMA_DIR=str(schemas), GSETTINGS_BACKEND='keyfile', PATH=str(self.root))
        prefs = self.root / 'CONFIG_HOME/glib-2.0/settings/keyfile'
        self.user.mkdir()

        def login(mode, sync=True):
            (self.user / 'config.toml').write_text(
                f'[theme]\nmode = "{mode}"\nshell_mode = "dark"\nsync_color_scheme = {str(sync).lower()}\n')
            self.cli('--session-appearance')
            return prefs.read_text() if prefs.exists() else ''

        self.assertIn("color-scheme='prefer-light'", login('light'))
        self.assertIn("color-scheme='prefer-light'", login('dark', False))
        self.assertIn("color-scheme='prefer-light'", login('auto'))
        self.assertIn("color-scheme='prefer-dark'", login('dark'))

    def test_layers(self):
        self.assertIn('valid', self.cli('config', 'validate').stdout)
        defaults = tomllib.loads(self.cli('config', 'export').stdout)
        self.assertEqual(defaults['bar']['order'], ['default', 'bottom'])
        self.assertEqual(defaults['desktop_icons'],
                         {'enabled': False, 'output': '', 'size': 'medium', 'insert_hint': False, 'locked': False})
        self.assertEqual(defaults['desktop_widgets']['active_profile'], 'default')
        self.assertEqual(defaults['desktop_widgets']['profile'], {'default': {'widget_order': []}})
        self.assertFalse(self.user.exists())
        self.assertFalse(self.overrides.parent.exists())

        for path, mode in [(self.root / 'CONFIG_DIRS/pollen/config.toml', 'off'),
                           (self.user / 'parts/input.toml', 'ctrl_v'),
                           (self.user / 'zz.toml', 'ctrl_shift_v'), (self.overrides, 'shift_insert')]:
            path.parent.mkdir(parents=True, exist_ok=True)
            if mode == 'ctrl_v':
                (self.user / 'config.toml').write_text('[include]\nfiles = ["parts/input.toml"]\n')
            source = f'[shell]\nclipboard_auto_paste = "{mode}"\n'
            path.write_text(source)
            snapshot = tomllib.loads(self.cli('config', 'export').stdout)
            self.assertEqual(snapshot['shell']['clipboard_auto_paste'], mode)
            self.assertNotIn('include', snapshot)
            self.assertEqual(path.read_text(), source)

    def test_keybind_layers(self):
        def bindings():
            return tomllib.loads(self.cli('config', 'export').stdout)['keybinds']

        defaults = bindings()
        self.assertEqual(defaults['parent_folder'], ['Alt+Up'])
        self.assertEqual(defaults['rename'], ['F2'])
        self.assertEqual(defaults['cut'], ['Ctrl+x'])
        self.assertEqual(defaults['paste'], ['Ctrl+v'])
        self.assertEqual(defaults['context_menu'], ['Menu', 'Shift+F10'])
        self.user.mkdir()
        (self.user / 'config.toml').write_text('[keybinds]\nparent_folder = "F8"\n')
        self.overrides.parent.mkdir()
        self.overrides.write_text('[keybinds]\nparent_folder = ["Ctrl+Up", "F9"]\ncontext_menu = ["F8"]\n')
        overridden = bindings()
        self.assertEqual(overridden['parent_folder'], ['Ctrl+Up', 'F9'])
        self.assertEqual(overridden['context_menu'], ['F8'])
        self.overrides.unlink()
        restored = bindings()
        self.assertEqual(restored['parent_folder'], ['F8'])
        self.assertEqual(restored['context_menu'], defaults['context_menu'])

    def test_monitor_widget_layers(self):
        self.user.mkdir()
        (self.user / 'config.toml').write_text('''
[widget.desk_clock]
type = "clock"
font.weight = 600
[bar.default.monitor.external]
match = "HDMI-A-1"
[bar.default.monitor.external.widget.desk_clock]
background = true
font.italic = false
''')
        self.overrides.parent.mkdir()
        section = 'bar.default.monitor.external.widget.desk_clock'
        self.overrides.write_text(f'[{section}]\nbackground = false\n')
        result = self.cli('config', 'export')
        self.assertNotIn('unknown setting', result.stderr)
        snapshot = tomllib.loads(result.stdout)
        monitor = snapshot['bar']['default']['monitor']['HDMI-A-1']
        self.assertEqual(monitor['widget']['desk_clock'],
                         {'background': False, 'font': {'italic': False}})
        self.assertEqual(snapshot['widget']['desk_clock']['font'], {'weight': 600})
        self.overrides.write_text(f'[{section}]\ntype = "volume"\n')
        self.assertIn(section + '.type', self.cli('config', 'validate', status=1).stderr)

    def test_widget_background_requires_boolean(self):
        self.user.mkdir()
        for section in ('widget.clock', 'bar.default.monitor.DP-1.widget.clock'):
            for value in ('{ enabled = true }', '"false"'):
                (self.user / 'config.toml').write_text(f'[{section}]\nbackground = {value}\n')
                issues = self.cli('config', 'validate', status=1).stderr
                self.assertIn(section + '.background', issues)
                self.assertIn('expected a boolean', issues)

    def test_home_layout(self):
        self.user.mkdir()
        base = self.user / 'config.toml'

        def home():
            return tomllib.loads(self.cli('config', 'export').stdout)['control_center']

        defaults = home()
        self.assertEqual(defaults['home_left'], ['clock', 'battery', 'weather', 'calendar', 'media'])
        self.assertEqual(defaults['home_right'], [
            'profile', 'spacer', 'tile:wifi', 'tile:bluetooth', 'tile:notification', 'tile:nightlight',
            'tile:recorder', 'tile:power_profile', 'spacer', 'volume', 'microphone', 'brightness', 'spacer', 'system'])
        self.assertTrue(defaults['show_tile_labels'])
        self.assertNotIn('shortcuts', defaults)
        self.assertNotIn('show_shortcut_labels', defaults)

        base.write_text('[control_center]\nhome_left = []\n')
        self.assertEqual(home(), dict(defaults, home_left=[]))
        base.write_text('[control_center]\nhome_left = []\nhome_right = []\n')
        self.assertEqual(home(), dict(defaults, home_left=[], home_right=[]))
        base.write_text('''
[control_center]
home_left = ["volume", "test/missing:counter", "clock"]
home_right = ["tile:media", "media"]
show_tile_labels = false
''')
        self.assertEqual(home(), dict(defaults, home_left=['volume', 'test/missing:counter', 'clock'],
                                      home_right=['tile:media', 'media'], show_tile_labels=False))

        for source, path, message in [
            ('home_left = ["clock", "clock"]', 'home_left[1]', 'duplicate Home control: clock'),
            ('home_right = ["profile", "media"]', 'home_right[1]', 'duplicate Home control: media'),
            ('home_left = [""]', 'home_left[0]', 'empty Home control id'),
        ]:
            base.write_text('[control_center]\n' + source)
            issues = self.cli('config', 'validate', status=1).stderr
            self.assertIn('control_center.' + path, issues)
            self.assertIn(message, issues)

    def test_widget_override_warnings(self):
        self.overrides.parent.mkdir()
        self.overrides.write_text('[widget.tray]\ncapsule = true\n')
        for args in [(), (str(self.overrides),)]:
            result = self.cli('config', 'validate', *args)
            self.assertIn('1 warning.', result.stdout)
            self.assertIn(f'{self.overrides}:2:', result.stderr)
            self.assertIn('widget.tray.capsule: unknown setting', result.stderr)
        self.overrides.write_text('[widget.tray]\ncapsule = true\nunknown_key = false\n')
        self.assertIn('2 warnings.', self.cli('config', 'validate').stdout)

    def test_diagnostics(self):
        self.user.mkdir()
        base = self.user / 'config.toml'
        base.write_text('[unknown_section]\n')
        for command in ('validate', 'export'):
            result = self.cli('config', command)
            self.assertIn('warning:', result.stderr)
            if command == 'export':
                tomllib.loads(result.stdout)

        self.overrides.parent.mkdir()
        for path, source, issue in [
            (base, '[location]\ncustom_schedule = true\nsunset = "bad"\nsunrise = "06:00"', 'location.sunset'),
            (base, '[include]\nfiles = ["missing.toml"]', 'missing.toml'),
            (self.overrides, '[theme', 'syntax'),
        ]:
            path.write_text(source)
            for command in ('validate', 'export'):
                result = self.cli('config', command, status=1)
                self.assertEqual(result.stdout, '')
                self.assertIn(str(path), result.stderr)
                self.assertIn(issue, result.stderr)
            path.unlink()

    def test_bar_group_backgrounds(self):
        self.user.mkdir()
        (self.user / 'config.toml').write_text('''
[bar.default]
start = ["group:time"]
[bar.default.widget_background]
enabled = true
color = "#123456"
thickness = 0.75
border_width = 2
[[bar.default.group]]
id = "time"
members = ["clock", "date"]
accordion = true
[bar.default.group.background]
enabled = false
padding = 6
[widget.clock]
background = false
''')
        self.overrides.parent.mkdir(parents=True)
        self.overrides.write_text('''
[bar.default.monitor.DP-1.widget_background]
enabled = false
border_color = ""
[[bar.default.monitor.DP-1.group]]
id = "time"
members = ["date", "clock"]
[bar.default.monitor.DP-1.group.background]
opacity = 0.5
''')
        snapshot = tomllib.loads(self.cli('config', 'export').stdout)
        bar = snapshot['bar']['default']
        monitor = bar['monitor']['DP-1']
        self.assertTrue(bar['widget_background']['enabled'])
        self.assertEqual(monitor['widget_background'],
                         dict(bar['widget_background'], enabled=False, border_color=''))
        self.assertEqual(monitor['widget_background']['thickness'], 0.75)
        self.assertEqual(monitor['widget_background']['border_width'], 2)
        group = bar['group'][0]
        self.assertTrue(group['enabled'])
        self.assertTrue(group['accordion'])
        self.assertFalse(group['background']['enabled'])
        self.assertEqual(group['background']['padding'], 6)
        replacement = monitor['group'][0]
        self.assertEqual(replacement['members'], ['date', 'clock'])
        self.assertTrue(replacement['background']['enabled'])
        self.assertEqual(replacement['background']['opacity'], 0.5)
        self.assertIs(snapshot['widget']['clock']['background'], False)
        self.assertNotIn('warning:', self.cli('config', 'validate').stderr)

    def test_font_tables(self):
        self.user.mkdir()
        base = self.user / 'config.toml'
        base.write_text('''
[bar.default]
font = { family = " Inter ", weight = 2000, italic = true }
[bar.default.monitor.DP-1]
font = { italic = false }
[widget.clock]
font = { scale = 1.5, italic = false }
[desktop_widgets.profile.default.widget.a]
type = "clock"
output = "DP-1"
settings.font = { family = "Inter", italic = true }
''')
        snapshot = tomllib.loads(self.cli('config', 'export').stdout)
        bar = snapshot['bar']['default']
        self.assertEqual(bar['font'], {'family': 'Inter', 'scale': 1.0, 'weight': 1000, 'italic': True})
        self.assertEqual(bar['monitor']['DP-1']['font'],
                         {'family': 'Inter', 'scale': 1.0, 'weight': 1000, 'italic': False})
        self.assertEqual(snapshot['widget']['clock']['font'], {'scale': 1.5, 'italic': False})
        self.assertEqual(snapshot['desktop_widgets']['profile']['default']['widget']['a']['settings']['font'],
                         {'family': 'Inter', 'italic': True})
        self.assertNotIn('warning:', self.cli('config', 'validate').stderr)

        base.write_text('''
[bar.default]
font_family = "Inter"
font = { wieght = 700 }
[widget.clock]
font = { wieght = 700, weight = 1100 }
''')
        issues = self.cli('config', 'validate').stderr
        for path in ('bar.default.font_family', 'bar.default.font.wieght', 'widget.clock.font.wieght',
                     'widget.clock.font.weight'):
            self.assertIn(path, issues)

    def test_desktop_icons(self):
        self.user.mkdir()
        base = self.user / 'icons.toml'
        base.write_text('[desktop_icons]\nenabled = true\noutput = "DP-2"\nsize = "large"\ninsert_hint = true\nlocked = true\n')
        self.assertEqual(tomllib.loads(self.cli('config', 'export').stdout)['desktop_icons'],
                         {'enabled': True, 'output': 'DP-2', 'size': 'large', 'insert_hint': True, 'locked': True})
        base.write_text('[desktop_icons]\nsize = "huge"\n')
        self.assertIn('desktop_icons.size: unknown value', self.cli('config', 'validate').stderr)
        self.assertEqual(tomllib.loads(self.cli('config', 'export').stdout)['desktop_icons']['size'], 'medium')

    def test_desktop_widgets(self):
        self.user.mkdir()
        base = self.user / 'widgets.toml'
        base.write_text('''
[desktop_widgets]
active_profile = "Work desk"
[desktop_widgets.grid]
visible = false
cell_size = 24
[desktop_widgets.profile."Work desk"]
widget_order = ["a", "z"]
[desktop_widgets.profile."Work desk".canvas."Acme Inc. Studio 12345"]
width = 3840
height = 2160
[desktop_widgets.profile."Work desk".widget.z]
type = "clock"
output = "Acme Studio 12345"
anchor = "top_right"
offset_x = 32.5
offset_y = -1
box_width = 104
box_height = 0
rotation = 0.25
flip_y = true
settings.format = "%H:%M"
[desktop_widgets.profile."Work desk".widget.b]
type = "calendar"
output = "DP-1"
[desktop_widgets.profile."Work desk".widget.a]
type = "clock"
output = "DP-1"
[desktop_widgets.profile.empty]
''')
        self.overrides.parent.mkdir()
        self.overrides.write_text('''
[desktop_widgets.profile."Work desk"]
widget_order = ["z"]
[desktop_widgets.profile."Work desk".widget.z]
enabled = false
offset_x = 0
''')
        export = self.cli('config', 'export')
        self.assertNotIn('warning:', export.stderr)
        layout = tomllib.loads(export.stdout)['desktop_widgets']
        self.assertEqual(layout['active_profile'], 'Work desk')
        self.assertEqual(layout['grid'], {'visible': False, 'cell_size': 24, 'major_interval': 4})
        self.assertEqual(layout['profile']['empty']['widget_order'], [])
        work = layout['profile']['Work desk']
        self.assertEqual(work['widget_order'], ['z', 'a', 'b'])
        self.assertEqual(work['canvas'], {'Acme Inc. Studio 12345': {'width': 3840, 'height': 2160}})
        self.assertEqual(work['widget']['z'], {
            'type': 'clock', 'output': 'Acme Studio 12345', 'anchor': 'top_right',
            'offset_x': 0, 'offset_y': -1, 'box_width': 104, 'box_height': 0,
            'rotation': 0.25, 'flip_y': True, 'flip_x': False, 'enabled': False,
            'settings': {'format': '%H:%M'}})
        self.assertEqual(work['widget']['b']['anchor'], 'center')
        base.write_text(export.stdout)
        self.overrides.unlink()
        self.assertEqual(tomllib.loads(self.cli('config', 'export').stdout)['desktop_widgets'], layout)
        self.assertFalse(self.overrides.exists())

    def test_invalid_desktop_widgets(self):
        self.user.mkdir()
        base = self.user / 'widgets.toml'
        profile = 'desktop_widgets.profile.default'
        widget = profile + '.widget.clock'
        canvas = profile + '.canvas.DP-1'
        header = f'[{widget}]\ntype = "clock"\n'
        valid = header + 'output = "DP-1"\n'
        for source, path in [
            ('[desktop_widgets]\nactive_profile = "absent"', 'desktop_widgets.active_profile'),
            ('[desktop_widgets.profile."two.parts"]', 'desktop_widgets.profile.two.parts'),
            ('[desktop_widgets.profile."   "]', 'desktop_widgets.profile.'),
            (f'[{canvas}]\nwidth = 800', canvas + '.height'),
            (f'[{canvas}]\nwidth = 0\nheight = 600', canvas + '.width'),
            (f'[{canvas}]\nwidth = 800\nheight = -1', canvas + '.height'),
            (f'[{canvas}]\nwidth = 1.25\nheight = 600', canvas + '.width'),
            (f'[{canvas}]\nwidth = 2147483648\nheight = 600', canvas + '.width'),
            (f'[{profile}.canvas." "]\nwidth = 800\nheight = 600', profile + '.canvas'),
            (f'[{canvas}]\nwidth = 800\nheight = 600\n[{profile}.canvas.dp-1]\nwidth = 1\nheight = 2',
             profile + '.canvas.dp-1'),
            (f'[{profile}]\nwidget_order = "clock"', profile + '.widget_order'),
            (f'[{profile}]\nwidget_order = ["clock", "clock"]\n' + valid, profile + '.widget_order[1]'),
            (f'[{profile}]\nwidget_order = ["absent"]', profile + '.widget_order[0]'),
            (header, widget + '.output'),
            (header + 'output = "  "', widget + '.output'),
            (valid + 'anchor = "auto"', widget + '.anchor'),
            (valid + 'flip_x = 1', widget + '.flip_x'),
            (valid + 'offset_x = nan', widget + '.offset_x'),
            (valid + 'offset_y = 1e100', widget + '.offset_y'),
            (valid + 'box_width = -1', widget + '.box_width'),
            (valid + 'box_height = inf', widget + '.box_height'),
            (valid + 'rotation = "45"', widget + '.rotation'),
            (valid + 'settings.timezone = "Nowhere/Invalid"', widget + '.settings.timezone'),
            (valid + 'settings.font.italic = "yes"', widget + '.settings.font.italic'),
        ]:
            with self.subTest(source=source):
                base.write_text(source)
                issues = self.cli('config', 'validate', status=1).stderr
                self.assertIn(path, issues)
                self.assertIn(str(base), issues)
        base.write_text(valid + 'id = "another"\ncx = 20\nplacement_width = 1024\n')
        result = self.cli('config', 'export')
        for key in ('id', 'cx', 'placement_width'):
            self.assertIn(widget + '.' + key + ': unknown setting', result.stderr)
        self.assertEqual(tomllib.loads(result.stdout)['desktop_widgets']['profile']['default']['widget_order'],
                         ['clock'])

    def test_single_file(self):
        self.user.mkdir()
        (self.user / 'broken.toml').write_text('[broken')
        single = self.root / 'single.toml'
        self.cli('config', 'validate', single, status=1)
        single.write_text('[include]\nfiles = ["missing.toml"]')
        self.cli('config', 'validate', single)
        single.write_text('[theme')
        self.assertIn('single.toml:1:', self.cli('config', 'validate', single, status=1).stderr)

    def test_version(self):
        version = (Path(__file__).resolve().parents[2] / 'VERSION').read_text().strip()
        revision = (Path(binary).parent / 'pollen_git_revision.h').read_text().split('"')[1]
        suffix = f' ({revision})' if revision and revision != 'unknown' else ''
        for flag in ('-v', '-V', '--version'):
            self.assertEqual(self.cli(flag).stdout, f'pollen-desktop {version}{suffix}\n')
            self.cli(flag, 'extra', status=1)

    def test_arguments(self):
        for args in [(), ('config',), ('config', 'export'), ('config', 'validate')]:
            self.assertIn('pollen-desktop', self.cli(*args, '--help').stdout)
        for args in [(), ('unknown',), ('export', 'extra'), ('validate', 'a', 'b'), ('validate', '--bad')]:
            self.assertTrue(self.cli('config', *args, status=1).stderr)
        completions = self.cli('complete', '--', 'config', '').stdout
        self.assertEqual({line.split('\t')[0] for line in completions.splitlines()}, {'validate', 'export'})
        with open('/dev/full', 'w') as full:
            self.assertIn('failed to write', self.cli('config', 'export', stdout=full, status=1).stderr)


if __name__ == '__main__':
    binary = sys.argv.pop(1)
    unittest.main()
