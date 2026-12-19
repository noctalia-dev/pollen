# pollen-desktop: desktop UI and pollen-theme run-once generator.

_desktop_toml_dep = dependency('tomlplusplus')
_desktop_json_dep = dependency('nlohmann_json')
_desktop_sdbus_dep = dependency('sdbus-c++')
_desktop_curl_dep = dependency('libcurl')
_desktop_ical_dep = dependency('libical')
_desktop_secret_dep = dependency('libsecret-1', include_type: 'system')
_desktop_sodium_dep = dependency('libsodium')
_desktop_pipewire_dep = dependency('libpipewire-0.3', include_type: 'system')
_desktop_wireplumber_dep = dependency('wireplumber-0.5', include_type: 'system')
_desktop_sndfile_dep = dependency('sndfile')
_desktop_qalculate_dep = dependency('libqalculate')
_desktop_xml_dep = dependency('libxml-2.0', include_type: 'system')
_desktop_md4c_dep = dependency('md4c')

_desktop_include = include_directories('.')

# ── Wayland protocols for pollen-desktop ──────────────────────────────────────
_desktop_protocol_sources = []
desktop_protocol_headers = []

foreach _desktop_p : [
  ['ext-background-effect-v1',
    wayland_protocols_dir / 'staging/ext-background-effect/ext-background-effect-v1.xml'],
  ['ext-foreign-toplevel-list-v1',
    wayland_protocols_dir / 'staging/ext-foreign-toplevel-list/ext-foreign-toplevel-list-v1.xml'],
  ['ext-data-control-v1',
    wayland_protocols_dir / 'staging/ext-data-control/ext-data-control-v1.xml'],
  ['ext-idle-notify-v1',
    wayland_protocols_dir / 'staging/ext-idle-notify/ext-idle-notify-v1.xml'],
  ['ext-image-capture-source-v1',
    wayland_protocols_dir / 'staging/ext-image-capture-source/ext-image-capture-source-v1.xml'],
  ['ext-image-copy-capture-v1',
    wayland_protocols_dir / 'staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml'],
  ['idle-inhibit-unstable-v1',
    wayland_protocols_dir / 'unstable/idle-inhibit/idle-inhibit-unstable-v1.xml'],
  ['umbriel-screenshot-v1', files('protocols/umbriel-screenshot-v1.xml')],
  ['umbriel-toplevel-icon-v1', files('protocols/umbriel-toplevel-icon-v1.xml')],
  ['virtual-keyboard-unstable-v1', files('protocols/virtual-keyboard-unstable-v1.xml')],
  ['wlr-data-control-unstable-v1', files('protocols/wlr-data-control-unstable-v1.xml')],
  ['wlr-foreign-toplevel-management-unstable-v1', files('protocols/wlr-foreign-toplevel-management-unstable-v1.xml')],
  ['wlr-gamma-control-unstable-v1', files('protocols/wlr-gamma-control-unstable-v1.xml')],
  ['wlr-output-management-unstable-v1', files('protocols/wlr-output-management-unstable-v1.xml')],
  ['wlr-output-power-management-unstable-v1', files('protocols/wlr-output-power-management-unstable-v1.xml')],
  ['wlr-screencopy-unstable-v1', files('protocols/wlr-screencopy-unstable-v1.xml')],
]
  _desktop_h = custom_target('desktop-' + _desktop_p[0] + '-client-header',
    input: _desktop_p[1],
    output: _desktop_p[0] + '-client-protocol.h',
    command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
  )
  _desktop_c = custom_target('desktop-' + _desktop_p[0] + '-client-source',
    input: _desktop_p[1],
    output: _desktop_p[0] + '-client-protocol.c',
    command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
    depends: _desktop_h,
  )
  _desktop_protocol_sources += _desktop_c
  desktop_protocol_headers += _desktop_h
endforeach

# wlr-layer-shell: 'namespace' is a C++ keyword; rename it in the generated header only.
_desktop_wlr_ls_xml = files('protocols/wlr-layer-shell-unstable-v1.xml')
_desktop_wlr_ls_h = custom_target('desktop-wlr-layer-shell-unstable-v1-client-header',
  input: _desktop_wlr_ls_xml,
  output: 'wlr-layer-shell-unstable-v1-client-protocol.h',
  command: [
    'sh', '-c',
    '"$1" client-header "$2" "$3" && sed -i s/namespace/name_space/g "$3"',
    '_', wayland_scanner.full_path(), '@INPUT@', '@OUTPUT@',
  ],
)
_desktop_wlr_ls_c = custom_target('desktop-wlr-layer-shell-unstable-v1-client-source',
  input: _desktop_wlr_ls_xml,
  output: 'wlr-layer-shell-unstable-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
  depends: _desktop_wlr_ls_h,
)
_desktop_protocol_sources += _desktop_wlr_ls_c
desktop_protocol_headers += _desktop_wlr_ls_h

_desktop_theme_sources = files(
  'system/process.cpp',
  'theme/atomic_file.cpp',
  'theme/builtin_palettes.cpp',
  'theme/builtin_templates.cpp',
  'theme/color.cpp',
  'theme/contrast.cpp',
  'theme/custom_palettes.cpp',
  'theme/custom_schemes.cpp',
  'theme/firefox_theme/css.cpp',
  'theme/firefox_theme/firefox_theme.cpp',
  'theme/firefox_theme/manifest.cpp',
  'theme/firefox_theme/native_messaging.cpp',
  'theme/firefox_theme/settings.cpp',
  'theme/fixed_palette.cpp',
  'theme/fixed_palette_json.cpp',
  'theme/hook_runner.cpp',
  'theme/image_loader.cpp',
  'theme/json_output.cpp',
  'theme/kde_color_scheme.cpp',
  'theme/material/color_utils.cpp',
  'theme/material/dynamic_scheme.cpp',
  'theme/material/hct.cpp',
  'theme/material/quantize_wu.cpp',
  'theme/m3_schemes.cpp',
  'theme/palette_generator.cpp',
  'theme/palette_transform.cpp',
  'theme/scheme.cpp',
  'theme/template_engine.cpp',
)

_desktop_theme_lib = static_library('pollen-theme-core',
  _desktop_theme_sources,
  include_directories: _desktop_include,
  dependencies: [toolkit_dep, _desktop_toml_dep, _desktop_json_dep, _desktop_sdbus_dep],
  cpp_args: pollen_cpp_args,
)

pollen_theme_exe = executable('pollen-theme',
  'theme/main.cpp',
  include_directories: _desktop_include,
  link_with: _desktop_theme_lib,
  dependencies: [toolkit_dep, _desktop_toml_dep, _desktop_json_dep, _desktop_sdbus_dep],
  cpp_args: pollen_cpp_args,
  install: true,
  install_rpath: toolkit_install_dir,
  install_tag: 'pollen-desktop',
)

install_subdir('assets/templates',
  install_dir: get_option('datadir') / 'pollen-desktop' / 'assets',
  install_tag: 'pollen-desktop',
)
install_subdir('assets/firefox_theme',
  install_dir: get_option('datadir') / 'pollen-desktop' / 'assets',
  install_tag: 'pollen-desktop',
)

run_command('ln', '-sfnT', meson.current_source_dir() / 'assets', meson.current_build_dir() / 'assets', check: true)
_desktop_env = {'POLLEN_DESKTOP_APP_ASSETS_DIR': meson.current_source_dir() / 'assets'}
meson.add_devenv(_desktop_env)

_desktop_config_lib = static_library('pollen-desktop-config',
  files(
    'config/override_store.cpp',
    'ipc/server.cpp',
    'theme/atomic_file.cpp',
  ),
  include_directories: _desktop_include,
  dependencies: [pollen_desktop_ipc_dep, _desktop_toml_dep, _desktop_json_dep],
  cpp_args: pollen_cpp_args,
)

_desktop_umbriel_lib = static_library('pollen-desktop-umbriel',
  files(
    'umbriel/compositor_detect.cpp',
    'umbriel/compositor_event_subscriptions.cpp',
    'umbriel/compositor_runtime.cpp',
    'umbriel/umbriel_audio_provider.cpp',
    'umbriel/umbriel_event_handler.cpp',
    'umbriel/umbriel_keyboard_backend.cpp',
    'umbriel/umbriel_output_backend.cpp',
    'umbriel/umbriel_runtime.cpp',
    'umbriel/umbriel_workspace_backend.cpp',
    'umbriel/unix_socket.cpp',
  ),
  include_directories: _desktop_include,
  dependencies: [toolkit_dep, umbriel_ipc_dep, _desktop_json_dep],
  cpp_args: pollen_cpp_args,
)

_desktop_services_lib = static_library('pollen-desktop-services',
  files(
    'calendar/caldav_client.cpp',
    'calendar/caldav_discovery.cpp',
    'calendar/calendar_cache.cpp',
    'calendar/calendar_credential_store.cpp',
    'calendar/calendar_discovery_state.cpp',
    'calendar/calendar_reminder_monitor.cpp',
    'calendar/calendar_reminders.cpp',
    'calendar/calendar_service.cpp',
    'calendar/event_link.cpp',
    'calendar/event_merge.cpp',
    'calendar/google_client.cpp',
    'calendar/google_oauth.cpp',
    'calendar/ical_parser.cpp',
    'calendar/sync_failure.cpp',
    'calendar/vdir_reader.cpp',
    'dbus/accounts/accounts_service.cpp',
    'dbus/bluetooth/bluetooth_agent.cpp',
    'dbus/bluetooth/bluetooth_service.cpp',
    'dbus/bluetooth/bluetooth_uuid_names.cpp',
    'dbus/idle/screensaver_service.cpp',
    'dbus/logind/logind_service.cpp',
    'dbus/modem/modem_manager_service.cpp',
    'dbus/power/power_profiles_service.cpp',
    'dbus/secret/secret_collection_probe.cpp',
    'dbus/session_bus.cpp',
    'dbus/system_bus.cpp',
    'dbus/upower/upower_charge_limit_support.cpp',
    'dbus/upower/upower_service.cpp',
    'debug/debug_service.cpp',
    'hooks/battery_hook_state.cpp',
    'hooks/hook_manager.cpp',
    'ipc/ipc_client.cpp',
    'ipc/ipc_service.cpp',
    'ipc/pixel_stream_client.cpp',
    'ipc/pixel_stream_service.cpp',
    'net/http_client.cpp',
    'net/uri.cpp',
    'net/url_open.cpp',
    'security/encrypted_file_store.cpp',
    'security/secret_store.cpp',
    'security/secure_buffer.cpp',
    'security/storage_key_provider.cpp',
    'time/time_format.cpp',
    'time/time_service.cpp',
    'cli/completions.cpp',
    'cli/help.cpp',
    'cli/parse.cpp',
  ),
  include_directories: _desktop_include,
  dependencies: [
    toolkit_dep,
    _desktop_toml_dep,
    _desktop_json_dep,
    _desktop_sdbus_dep,
    _desktop_curl_dep,
    _desktop_ical_dep,
    _desktop_secret_dep,
    _desktop_sodium_dep,
    _desktop_xml_dep,
  ],
  cpp_args: pollen_cpp_args + ['-DPOLLEN_VERSION="' + meson.project_version() + '"'],
)

_desktop_media_system_lib = static_library('pollen-desktop-media-system',
  files(
    'dbus/mpris/mpris_art.cpp',
    'dbus/mpris/mpris_service.cpp',
    'dbus/network/external_ip_service.cpp',
    'dbus/network/inetwork_service.cpp',
    'dbus/network/iwd_diagnostics.cpp',
    'dbus/network/iwd_secret_agent.cpp',
    'dbus/network/iwd_service.cpp',
    'dbus/network/network_display.cpp',
    'dbus/network/network_manager_service.cpp',
    'dbus/network/network_secret_agent.cpp',
    'dbus/network/network_secret_keyring.cpp',
    'dbus/network/vpn_auth_dialog.cpp',
    'dbus/network/wpa_supplicant_service.cpp',
    'dbus/notification/notification_poll_source.cpp',
    'dbus/notification/notification_service.cpp',
    'dbus/tray/fcitx_status.cpp',
    'dbus/tray/tray_service.cpp',
    'notification/notification_display_name.cpp',
    'notification/notification_filter.cpp',
    'notification/notification_history_store.cpp',
    'notification/notification_image.cpp',
    'notification/notification_manager.cpp',
    'pipewire/audio_glyphs.cpp',
    'pipewire/audio_media_class.cpp',
    'pipewire/audio_route_selection.cpp',
    'pipewire/pipewire_error.cpp',
    'pipewire/pipewire_service.cpp',
    'pipewire/pipewire_spectrum.cpp',
    'pipewire/privacy_capture_classification.cpp',
    'pipewire/privacy_filter.cpp',
    'pipewire/sound_player.cpp',
    'pipewire/wireplumber_mixer.cpp',
    'system/app_identity.cpp',
    'system/battery_warning_monitor.cpp',
    'system/brightness_service.cpp',
    'system/cpu_freq.cpp',
    'system/cpu_stat.cpp',
    'system/cpu_temp_sensor.cpp',
    'system/day_night_schedule.cpp',
    'system/dependency_service.cpp',
    'system/desktop_entry.cpp',
    'system/desktop_entry_launch.cpp',
    'system/directory_scanner.cpp',
    'system/disk_mounts.cpp',
    'system/distro_info.cpp',
    'system/easyeffects_service.cpp',
    'system/format_units.cpp',
    'system/freedesktop_key_file.cpp',
    'system/gamma_service.cpp',
    'system/hardware_info.cpp',
    'system/icon_resolver.cpp',
    'system/icon_theme_poll_source.cpp',
    'system/intel_gpu.cpp',
    'system/internal_app_metadata.cpp',
    'system/keyboard_backlight_service.cpp',
    'system/location_service.cpp',
    'system/lock_keys_service.cpp',
    'system/rfkill_helper.cpp',
    'system/screen_time_service.cpp',
    'system/system_monitor_service.cpp',
    'system/telemetry_service.cpp',
    'system/terminal_launch.cpp',
    'system/v4l2_camera.cpp',
    'system/weather_service.cpp',
  ),
  desktop_protocol_headers,
  include_directories: _desktop_include,
  dependencies: [
    toolkit_dep,
    umbriel_ipc_dep,
    _desktop_toml_dep,
    _desktop_json_dep,
    _desktop_sdbus_dep,
    _desktop_curl_dep,
    _desktop_pipewire_dep,
    _desktop_wireplumber_dep,
    _desktop_sndfile_dep,
    _desktop_secret_dep,
    _desktop_sodium_dep,
    _desktop_xml_dep,
  ],
  cpp_args: pollen_cpp_args + ['-DPOLLEN_VERSION="' + meson.project_version() + '"'],
)

if build_tests
  test('desktop-theme',
    executable('desktop-theme-test', 'tests/theme_test.cpp',
      include_directories: include_directories('.', '../toolkit/tests'),
      link_with: _desktop_theme_lib,
      dependencies: [toolkit_dep, _desktop_toml_dep, _desktop_json_dep, _desktop_sdbus_dep],
      cpp_args: pollen_cpp_args,
      override_options: ['b_ndebug=false'],
      build_by_default: false,
    ),
    env: toolkit_env + _desktop_env,
  )
  test('desktop-ipc-config',
    executable('desktop-ipc-config-test', 'tests/ipc_config_test.cpp',
      include_directories: _desktop_include,
      link_with: _desktop_config_lib,
      dependencies: [pollen_desktop_ipc_dep, _desktop_toml_dep, _desktop_json_dep],
      cpp_args: pollen_cpp_args,
      override_options: ['b_ndebug=false'],
      build_by_default: false,
    ),
  )
endif
