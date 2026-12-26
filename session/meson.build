_session_bin = get_option('prefix') / get_option('bindir')
_session_data = get_option('datadir') / 'pollen-session'
_session_paths = {
  'SESSION': _session_bin / 'pollen-session',
  'DESKTOP': _session_bin / 'pollen-desktop',
  'POLKIT': _session_bin / 'pollen-polkit',
  'RECOVERY': get_option('prefix') / get_option('libexecdir') / 'pollen-desktop-recovery',
  'PROFILE': get_option('prefix') / _session_data / 'umbriel.toml',
}

configure_file(
  input: 'pollen-session.in',
  output: 'pollen-session',
  configuration: _session_paths,
  install_dir: get_option('bindir'),
  install_mode: 'rwxr-xr-x',
  install_tag: 'pollen-session',
)
_session_units = get_option('prefix') / 'lib/systemd/user'
foreach _session_name, _session_dir : {
  'pollen.desktop': get_option('datadir') / 'wayland-sessions',
  'umbriel@pollen.service': _session_units,
  'pollen-desktop.service': _session_units,
  'pollen-polkit.service': _session_units,
  'pollen-desktop': get_option('prefix') / 'lib/dinit.d/user',
  'pollen-polkit': get_option('prefix') / 'lib/dinit.d/user',
}
  configure_file(
    input: _session_name + '.in',
    output: _session_name,
    configuration: _session_paths,
    install_dir: _session_dir,
    install_tag: 'pollen-session',
  )
endforeach
install_data('umbriel.toml', install_dir: _session_data, install_tag: 'pollen-session')
install_data('pollen-portals.conf',
  install_dir: get_option('datadir') / 'xdg-desktop-portal',
  install_tag: 'pollen-session',
)

if build_tests
  test('session-launch', find_program('python3'), args: files('tests/session_test.py'), suite: 'session')
endif
