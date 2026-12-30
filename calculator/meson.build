_calc_deps = [dependency('libqalculate'), dependency('threads')]
_calc_inc = include_directories('src')
_calc_history_deps = [dependency('glib-2.0', include_type: 'system'), dependency('nlohmann_json')]
_calc_engine = static_library('calculator-engine', 'src/engine.cpp', 'src/programmer/expression.cpp',
  include_directories: _calc_inc,
  dependencies: _calc_deps,
  cpp_args: pollen_cpp_args,
)
pollen_calc_exe = executable('pollen-calc',
  'src/main.cpp', 'src/mode_picker.cpp', 'src/window.cpp', 'src/keypad.cpp', 'src/evaluator.cpp', 'src/palette_watcher.cpp',
  'src/expression/editor.cpp', 'src/memory_bar.cpp',
  'src/history/history.cpp', 'src/history/panel.cpp', 'src/programmer/panel.cpp',
  include_directories: _calc_inc,
  dependencies: [toolkit_dep, toolkit_palette_file_dep, pollen_desktop_ipc_dep] + _calc_deps + _calc_history_deps,
  link_with: _calc_engine,
  cpp_args: pollen_cpp_args + ['-DPOLLEN_VERSION="' + meson.project_version() + '"'],
  install: true,
  install_rpath: toolkit_install_dir,
  install_tag: 'pollen-calc',
)

_calc_assets = get_option('datadir') / 'pollen-calc/assets'
install_subdir('assets/translations', install_dir: _calc_assets, install_tag: 'pollen-calc')
install_data('data/dev.noctalia.Pollen.Calculator.desktop',
  install_dir: get_option('datadir') / 'applications', install_tag: 'pollen-calc')
run_command('ln', '-sfnT', meson.current_source_dir() / 'assets', meson.current_build_dir() / 'assets', check: true)
meson.add_devenv({'POLLEN_CALC_APP_ASSETS_DIR': meson.current_source_dir() / 'assets'})

if build_tests
  test('calculator-programmer',
    executable('calculator-programmer-test', 'tests/programmer_test.cpp',
      include_directories: [_calc_inc, include_directories('../toolkit')],
      dependencies: _calc_deps,
      link_with: _calc_engine,
      cpp_args: pollen_cpp_args,
      build_by_default: false),
    suite: 'calculator')
  test('calculator-basic-input',
    executable('calculator-basic-input-test', 'tests/basic_input_test.cpp',
      include_directories: [_calc_inc, include_directories('../toolkit')],
      cpp_args: pollen_cpp_args,
      build_by_default: false),
    suite: 'calculator')
  test('calculator-history',
    executable('calculator-history-test', 'tests/history_test.cpp', 'src/history/history.cpp',
      include_directories: [_calc_inc, include_directories('../toolkit')],
      dependencies: _calc_history_deps,
      cpp_args: pollen_cpp_args,
      build_by_default: false),
    suite: 'calculator')
  test('calculator-engine',
    executable('calculator-engine-test', 'tests/engine_test.cpp',
      include_directories: [_calc_inc, include_directories('../toolkit')],
      dependencies: _calc_deps,
      link_with: _calc_engine,
      cpp_args: pollen_cpp_args,
      build_by_default: false),
    suite: 'calculator')
endif
