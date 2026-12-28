# Each test builds tests/<name>_test.cpp (dashes become underscores) with the shared library identity, asset roots and
# English catalog setup, and links only the modules it exercises.

# ── Tools ─────────────────────────────────────────────────────────────────────
_luciole_python = import('python').find_installation('python3')
# The launcher suite starts its own private bus, never the desktop session bus.
find_program('dbus-daemon')
find_program('glib-compile-schemas')

# ── Server side of the Wayland protocols ──────────────────────────────────────
_luciole_activation_server = custom_target('launch-activation-server-header',
  input: wayland_protocols_dir / 'staging/xdg-activation/xdg-activation-v1.xml',
  output: 'launch-activation-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
_luciole_dialog_server = custom_target('modal-dialog-server-header',
  input: wayland_protocols_dir / 'staging/xdg-dialog/xdg-dialog-v1.xml',
  output: 'modal-dialog-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
luciole_protocol_headers += [_luciole_activation_server, _luciole_dialog_server]

# ── Kernels without rename flags ──────────────────────────────────────────────
_luciole_rename_flags_unsupported = shared_module('luciole-rename-flags-unsupported',
  'rename_flags_unsupported.cpp',
  build_by_default: false,
  cpp_args: pollen_cpp_args,
  dependencies: dependency('dl'),
)
_luciole_reject_rename_flags = 'LD_PRELOAD=' + _luciole_rename_flags_unsupported.full_path()

# ── Tests ─────────────────────────────────────────────────────────────────────
# Besides `name` and `deps`: `sources` to add, a Python `wrapper` that runs the program, `depends` for its environment,
# `timeout` in seconds (30), `env`, and `setup: false` for a test that initializes the library itself.
_luciole_gio_env = ['G_DEBUG=fatal-warnings', 'GIO_USE_VFS=local']
_luciole_test_table = [
  {'name': 'adaptive-sidebar', 'deps': [_luciole_model_dep]},
  {'name': 'admin-access', 'deps': [_luciole_operations_dep, _luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'admin-browse', 'deps': [_luciole_fs_dep], 'env': _luciole_gio_env},
  {'name': 'archive-service', 'deps': [_luciole_operations_dep], 'timeout': 90, 'env': _luciole_gio_env},
  {'name': 'atomic-file', 'deps': [_luciole_fs_dep]},
  {'name': 'batch-rename-service', 'deps': [_luciole_operations_dep], 'env': _luciole_gio_env},
  {'name': 'browser-actions', 'deps': [_luciole_browser_dep, _luciole_ui_dep, _luciole_config_dep],
    'env': _luciole_gio_env},
  {'name': 'browser-controller', 'deps': [_luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'chooser-policy', 'deps': [_luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'clipboard', 'deps': [_luciole_clipboard_dep, dependency('wayland-server')], 'env': _luciole_gio_env},
  {'name': 'content-type-glyph', 'deps': [_luciole_model_dep]},
  {'name': 'create-service', 'deps': [_luciole_operations_dep, _luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'device-mount', 'deps': [_luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'directory-model', 'deps': [_luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'directory-session', 'deps': [_luciole_fs_dep], 'env': _luciole_gio_env},
  {'name': 'directory-tree', 'deps': [_luciole_browser_dep], 'timeout': 60, 'env': _luciole_gio_env},
  {'name': 'disk-usage', 'deps': [_luciole_fs_dep], 'env': _luciole_gio_env},
  {'name': 'disk-usage-layout', 'deps': [_luciole_ui_dep]},
  {'name': 'drive-glyph', 'deps': [_luciole_ui_dep]},
  {'name': 'drive-removal', 'deps': [_luciole_app_jobs_dep], 'env': _luciole_gio_env},
  {'name': 'drive-unmount', 'deps': [_luciole_fs_dep], 'env': _luciole_gio_env},
  {'name': 'empty-trash-service', 'deps': [_luciole_operations_dep], 'env': _luciole_gio_env},
  {'name': 'extraction-launcher', 'deps': [_luciole_platform_dep], 'env': _luciole_gio_env},
  {'name': 'file-chooser-portal', 'deps': [_luciole_platform_dep], 'env': _luciole_gio_env},
  {'name': 'file-filter', 'deps': [_luciole_fs_dep], 'env': _luciole_gio_env},
  {'name': 'file-grid-layout', 'deps': [_luciole_browser_dep, _luciole_ui_dep], 'env': _luciole_gio_env},
  {'name': 'file-groups', 'deps': [_luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'file-icon', 'deps': [_luciole_thumbnails_dep, _luciole_imaging_dep, _luciole_system_dep],
    'env': _luciole_gio_env},
  {'name': 'file-launcher', 'deps': [_luciole_platform_dep], 'wrapper': files('file_launcher_test.py')},
  {'name': 'file-payload', 'deps': [_luciole_clipboard_dep], 'env': _luciole_gio_env},
  {'name': 'file-tooltip', 'deps': [_luciole_ui_dep, _luciole_fs_dep], 'env': _luciole_gio_env},
  {'name': 'folder-icon', 'deps': [_luciole_fs_dep, _luciole_system_dep], 'env': _luciole_gio_env},
  {'name': 'folder-item-count', 'deps': [_luciole_fs_dep], 'env': _luciole_gio_env},
  {'name': 'folder-totals', 'deps': [_luciole_fs_dep], 'timeout': 60, 'env': _luciole_gio_env},
  {'name': 'folder-views', 'deps': [_luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'icon-theme', 'deps': [_luciole_thumbnails_dep, _luciole_imaging_dep, _luciole_system_dep],
    'wrapper': files('icon_theme_test.py')},
  {'name': 'input-lifetime', 'deps': [toolkit_dep]},
  {'name': 'job-routing', 'deps': [_luciole_browser_dep]},
  {'name': 'launch-activation', 'deps': [_luciole_platform_dep, dependency('wayland-server')],
    'sources': [_luciole_activation_server]},
  {'name': 'link-target', 'deps': [_luciole_fs_dep], 'env': _luciole_gio_env},
  {'name': 'miller-columns', 'deps': [_luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'modal-dialog', 'deps': [_luciole_platform_dep, dependency('wayland-server')],
    'sources': [_luciole_dialog_server]},
  {'name': 'navigation-services', 'deps': [_luciole_browser_dep, _luciole_platform_dep], 'env': _luciole_gio_env},
  {'name': 'operation-activity', 'deps': [_luciole_app_jobs_dep], 'env': _luciole_gio_env},
  {'name': 'operation-history', 'deps': [_luciole_app_jobs_dep], 'timeout': 120, 'env': _luciole_gio_env},
  {'name': 'palette-file', 'deps': [_luciole_ui_dep]},
  {'name': 'path-completion', 'deps': [_luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'permission-service', 'deps': [_luciole_operations_dep], 'env': _luciole_gio_env},
  {'name': 'places', 'deps': [_luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'places-sidebar', 'deps': [_luciole_ui_dep], 'env': _luciole_gio_env},
  {'name': 'posix-rename', 'deps': [_luciole_fs_dep]},
  {'name': 'preview-metadata', 'deps': [_luciole_thumbnails_dep, _luciole_imaging_dep],
    'timeout': 60, 'env': _luciole_gio_env},
  {'name': 'preview-service', 'deps': [_luciole_thumbnails_dep, _luciole_ui_dep], 'env': _luciole_gio_env},
  {'name': 'preview-syntax', 'deps': [_luciole_thumbnails_dep, _luciole_ui_dep], 'env': _luciole_gio_env},
  {'name': 'program-launcher', 'deps': [_luciole_platform_dep], 'env': _luciole_gio_env},
  {'name': 'provider-copy-history', 'deps': [_luciole_operations_dep],
    'wrapper': files('provider_copy_history_test.py'), 'timeout': 60, 'env': _luciole_gio_env},
  {'name': 'provider-move-history', 'deps': [_luciole_operations_dep], 'timeout': 60, 'env': _luciole_gio_env},
  {'name': 'provider-transfer', 'deps': [_luciole_operations_dep],
    'sources': files('local_device.cpp'), 'env': _luciole_gio_env},
  {'name': 'recent-files', 'deps': [_luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'rename-refusal', 'deps': [_luciole_operations_dep],
    'depends': _luciole_rename_flags_unsupported, 'env': _luciole_gio_env + [_luciole_reject_rename_flags]},
  {'name': 'rename-service', 'deps': [_luciole_operations_dep, _luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'restore-service', 'deps': [_luciole_operations_dep], 'env': _luciole_gio_env},
  {'name': 'selection-details', 'deps': [_luciole_browser_dep], 'timeout': 60, 'env': _luciole_gio_env},
  {'name': 'settings', 'deps': [_luciole_config_dep, _luciole_browser_dep], 'env': ['G_DEBUG=fatal-warnings']},
  {'name': 'shared-helpers', 'deps': [_luciole_operations_dep], 'env': _luciole_gio_env},
  {'name': 'state-store', 'deps': [_luciole_config_dep], 'env': _luciole_gio_env},
  {'name': 'storage-kind', 'deps': [_luciole_fs_dep]},
  {'name': 'system-mounts', 'deps': [_luciole_operations_dep, _luciole_platform_dep], 'env': _luciole_gio_env},
  {'name': 'tab-workspace', 'deps': [_luciole_browser_dep]},
  {'name': 'text-edit-menu', 'deps': [_luciole_ui_dep]},
  {'name': 'thumbnail', 'deps': [_luciole_thumbnails_dep, _luciole_imaging_dep, dependency('libwebp')],
    'timeout': 90, 'env': _luciole_gio_env},
  {'name': 'time-format', 'deps': [_luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'transfer-copied-move', 'deps': [_luciole_operations_dep], 'timeout': 90, 'env': _luciole_gio_env},
  {'name': 'transfer-copy-history', 'deps': [_luciole_operations_dep], 'timeout': 90, 'env': _luciole_gio_env},
  {'name': 'transfer-merge', 'deps': [_luciole_operations_dep], 'timeout': 90, 'env': _luciole_gio_env},
  {'name': 'transfer-move-history', 'deps': [_luciole_operations_dep], 'timeout': 90, 'env': _luciole_gio_env},
  {'name': 'transfer-native-parent', 'deps': [_luciole_operations_dep], 'timeout': 90, 'env': _luciole_gio_env},
  {'name': 'transfer-overlapping-copy', 'deps': [_luciole_operations_dep], 'timeout': 90, 'env': _luciole_gio_env},
  {'name': 'transfer-overlapping-move', 'deps': [_luciole_operations_dep], 'timeout': 90, 'env': _luciole_gio_env},
  {'name': 'transfer-pacing', 'deps': [_luciole_operations_dep], 'timeout': 90, 'env': _luciole_gio_env},
  {'name': 'transfer-repeated-history', 'deps': [_luciole_operations_dep], 'timeout': 90, 'env': _luciole_gio_env},
  {'name': 'transfer-service', 'deps': [_luciole_operations_dep], 'timeout': 90, 'env': _luciole_gio_env},
  {'name': 'transfer-writeback', 'deps': [_luciole_operations_dep], 'timeout': 90, 'env': _luciole_gio_env},
  {'name': 'trash-browse', 'deps': [_luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'trash-history', 'deps': [_luciole_app_jobs_dep], 'env': _luciole_gio_env},
  {'name': 'trash-service', 'deps': [_luciole_operations_dep, _luciole_browser_dep], 'env': _luciole_gio_env},
  {'name': 'view-preference-writer', 'deps': [_luciole_config_dep], 'env': ['G_DEBUG=fatal-warnings']},
  {'name': 'window-move-gesture', 'deps': [_luciole_model_dep]},
  {'name': 'window-resize-border', 'deps': [_luciole_model_dep]},
  {'name': 'worker-i18n-lifetime', 'deps': [_luciole_fs_dep], 'setup': false, 'env': _luciole_gio_env},
  {'name': 'ws-discovery', 'deps': [_luciole_fs_dep],
    'wrapper': files('ws_discovery_test.py'), 'env': _luciole_gio_env},
  {'name': 'xdg-dirs', 'deps': [_luciole_fs_dep]},
]

_luciole_test_args = pollen_cpp_args + [
  '-DLUCIOLE_SOURCE_ROOT="' + meson.project_source_root() / 'luciole' + '"',
  '-DLUCIOLE_TOOLKIT_ASSETS="' + meson.project_source_root() / 'toolkit/assets' + '"',
]
_luciole_test_exes = {}
foreach _luciole_test : _luciole_test_table
  _luciole_name = _luciole_test['name']
  _luciole_env = _luciole_test.get('env', [])
  _luciole_local_gio = 'GIO_USE_VFS=local' in _luciole_env
  _luciole_exe = executable('luciole-' + _luciole_name + '-test',
    _luciole_test.get('setup', true) ? files('library_test_setup.cpp') : [],
    _luciole_name.replace('-', '_') + '_test.cpp',
    _luciole_test.get('sources', []),
    dependencies: _luciole_test['deps'] + [toolkit_dep] + (_luciole_local_gio ? [_luciole_gio] : []),
    build_by_default: false,
    cpp_args: _luciole_test_args + (_luciole_local_gio ? ['-DLUCIOLE_TEST_LOCAL_GIO'] : []),
    override_options: ['b_ndebug=false'],
  )
  _luciole_wrapped = 'wrapper' in _luciole_test
  test(_luciole_name, _luciole_wrapped ? _luciole_python : _luciole_exe,
    args: _luciole_wrapped ? [_luciole_test['wrapper'], _luciole_exe] : [],
    suite: 'luciole',
    timeout: _luciole_test.get('timeout', 30),
    env: _luciole_env,
    depends: _luciole_test.get('depends', []),
  )
  _luciole_test_exes += {_luciole_name: _luciole_exe}
endforeach

# ── Tests that run a program again ────────────────────────────────────────────
foreach _luciole_suffix, _luciole_error : {'without-rename-flags': 'EINVAL', 'without-renameat2': 'ENOSYS'}
  test('posix-rename-' + _luciole_suffix, _luciole_test_exes['posix-rename'],
    suite: 'luciole',
    env: [_luciole_reject_rename_flags, 'LUCIOLE_TEST_RENAME_ERROR=' + _luciole_error],
    depends: _luciole_rename_flags_unsupported,
  )
endforeach

# The provider suites over real connections. Skipped where the server or GVfs is missing.
test('sftp-provider', _luciole_python,
  args: [
    files('sftp_provider_test.py'),
    _luciole_test_exes['provider-copy-history'],
    _luciole_test_exes['provider-move-history'],
    _luciole_test_exes['provider-transfer'],
  ],
  suite: 'luciole',
  timeout: 120,
)
test('webdav-provider', _luciole_python,
  args: [
    files('webdav_provider_test.py'),
    _luciole_test_exes['provider-copy-history'],
    _luciole_test_exes['provider-transfer'],
  ],
  suite: 'luciole',
  timeout: 120,
)

test('headless-cli', _luciole_python,
  args: [files('cli_test.py'), luciole_exe, meson.project_version()],
  suite: 'luciole',
)
