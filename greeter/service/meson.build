# D-Bus activates the appearance service independently of the distribution's greetd setup.
configure_file(
  input: 'dev.noctalia.Pollen.Greeter.service.in',
  output: 'dev.noctalia.Pollen.Greeter.service',
  configuration: {'helper': get_option('prefix') / get_option('libexecdir') / 'pollen-login-appearance'},
  install: true, install_dir: get_option('datadir') / 'dbus-1/system-services',
  install_tag: 'pollen-greeter',
)
install_data('dev.noctalia.Pollen.Greeter.conf',
  install_dir: get_option('datadir') / 'dbus-1/system.d', install_tag: 'pollen-greeter')
install_data('dev.noctalia.pollen.greeter.policy',
  install_dir: get_option('datadir') / 'polkit-1/actions', install_tag: 'pollen-greeter')

_greeter_init = get_option('greeter_init')
_greeter_service_dir = get_option('greeter_service_dir')
_greeter_state = get_option('greeter_state_dir')
if _greeter_init == 'none'
  if _greeter_service_dir != '' or _greeter_state != '' or get_option('greeter_config') != ''
    error('Select greeter_init=custom or a native init system to install greetd configuration')
  endif
  subdir_done()
endif
if _greeter_init == 'systemd' and _greeter_service_dir == ''
  _greeter_systemd = dependency('systemd', method: 'pkg-config', required: false, allow_fallback: false)
  if _greeter_systemd.found()
    _greeter_service_dir = _greeter_systemd.get_variable(pkgconfig: 'systemdsystemunitdir', default_value: '')
  endif
endif
if _greeter_init == 'custom'
  if _greeter_service_dir != '' or get_option('greeter_dependencies').length() > 0
    error('greeter_init=custom leaves service installation and ordering to the package')
  endif
elif not _greeter_service_dir.startswith('/') or '..' in _greeter_service_dir.split('/')
  error('Set -Dgreeter_service_dir to the absolute target service directory for ' + _greeter_init)
endif

_greeter_user = get_option('greeter_user')
_greeter_group = get_option('greeter_group')
_greeter_tmpfiles = get_option('greeter_tmpfiles_dir')
if _greeter_state == '' and (_greeter_group != '' or _greeter_tmpfiles != '')
  error('greeter_group and greeter_tmpfiles_dir require greeter_state_dir')
endif
if _greeter_tmpfiles == ''
  _greeter_tmpfiles = get_option('prefix') / 'lib/tmpfiles.d'
endif
_greeter_names = {
  'USER': _greeter_user,
  'GROUP': _greeter_group == '' ? _greeter_user : _greeter_group,
  'GREETER_PAM': get_option('greeter_pam_service'),
  'USER_PAM': get_option('greeter_user_pam_service'),
}
foreach _key, _value : _greeter_names
  _name = _value.replace('-', '_').replace('.', '_')
  if _value == '' or _name != _name.underscorify() or _value.startswith('-') or _value.startswith('.')
    error('Expected a simple account or PAM service name for ' + _key)
  endif
  if _key in ['USER', 'GROUP'] and (_value == 'root' or '0123456789'.contains(_value.substring(0, 1)))
    error(_key + ' must name an unprivileged account or group on the target')
  endif
endforeach

_greeter_bin = get_option('prefix') / get_option('bindir')
_greeter_umbriel = get_option('greeter_umbriel')
_greeter_conf = get_option('greeter_config')
if _greeter_conf == ''
  _greeter_conf = get_option('prefix') / get_option('sysconfdir') / 'greetd/pollen-greeter.toml'
elif _greeter_conf.endswith('/greetd/config.toml')
  error('greeter_config must be separate from the stock greetd config')
endif
_greeter_paths = {
  'CONFIG': _greeter_conf,
  'GREETD': get_option('greeter_greetd'),
  'UMBRIEL': _greeter_umbriel == '' ? _greeter_bin / 'umbriel' : _greeter_umbriel,
  'GREETER': _greeter_bin / 'pollen-greeter',
  'LOGGER': get_option('greeter_logger'),
  'OPENRC_RUN': get_option('greeter_openrc_run'),
  'SV': get_option('greeter_runit_sv'),
}
if _greeter_state != ''
  if _greeter_state == '/var/lib/pollen-login-appearance'
    error('The shared login appearance directory must be separate from private session history')
  endif
  _greeter_paths += {'STATE': _greeter_state, 'TMPFILES': _greeter_tmpfiles}
endif
# The same paths are read by init, TOML and the greeter account's shell.
foreach _key, _path : _greeter_paths
  _portable = _path.replace('/', '_').replace('-', '_').replace('.', '_').replace('+', '_')
  if not _path.startswith('/') or _path.endswith('/') or '//' in _path or '.' in _path.split('/') or '..' in _path.split('/') or _portable != _portable.underscorify()
    error(_key + ' needs an absolute, shell-safe path for the login service: ' + _path)
  endif
endforeach

_greeter_deps = []
foreach _dep : get_option('greeter_dependencies')
  _name = _dep.replace('-', '_').replace('.', '_').replace('@', '_')
  if _greeter_init == 'runit'
    if not _dep.startswith('/') or '..' in _dep.split('/')
      error('runit prerequisites must be absolute service paths')
    endif
    _name = _name.replace('/', '_')
  endif
  if _name == '' or _name != _name.underscorify() or _dep.startswith('-')
    error('Invalid greeter dependency: ' + _dep)
  endif
  if _greeter_init == 'systemd'
    _greeter_deps += ['Requires=' + _dep, 'After=' + _dep]
  elif _greeter_init == 'openrc'
    _greeter_deps += ['    need ' + _dep]
  elif _greeter_init == 'dinit'
    _greeter_deps += ['depends-on: ' + _dep]
  else
    _greeter_deps += [_greeter_paths['SV'] + ' -w 30 check ' + _dep]
  endif
endforeach

_greeter_config = _greeter_paths + _greeter_names + {
  'VT': get_option('greeter_vt'),
  'TTY_INSTANCE': '@tty' + get_option('greeter_vt').to_string(),
  'DEPENDENCIES': '\n'.join(_greeter_deps),
}
configure_file(input: 'greetd.toml.in', output: 'pollen-greeter.toml', configuration: _greeter_config)
# Keep the administrator's account and session choices on reinstall (service_test.py).
meson.add_install_script(find_program('python3'), files('install_config.py'),
  meson.current_build_dir() / 'pollen-greeter.toml', _greeter_conf, install_tag: 'pollen-greeter')
if _greeter_state != ''
  configure_file(input: 'tmpfiles.in', output: 'pollen-greeter.conf', configuration: _greeter_config,
    install_dir: _greeter_tmpfiles, install_tag: 'pollen-greeter')
endif
if _greeter_init == 'custom'
  subdir_done()
endif

_greeter_service = 'pollen-greeter'
if _greeter_init == 'systemd'
  _greeter_service += '.service'
elif _greeter_init == 'runit'
  _greeter_service_dir = _greeter_service_dir / _greeter_service
  _greeter_service = 'run'
  install_data('finish', install_dir: _greeter_service_dir, install_mode: 'rwxr-xr-x', install_tag: 'pollen-greeter')
  _greeter_log = configure_file(input: 'runit-log.in', output: 'log-run', configuration: _greeter_config)
  install_data(_greeter_log, rename: 'run', install_dir: _greeter_service_dir / 'log',
    install_mode: 'rwxr-xr-x', install_tag: 'pollen-greeter')
endif
configure_file(
  input: _greeter_init + '.in', output: _greeter_service, configuration: _greeter_config,
  install_dir: _greeter_service_dir, install_tag: 'pollen-greeter',
  install_mode: _greeter_init in ['openrc', 'runit'] ? 'rwxr-xr-x' : 'rw-r--r--',
)
