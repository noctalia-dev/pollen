_greeter_lock_xml = wayland_protocols_dir / 'staging/ext-session-lock/ext-session-lock-v1.xml'
_greeter_lock_header = custom_target('greeter-session-lock-header',
  input: _greeter_lock_xml,
  output: 'ext-session-lock-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
greeter_protocol_headers = [_greeter_lock_header]
_greeter_lock_source = custom_target('greeter-session-lock-source',
  input: _greeter_lock_xml,
  output: 'ext-session-lock-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
  depends: _greeter_lock_header,
)

_greeter_inc = include_directories('src')
_greeter_toml = dependency('tomlplusplus', include_type: 'system')
_greeter_dependencies = [toolkit_dep, pollen_desktop_ipc_dep, dependency('threads'), _greeter_toml]
_greeter_login = files(
  'src/appearance.cpp', 'src/login/config.cpp', 'src/login/config_file.cpp',
  'src/login/handoff.cpp', 'src/login/sessions.cpp', 'src/login/session_preferences.cpp', 'src/login/shared.cpp',
)
_greeter_login_args = []
subdir('service')
if _greeter_state != ''
  _greeter_login_args += ['-DPOLLEN_GREETER_STATE_DIR="' + _greeter_state + '"']
endif
_greeter_helper = executable('pollen-pam-helper', 'src/auth/pam_helper.cpp', 'src/auth/pam_conversation.cpp',
  include_directories: _greeter_inc,
  dependencies: greeter_pam_dep,
  cpp_args: pollen_cpp_args + ['-DPOLLEN_PAM_SERVICE="' + pam_service + '"'],
  install: true,
  install_tag: 'pollen-greeter',
)
# Keep the privileged manager out of lock-only installations.
_install_login = _greeter_init != 'none'
# Static PAM policies use this condition to select optional keyring modules.
_keyring_selector = shared_module('pam_pollen_keyring', 'src/auth/keyring.cpp',
  name_prefix: '',
  include_directories: _greeter_inc,
  dependencies: greeter_pam_dep,
  cpp_args: pollen_cpp_args,
  build_by_default: _install_login,
  install: _install_login,
  install_dir: get_option('libdir') / 'security',
  install_tag: 'pollen-greeter',
)
_login_pam_args = [
  '-DPOLLEN_GREETER_PAM="' + _greeter_names['GREETER_PAM'] + '"',
  '-DPOLLEN_LOGIN_PAM="' + _greeter_names['USER_PAM'] + '"',
]
executable('pollen-login',
  'src/manager/terminal.cpp', 'src/manager/handoff.cpp',
  'src/manager/main.cpp', 'src/manager/authorization.cpp', 'src/manager/worker.cpp', 'src/manager/session.cpp',
  'src/login/config_file.cpp', 'src/login/sessions.cpp', 'src/auth/pam_conversation.cpp',
  include_directories: [_greeter_inc, include_directories('../toolkit', '../protocols')],
  dependencies: [greeter_pam_dep, dependency('glib-2.0'), _greeter_toml],
  cpp_args: pollen_cpp_args + _login_pam_args + [
    '-DPOLLEN_LOGIN_BINDIR="' + _greeter_bin + '"',
    '-DPOLLEN_LOGIN_ACCOUNT="' + _greeter_names['USER'] + '"',
    '-DPOLLEN_LOGIN_UMBRIEL="' + _greeter_paths['UMBRIEL'] + '"',
    '-DPOLLEN_LOGIN_UI="' + _greeter_bin / 'pollen-greeter' + '"',
    '-DPOLLEN_LOGIN_VT=' + get_option('greeter_vt').to_string(),
  ],
  build_by_default: _install_login,
  install: _install_login,
  install_tag: 'pollen-greeter',
)

pollen_greeter_exe = executable('pollen-greeter',
  'src/main.cpp', 'src/login/pointer.cpp', 'src/lock/lock_surface.cpp', 'src/prompt/prompt.cpp',
  'src/auth/pam_client.cpp', _greeter_login, greeter_protocol_headers, _greeter_lock_source,
  include_directories: _greeter_inc,
  dependencies: _greeter_dependencies,
  cpp_args: pollen_cpp_args + _greeter_login_args + ['-DPOLLEN_PAM_HELPER="pollen-pam-helper"'],
  link_depends: _greeter_helper,
  install: true,
  install_rpath: toolkit_install_dir,
  install_tag: 'pollen-greeter',
)

executable('pollen-login-appearance',
  'src/login/service.cpp', 'src/login/shared.cpp', 'src/appearance.cpp',
  include_directories: _greeter_inc,
  dependencies: _greeter_dependencies,
  cpp_args: pollen_cpp_args,
  install: true,
  install_dir: get_option('libexecdir'),
  install_rpath: toolkit_install_dir,
  install_tag: 'pollen-greeter',
)

_greeter_assets = get_option('datadir') / 'pollen-greeter/assets'
install_subdir('assets/translations', install_dir: _greeter_assets, install_tag: 'pollen-greeter')
install_data('../brand/colors/pollen.json', install_dir: _greeter_assets, install_tag: 'pollen-greeter')
run_command('ln', '-sfnT', meson.current_source_dir() / 'assets', meson.current_build_dir() / 'assets', check: true)
_greeter_env = {'POLLEN_GREETER_APP_ASSETS_DIR': meson.current_source_dir() / 'assets'}
meson.add_devenv(_greeter_env)

if build_tests
  test('greeter-service', find_program('python3'), args: files('tests/service_test.py'), suite: 'greeter')
  _greeter_test_inc = [_greeter_inc, include_directories('../toolkit/tests')]
  foreach _greeter_name, _greeter_sources : {'login': _greeter_login + login_client, 'appearance': files('src/appearance.cpp')}
    test('greeter-' + _greeter_name,
      executable('greeter-' + _greeter_name + '-test', 'tests/' + _greeter_name + '_test.cpp', _greeter_sources,
        include_directories: _greeter_test_inc,
        dependencies: _greeter_dependencies,
        cpp_args: pollen_cpp_args + _greeter_login_args,
        build_by_default: false,
      ),
      suite: 'greeter',
      env: toolkit_env + _greeter_env,
    )
  endforeach
  # The test helper uses a disposable PAM directory, never the machine's policy.
  _greeter_auth_module = shared_module('greeter-auth-module', 'tests/auth_module.cpp',
    include_directories: _greeter_test_inc,
    dependencies: greeter_pam_dep,
    cpp_args: pollen_cpp_args,
    build_by_default: false,
  )
  test('greeter-manager',
    executable('greeter-manager-test', 'tests/manager.cpp', 'src/manager/authorization.cpp', 'src/manager/session.cpp', 'src/auth/pam_conversation.cpp',
      include_directories: _greeter_test_inc,
      dependencies: greeter_pam_dep,
      cpp_args: pollen_cpp_args + _login_pam_args,
      build_by_default: false,
    ),
    args: [_greeter_auth_module.full_path(), _keyring_selector.full_path(), files('../packaging/arch/pollen-login.pam')],
    depends: [_greeter_auth_module, _keyring_selector],
    suite: 'greeter',
  )
  _greeter_auth_helper = executable('greeter-auth-test-helper', 'tests/auth_helper.cpp', 'src/auth/pam_helper.cpp', 'src/auth/pam_conversation.cpp',
    include_directories: _greeter_test_inc,
    dependencies: greeter_pam_dep,
    cpp_args: pollen_cpp_args + ['-DPOLLEN_PAM_SERVICE="pollen-test"'],
    link_args: ['-Wl,--wrap=pam_start,--wrap=stat,--wrap=stat64,--wrap=access'],
    build_by_default: false,
  )
  test('greeter-auth',
    executable('greeter-auth-test', 'tests/auth.cpp', 'src/auth/pam_client.cpp',
      include_directories: _greeter_test_inc + [include_directories('../toolkit')],
      cpp_args: pollen_cpp_args + ['-DPOLLEN_PAM_HELPER="greeter-auth-test-helper"'],
      link_args: ['-Wl,--wrap=clock_gettime,--wrap=getsockopt'],
      build_by_default: false,
    ),
    args: [_greeter_auth_module.full_path()],
    depends: [_greeter_auth_module, _greeter_auth_helper],
    suite: 'greeter',
  )
endif
