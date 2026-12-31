_pinentry_exe = executable('pinentry-pollen',
  'main.cpp',
  'agent.cpp',
  'dialog.cpp',
  dependencies: [toolkit_dep, pollen_desktop_ipc_dep, umbriel_ipc_dep, pinentry_assuan_dep, pinentry_error_dep],
  cpp_args: pollen_cpp_args + ['-DPINENTRY_VERSION="' + meson.project_version() + '"'],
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
  test('pinentry-quality',
    executable('pinentry-quality-test', 'tests/quality.cpp', 'agent.cpp',
      dependencies: [toolkit_dep, pinentry_assuan_dep, pinentry_error_dep],
      cpp_args: pollen_cpp_args,
    ),
    suite: 'pinentry',
    timeout: 5,
  )
endif
