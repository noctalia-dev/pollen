_pinentry_terminal = get_option('pinentry_terminal')
if _pinentry_terminal != '' and not _pinentry_terminal.startswith('/')
  error('pinentry_terminal must be an absolute path')
endif
_pinentry_config = configuration_data()
_pinentry_config.set_quoted('PINENTRY_VERSION', meson.project_version())
_pinentry_config.set_quoted('PINENTRY_TERMINAL', _pinentry_terminal)
configure_file(output: 'pinentry_config.h', configuration: _pinentry_config)

_pinentry_exe = executable('pinentry-pollen',
  'main.cpp',
  'agent.cpp',
  'dialog.cpp',
  'secret.cpp',
  dependencies: [toolkit_dep, pollen_desktop_ipc_dep, umbriel_ipc_dep, pinentry_assuan_dep, pinentry_error_dep],
  cpp_args: pollen_cpp_args,
  install: true,
  install_rpath: toolkit_install_dir,
  install_tag: 'pinentry-pollen',
)

_pinentry_assets = get_option('datadir') / 'pinentry-pollen/assets'
install_subdir('assets/translations', install_dir: _pinentry_assets, install_tag: 'pinentry-pollen')
install_data('../brand/colors/pollen.json', install_dir: _pinentry_assets, install_tag: 'pinentry-pollen')
run_command('ln', '-sfnT', meson.current_source_dir() / 'assets', meson.current_build_dir() / 'assets', check: true)

if build_tests
  test('pinentry-protocol', find_program('python3'),
    args: [files('tests/protocol.py'), _pinentry_exe],
    suite: 'pinentry',
  )
  foreach name, sources : {'quality': ['tests/quality.cpp', 'agent.cpp'], 'secret': ['tests/secret.cpp']}
    test('pinentry-' + name,
      executable('pinentry-' + name + '-test', sources, 'secret.cpp',
        dependencies: [toolkit_dep, pinentry_assuan_dep, pinentry_error_dep],
        cpp_args: pollen_cpp_args,
      ),
      suite: 'pinentry',
      timeout: 5,
    )
  endforeach
endif
