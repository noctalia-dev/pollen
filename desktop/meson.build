# pollen-desktop: desktop UI and pollen-theme run-once generator.

_desktop_toml_dep = dependency('tomlplusplus')
_desktop_json_dep = dependency('nlohmann_json')
_desktop_sdbus_dep = dependency('sdbus-c++', version: '>=2.0')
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
_desktop_webp_dep = dependency('libwebp')

# jemalloc keeps the long-running desktop's heap compact; it is only supported on glibc.
_desktop_jemalloc_dep = dependency('', required: false)
if cpp.get_define('__GLIBC__', prefix: '#include <features.h>') != ''
  _desktop_jemalloc_dep = dependency('jemalloc', required: get_option('jemalloc'))
elif get_option('jemalloc').enabled()
  error('jemalloc requires glibc')
endif

_desktop_include = include_directories('.', '../protocols')

# ── Wayland protocols for pollen-desktop ──────────────────────────────────────
_desktop_protocol_sources = []
desktop_protocol_headers = []

foreach _desktop_p : [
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
  ['ext-workspace-v1',
    wayland_protocols_dir / 'staging/ext-workspace/ext-workspace-v1.xml'],
  ['idle-inhibit-unstable-v1',
    wayland_protocols_dir / 'unstable/idle-inhibit/idle-inhibit-unstable-v1.xml'],
  ['umbriel-screen-capture-v1', files('protocols/umbriel-screen-capture-v1.xml')],
  ['umbriel-toplevel-icon-v1', files('protocols/umbriel-toplevel-icon-v1.xml')],
  ['virtual-keyboard-unstable-v1', files('protocols/virtual-keyboard-unstable-v1.xml')],
  ['wlr-data-control-unstable-v1', files('protocols/wlr-data-control-unstable-v1.xml')],
  ['wlr-foreign-toplevel-management-unstable-v1', files('protocols/wlr-foreign-toplevel-management-unstable-v1.xml')],
  ['wlr-gamma-control-unstable-v1', files('protocols/wlr-gamma-control-unstable-v1.xml')],
  ['wlr-output-management-unstable-v1', files('protocols/wlr-output-management-unstable-v1.xml')],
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

_desktop_process_lib = static_library('pollen-desktop-process',
  'system/process/process.cpp',
  'system/process/process_discovery.cpp',
  'system/process/process_systemd.cpp',
  include_directories: _desktop_include,
  dependencies: [toolkit_dep, _desktop_sdbus_dep],
  cpp_args: pollen_cpp_args,
)

subdir('theme')

_desktop_cli = static_library('pollen-desktop-cli',
  'cli/completions.cpp', 'cli/help.cpp', 'cli/parse.cpp',
  include_directories: _desktop_include,
  cpp_args: pollen_cpp_args,
)

# Keep the helper beside pollen-desktop in the build tree as well as at installation.
pollen_theme_exe = executable('pollen-theme',
  'theme/generator/main.cpp',
  include_directories: _desktop_include,
  link_with: [_theme_generator_lib, _desktop_cli],
  dependencies: [toolkit_dep, _desktop_toml_dep, _desktop_json_dep, _desktop_sdbus_dep],
  cpp_args: pollen_cpp_args,
  install: true,
  install_rpath: toolkit_install_dir,
  install_tag: 'pollen-desktop',
)

pollen_msg_exe = executable('pollen-msg',
  'msg/main.cpp',
  'msg/dmenu.cpp',
  'launcher/dmenu_socket_path.cpp',
  link_with: _desktop_cli,
  include_directories: _desktop_include,
  dependencies: [toolkit_dep.partial_dependency(includes: true), pollen_desktop_ipc_dep],
  cpp_args: pollen_cpp_args,
  install: true,
  install_tag: 'pollen-desktop',
)

subdir('cli/completions')

install_subdir('assets/templates',
  install_dir: get_option('datadir') / 'pollen-desktop' / 'assets',
  install_tag: 'pollen-desktop',
)
install_subdir('assets/translations',
  install_dir: get_option('datadir') / 'pollen-desktop' / 'assets',
  install_tag: 'pollen-desktop',
)
install_data('assets/unicode.json', 'assets/emoji.json',
  install_dir: get_option('datadir') / 'pollen-desktop' / 'assets',
  install_tag: 'pollen-desktop',
)

run_command('ln', '-sfnT', meson.current_source_dir() / 'assets', meson.current_build_dir() / 'assets', check: true)
_desktop_env = {'POLLEN_DESKTOP_APP_ASSETS_DIR': meson.current_source_dir() / 'assets'}
meson.add_devenv(_desktop_env)

_desktop_config_lib = static_library('pollen-desktop-config',
  files(
    'ipc/server.cpp',
    'config/atomic_file.cpp',
  ),
  include_directories: _desktop_include,
  dependencies: [pollen_desktop_ipc_dep, _desktop_toml_dep, _desktop_json_dep],
  cpp_args: pollen_cpp_args,
)

_desktop_umbriel_lib = static_library('pollen-desktop-umbriel',
  files(
    'umbriel/compositor_event_subscriptions.cpp',
    'umbriel/compositor_platform.cpp',
    'umbriel/ext_workspace_backend.cpp',
    'umbriel/umbriel_audio_provider.cpp',
    'umbriel/umbriel_event_handler.cpp',
    'umbriel/umbriel_keyboard_backend.cpp',
    'umbriel/umbriel_output_backend.cpp',
    'umbriel/umbriel_runtime.cpp',
    'umbriel/umbriel_workspace_backend.cpp',
    'umbriel/unix_socket.cpp',
  ),
  desktop_protocol_headers,
  include_directories: _desktop_include,
  dependencies: [toolkit_dep, umbriel_ipc_dep, _desktop_json_dep],
  cpp_args: pollen_cpp_args,
)

_desktop_services_lib = static_library('pollen-desktop-services',
  files(
    'calendar/account_manager.cpp',
    'calendar/caldav_client.cpp',
    'calendar/caldav_discovery.cpp',
    'calendar/calendar_cache.cpp',
    'calendar/calendar_credential_store.cpp',
    'calendar/calendar_discovery_state.cpp',
    'calendar/calendar_reminder_monitor.cpp',
    'calendar/calendar_reminders.cpp',
    'calendar/calendar_service.cpp',
    'calendar/event_cache_store.cpp',
    'calendar/event_link.cpp',
    'calendar/event_merge.cpp',
    'calendar/google_accounts.cpp',
    'calendar/google_client.cpp',
    'calendar/google_oauth.cpp',
    'calendar/ical_fetch.cpp',
    'calendar/ical_parser.cpp',
    'calendar/sync_failure.cpp',
    'calendar/vdir_reader.cpp',
    'calendar/vdir_worker.cpp',
    'dbus/accounts/accounts_service.cpp',
    'dbus/bluetooth/bluetooth_agent.cpp',
    'dbus/bluetooth/bluetooth_props.cpp',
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
    'hooks/battery_hook_state.cpp',
    'hooks/hook_manager.cpp',
    'ipc/ipc_service.cpp',
    'ipc/pixel_stream_client.cpp',
    'ipc/pixel_stream_service.cpp',
    'net/http_client.cpp',
    'net/url_open.cpp',
    'recording/recorder_ipc.cpp',
    'recording/recorder_service.cpp',
    'security/encrypted_file_store.cpp',
    'security/secret_store.cpp',
    'security/secure_buffer.cpp',
    'security/storage_key_provider.cpp',
    'time/time_format.cpp',
    'time/time_service.cpp',
  ),
  link_with: _desktop_cli,
  include_directories: _desktop_include,
  dependencies: [
    toolkit_dep,
    pollen_desktop_ipc_dep,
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
    'dbus/mpris/mpris_active_policy.cpp',
    'dbus/mpris/mpris_discovery.cpp',
    'dbus/mpris/mpris_ipc.cpp',
    'dbus/mpris/mpris_metadata.cpp',
    'dbus/mpris/mpris_position.cpp',
    'dbus/mpris/mpris_service.cpp',
    'dbus/mpris/mpris_snapshot.cpp',
    'dbus/network/external_ip_service.cpp',
    'dbus/network/inetwork_service.cpp',
    'dbus/network/iwd_diagnostics.cpp',
    'dbus/network/iwd_secret_agent.cpp',
    'dbus/network/iwd_service.cpp',
    'dbus/network/network_display.cpp',
    'dbus/network/network_manager_service.cpp',
    'dbus/network/nm_active_connections.cpp',
    'dbus/network/nm_ap_activator.cpp',
    'dbus/network/nm_primary_link.cpp',
    'dbus/network/nm_profile.cpp',
    'dbus/network/nm_portal.cpp',
    'dbus/network/nm_saved_connections.cpp',
    'dbus/network/nm_wifi_scanner.cpp',
    'dbus/network/network_secret_agent.cpp',
    'dbus/network/network_secret_keyring.cpp',
    'dbus/network/vpn_auth_dialog.cpp',
    'dbus/network/wpa_supplicant_service.cpp',
    'dbus/notification/notification_poll_source.cpp',
    'dbus/notification/notification_service.cpp',
    'dbus/tray/fcitx_status.cpp',
    'dbus/tray/tray_dbusmenu.cpp',
    'dbus/tray/tray_item_properties.cpp',
    'dbus/tray/tray_menus.cpp',
    'dbus/tray/tray_path_resolver.cpp',
    'dbus/tray/tray_service.cpp',
    'dbus/tray/tray_watcher.cpp',
    'notification/notification_display_name.cpp',
    'notification/notification_filter.cpp',
    'notification/notification_history_store.cpp',
    'notification/notification_image.cpp',
    'notification/notification_manager.cpp',
    'pipewire/audio_glyphs.cpp',
    'pipewire/audio_media_class.cpp',
    'pipewire/audio_route_selection.cpp',
    'pipewire/pipewire_error.cpp',
    'pipewire/pipewire_graph.cpp',
    'pipewire/pipewire_ipc.cpp',
    'pipewire/pipewire_props.cpp',
    'pipewire/pipewire_service.cpp',
    'pipewire/pipewire_state.cpp',
    'pipewire/pipewire_spectrum.cpp',
    'pipewire/privacy_capture_classification.cpp',
    'pipewire/privacy_filter.cpp',
    'pipewire/sound_player.cpp',
    'pipewire/wireplumber_mixer.cpp',
    'system/battery_warning_monitor.cpp',
    'system/brightness/backlight_sysfs.cpp',
    'system/brightness/brightness_ipc.cpp',
    'system/brightness/brightness_policy.cpp',
    'system/brightness/brightness_scheduler.cpp',
    'system/brightness/ddc_client.cpp',
    'system/brightness/ddc_worker.cpp',
    'system/brightness/logind_backlight.cpp',
    'system/brightness/brightness_service.cpp',
    'system/cpu_freq.cpp',
    'system/cpu_stat.cpp',
    'system/cpu_temp_sensor.cpp',
    'system/day_night_schedule.cpp',
    'system/dependency_service.cpp',
    'system/desktop_entry_launch.cpp',
    'system/directory_scanner.cpp',
    'system/disk_mounts.cpp',
    'system/distro_info.cpp',
    'system/easyeffects_service.cpp',
    'system/format_units.cpp',
    'system/gamma_service.cpp',
    'system/hardware_info.cpp',
    'system/intel_gpu.cpp',
    'system/keyboard_backlight_service.cpp',
    'system/location_service.cpp',
    'system/lock_keys_service.cpp',
    'system/rfkill_helper.cpp',
    'system/sysmon/gpu_readers.cpp',
    'system/sysmon/hwmon_probes.cpp',
    'system/sysmon/proc_readers.cpp',
    'system/system_monitor_service.cpp',
    'system/terminal_launch.cpp',
    'system/v4l2_camera.cpp',
    'system/weather_service.cpp',
  ),
  desktop_protocol_headers,
  include_directories: _desktop_include,
  dependencies: [
    pollen_desktop_ipc_dep,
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

_desktop_capture_idle_launcher_lib = static_library('pollen-desktop-capture-idle-launcher',
  files(
    'screenshot/annotate/backdrop_preview.cpp',
    'screenshot/annotate/background.cpp',
    'screenshot/annotate/blur.cpp',
    'screenshot/annotate/canvas_layers.cpp',
    'screenshot/annotate/document.cpp',
    'screenshot/annotate/editor.cpp',
    'screenshot/annotate/export.cpp',
    'screenshot/annotate/geometry.cpp',
    'screenshot/annotate/gesture.cpp',
    'screenshot/annotate/keymap.cpp',
    'screenshot/annotate/output_surface.cpp',
    'screenshot/annotate/paint.cpp',
    'screenshot/annotate/panels/backdrop_panel.cpp',
    'screenshot/annotate/panels/capture_panel.cpp',
    'screenshot/annotate/panels/panel_frame.cpp',
    'screenshot/annotate/panels/stroke_panel.cpp',
    'screenshot/annotate/panels/zoom_panel.cpp',
    'screenshot/annotate/text_edit.cpp',
    'screenshot/annotate/text_layout.cpp',
    'screenshot/annotate/tool_settings.cpp',
    'screenshot/annotate/toolbar.cpp',
    'screenshot/annotate/toolbar_placement.cpp',
    'screenshot/annotate/tools.cpp',
    'screenshot/backdrop.cpp',
    'screenshot/captured_image.cpp',
    'screenshot/color_pick.cpp',
    'screenshot/delivery.cpp',
    'screenshot/editor_delivery.cpp',
    'screenshot/export_gate.cpp',
    'screenshot/file_naming.cpp',
    'screenshot/options.cpp',
    'screenshot/output_selector.cpp',
    'screenshot/remembered_state.cpp',
    'screenshot/screen_capture_client.cpp',
    'screenshot/screenshot_ipc.cpp',
    'screenshot/screenshot_service.cpp',
    'idle/idle_grace_overlay.cpp',
    'idle/idle_inhibitor.cpp',
    'idle/idle_manager.cpp',
    'idle/plugin_idle_watches.cpp',
    'launcher/app_provider.cpp',
    'launcher/dmenu_ipc.cpp',
    'launcher/list_provider.cpp',
    'launcher/dmenu_socket_path.cpp',
    'launcher/dmenu_stdin_provider.cpp',
    'launcher/emoji_provider.cpp',
    'launcher/fuzzy_match.cpp',
    'launcher/math_provider.cpp',
    'launcher/panel_catalog.cpp',
    'launcher/panel_provider.cpp',
    'launcher/plugin_launcher_provider.cpp',
    'launcher/session_provider.cpp',
    'launcher/usage_tracker.cpp',
    'launcher/wallpaper_provider.cpp',
    'launcher/window_provider.cpp',
  ),
  desktop_protocol_headers,
  include_directories: _desktop_include,
  dependencies: [
    toolkit_dep,
    umbriel_ipc_dep,
    _desktop_toml_dep,
    _desktop_json_dep,
    _desktop_sdbus_dep,
    _desktop_pipewire_dep,
    _desktop_xml_dep,
    _desktop_md4c_dep,
  ],
  cpp_args: pollen_cpp_args + ['-DPOLLEN_VERSION="' + meson.project_version() + '"'],
)

_desktop_scripting_lib = static_library('pollen-desktop-scripting',
  files(
    'scripting/luau_host.cpp',
    'scripting/plugin_bindings.cpp',
    'scripting/plugin_catalog.cpp',
    'scripting/plugin_file_cache.cpp',
    'scripting/plugin_git.cpp',
    'scripting/plugin_i18n.cpp',
    'scripting/plugin_ipc.cpp',
    'scripting/plugin_layer_config.cpp',
    'scripting/plugin_manager.cpp',
    'scripting/plugin_manifest.cpp',
    'scripting/plugin_panel_shell.cpp',
    'scripting/plugin_recommendations.cpp',
    'scripting/plugin_registry.cpp',
    'scripting/plugin_script_watcher.cpp',
    'scripting/plugin_service_host.cpp',
    'scripting/plugin_source_locks.cpp',
    'scripting/plugin_source_paths.cpp',
    'scripting/plugin_state_store.cpp',
    'scripting/script_io_pool.cpp',
    'scripting/script_runtime.cpp',
    'scripting/script_worker_pool.cpp',
    'scripting/ui/pixel_stream_view.cpp',
    'scripting/ui/ui_tree_reconciler.cpp',
  ),
  desktop_protocol_headers,
  include_directories: _desktop_include,
  dependencies: [
    toolkit_dep,
    luau_dep,
    umbriel_ipc_dep,
    _desktop_toml_dep,
    _desktop_json_dep,
    _desktop_sdbus_dep,
    _desktop_curl_dep,
    _desktop_pipewire_dep,
    _desktop_xml_dep,
    _desktop_md4c_dep,
  ],
  cpp_args: pollen_cpp_args + ['-DPOLLEN_VERSION="' + meson.project_version() + '"'],
)

_desktop_config_schema_lib = static_library('pollen-desktop-config-schema',
  files(
    'config/config_compare.cpp',
    'config/config_export.cpp',
    'config/config_merge.cpp',
    'config/config_origins.cpp',
    'config/config_overrides.cpp',
    'config/config_parse.cpp',
    'config/config_service.cpp',
    'config/config_types.cpp',
    'config/config_validate.cpp',
    'config/config_watcher.cpp',
    'config/output_config_resolve.cpp',
    'config/toml_json.cpp',
    'config/override_table.cpp',
    'config/schema/config_schema.cpp',
    'config/schema/config_schema_bar.cpp',
    'config/schema/config_schema_control_center.cpp',
    'config/schema/config_schema_desktop.cpp',
    'config/schema/config_schema_notifications.cpp',
    'config/schema/config_schema_plugins.cpp',
    'config/schema/config_schema_shell.cpp',
    'config/schema/config_schema_system.cpp',
    'config/schema/config_schema_theme.cpp',
    'config/schema/config_sections.cpp',
    'config/state_store.cpp',
    'config/wallpaper_state.cpp',
    'config/widget_config.cpp',
    'config/plugin_widget_settings.cpp',
    'config/widget_setting_overrides.cpp',
    'config/widget_settings_registry.cpp',
  ),
  include_directories: _desktop_include,
  dependencies: [toolkit_dep, pollen_desktop_ipc_dep, _desktop_toml_dep, _desktop_json_dep, _desktop_sdbus_dep],
  cpp_args: pollen_cpp_args + ['-DPOLLEN_VERSION="' + meson.project_version() + '"'],
)

subdir('shell')

# The calculator's libqalculate side, loaded by MathProvider only while the launcher calculates (launcher/calc_engine.h).
# It installs in the desktop's own private directory: the toolkit's may belong to a separately installed package.
_desktop_module_dir = get_option('prefix') / get_option('libdir') / 'pollen-desktop'
_desktop_calc_module = shared_module('pollen-calc',
  'launcher/calc_engine.cpp',
  include_directories: _desktop_include,
  dependencies: _desktop_qalculate_dep,
  cpp_args: pollen_cpp_args,
  install: true,
  install_dir: _desktop_module_dir,
  install_tag: 'pollen-desktop',
)

_desktop_git = find_program('git', required: false)
if _desktop_git.found()
  _desktop_revision = vcs_tag(
    input: 'app/git_revision.h.in',
    output: 'pollen_git_revision.h',
    command: [_desktop_git, 'describe', '--tags', '--always', '--dirty=-dirty', '--abbrev=12'],
    fallback: 'unknown',
  )
else
  _desktop_revision = configure_file(
    input: 'app/git_revision.h.in',
    output: 'pollen_git_revision.h',
    configuration: {'VCS_TAG': 'unknown'},
  )
endif

pollen_desktop_exe = executable('pollen-desktop',
  _desktop_revision,
  files(
    'main.cpp',
    'cli/desktop.cpp',
    'app/application.cpp',
    'app/application_events.cpp',
    'app/application_ipc.cpp',
    'app/application_plugins.cpp',
    'app/application_poll_sources.cpp',
    'app/application_services.cpp',
    'app/application_ui.cpp',
    'app/build_info.cpp',
    'app/main_loop.cpp',
    'app/shell_library.cpp',
    'app/single_instance_lock.cpp',
    'app/xdg_paths.cpp',
    'app/settings_launcher.cpp',
  ),
  desktop_protocol_headers,
  _desktop_protocol_sources,
  include_directories: _desktop_include,
  link_with: [
    _desktop_cli,
    _desktop_shell_lib,
    _desktop_scripting_lib,
    _desktop_capture_idle_launcher_lib,
    _desktop_media_system_lib,
    _desktop_services_lib,
    _desktop_config_schema_lib,
    _desktop_config_lib,
    _desktop_umbriel_lib,
    _desktop_theme_service_lib,
  ],
  dependencies: [
    toolkit_dep,
    luau_dep,
    umbriel_ipc_dep,
    pollen_desktop_ipc_dep,
    _desktop_toml_dep,
    _desktop_json_dep,
    _desktop_sdbus_dep,
    _desktop_curl_dep,
    _desktop_ical_dep,
    _desktop_pipewire_dep,
    _desktop_wireplumber_dep,
    _desktop_sndfile_dep,
    _desktop_secret_dep,
    _desktop_sodium_dep,
    _desktop_xml_dep,
    _desktop_md4c_dep,
    _desktop_webp_dep,
    _desktop_jemalloc_dep,
  ],
  cpp_args: pollen_cpp_args + ['-DPOLLEN_VERSION="' + meson.project_version() + '"']
    + (_desktop_jemalloc_dep.found() ? ['-DPOLLEN_USE_JEMALLOC=1'] : []),
  # libpollen-calc.so is dlopen()ed, not linked: build it with the program and find it through the run path.
  link_depends: [pollen_theme_exe, _desktop_calc_module],
  build_rpath: '$ORIGIN',
  install: true,
  install_rpath: toolkit_install_dir + ':' + _desktop_module_dir,
  install_tag: 'pollen-desktop',
)

if build_tests
  recorder_host = executable('desktop-recorder-host',
    'tests/recorder_host.cpp',
    include_directories: [_desktop_include, include_directories('../toolkit/tests')],
    link_with: [_desktop_services_lib, _desktop_process_lib, _desktop_config_lib, _desktop_config_schema_lib],
    dependencies: [toolkit_dep, pollen_desktop_ipc_dep, _desktop_json_dep, _desktop_toml_dep],
    cpp_args: pollen_cpp_args,
    build_by_default: false,
  )
  test('desktop-recorder', find_program('python3'),
    args: [files('tests/recorder_test.py'), recorder_host, pollen_msg_exe],
    suite: 'desktop',
  )
  test('desktop-config-cli', find_program('python3'),
    args: [files('tests/config_cli_test.py'), pollen_desktop_exe],
    suite: 'desktop',
  )
  test('desktop-theme',
    executable('desktop-theme-test', 'tests/theme_test.cpp',
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      link_with: _theme_generator_lib,
      dependencies: [toolkit_dep, _desktop_toml_dep, _desktop_json_dep, _desktop_sdbus_dep],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: toolkit_env + _desktop_env,
  )
  _network_test = executable('desktop-network-profile-test', 'tests/network_profile_test.cpp',
    include_directories: [_desktop_include, include_directories('../toolkit/tests')],
    link_with: [_desktop_media_system_lib, _desktop_services_lib],
    dependencies: [toolkit_dep, _desktop_sdbus_dep, _desktop_curl_dep, pollen_desktop_ipc_dep],
    cpp_args: pollen_cpp_args,
    build_by_default: false,
  )
  test('desktop-network-profile', _network_test, suite: 'desktop', env: _desktop_env)
  if find_program('dbus-daemon', required: false).found()
    test('desktop-network-saved', _network_test, args: ['--private-bus'], suite: 'desktop', env: _desktop_env)
  endif
  test('desktop-terminal',
    executable('desktop-terminal-test', 'tests/terminal_test.cpp',
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      link_with: [_desktop_media_system_lib, _desktop_process_lib],
      dependencies: [toolkit_dep, _desktop_sdbus_dep],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )
  test('desktop-notification-history',
    executable('desktop-notification-history-test', 'tests/notification_history_test.cpp',
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      link_with: [_desktop_media_system_lib, _desktop_services_lib, _desktop_config_lib],
      dependencies: [toolkit_dep, _desktop_webp_dep],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )
  test('desktop-dock',
    executable('desktop-dock-test',
      'tests/dock_test.cpp',
      'shell/bar/widgets/dock/model.cpp',
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      dependencies: [toolkit_dep],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )

  test('desktop-panel-placement',
    executable('desktop-panel-placement-test',
      'tests/panel_placement_test.cpp',
      'shell/panel/panel_placement.cpp',
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      link_with: [_desktop_config_lib, _desktop_config_schema_lib],
      dependencies: [toolkit_dep, _desktop_toml_dep],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )

  test('desktop-dock-geometry',
    executable('desktop-dock-geometry-test',
      'tests/dock_geometry_test.cpp',
      'shell/bar/widgets/dock/geometry.cpp',
      'shell/bar/widgets/dock/pin_drag.cpp',
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      dependencies: [toolkit_dep, _desktop_toml_dep, _desktop_sdbus_dep],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )

  test('desktop-ipc-config',
    executable('desktop-ipc-config-test',
      files(
        'tests/ipc_config_test.cpp',
        'tests/calendar_accounts_test.cpp',
        'tests/home_controls_test.cpp',
        'app/build_info.cpp',
        'app/xdg_paths.cpp',
      ),
      _desktop_revision,
      desktop_protocol_headers,
      _desktop_protocol_sources,
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      link_with: [
        _desktop_shell_lib,
        _desktop_scripting_lib,
        _desktop_capture_idle_launcher_lib,
        _desktop_media_system_lib,
        _desktop_services_lib,
        _desktop_config_schema_lib,
        _desktop_config_lib,
        _desktop_umbriel_lib,
        _desktop_theme_service_lib,
      ],
      dependencies: [
        toolkit_dep,
        luau_dep,
        umbriel_ipc_dep,
        pollen_desktop_ipc_dep,
        _desktop_toml_dep,
        _desktop_json_dep,
        _desktop_sdbus_dep,
        _desktop_curl_dep,
        _desktop_ical_dep,
        _desktop_pipewire_dep,
        _desktop_wireplumber_dep,
        _desktop_sndfile_dep,
        _desktop_secret_dep,
        _desktop_sodium_dep,
        _desktop_xml_dep,
        _desktop_md4c_dep,
        _desktop_webp_dep,
      ],
      cpp_args: pollen_cpp_args + ['-DPOLLEN_VERSION="' + meson.project_version() + '"'],
      build_by_default: false,
    ),
    args: [pollen_msg_exe] + (build_settings ? [_settings_schema_client] : []),
    suite: build_settings ? ['desktop', 'integration'] : ['desktop'],
    env: _desktop_env,
  )

  test(
    'desktop-moon-phase',
    executable(
      'desktop-moon-phase-test',
      'tests/moon_phase_test.cpp',
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )

  test(
    'desktop-brightness-scheduler',
    executable(
      'desktop-brightness-scheduler-test',
      files(
        'tests/brightness_scheduler_test.cpp',
        'system/brightness/brightness_scheduler.cpp',
        'system/day_night_schedule.cpp',
      ),
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      dependencies: [toolkit_dep, _desktop_toml_dep],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )

  test(
    'desktop-tray-decode',
    executable(
      'desktop-tray-decode-test',
      files(
        'tests/tray_decode_test.cpp',
        'dbus/tray/tray_dbusmenu.cpp',
        'dbus/tray/tray_item_properties.cpp',
        'dbus/tray/tray_path_resolver.cpp',
        'dbus/session_bus.cpp',
      ),
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      dependencies: [toolkit_dep, _desktop_sdbus_dep],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )

  test(
    'desktop-privacy-classification',
    executable(
      'desktop-privacy-classification-test',
      files('tests/privacy_capture_classification_test.cpp', 'pipewire/privacy_capture_classification.cpp'),
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      dependencies: [toolkit_dep, _desktop_pipewire_dep],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )

  test(
    'desktop-pipewire-state',
    executable(
      'desktop-pipewire-state-test',
      files(
        'tests/pipewire_state_test.cpp',
        'pipewire/pipewire_state.cpp',
        'pipewire/pipewire_props.cpp',
        'pipewire/audio_route_selection.cpp',
        'pipewire/privacy_capture_classification.cpp',
        'system/v4l2_camera.cpp',
      ),
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      dependencies: [toolkit_dep, _desktop_pipewire_dep],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )

  test(
    'desktop-export-gate',
    executable(
      'desktop-export-gate-test',
      files('tests/export_gate_test.cpp', 'screenshot/export_gate.cpp'),
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )

  test(
    'desktop-annotation-keymap',
    executable(
      'desktop-annotation-keymap-test',
      files('tests/annotation_keymap_test.cpp', 'screenshot/annotate/keymap.cpp'),
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      dependencies: [toolkit_dep],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )

  test(
    'desktop-mpris-position',
    executable(
      'desktop-mpris-position-test',
      files('tests/mpris_position_test.cpp', 'dbus/mpris/mpris_position.cpp', 'dbus/mpris/mpris_snapshot.cpp', 'dbus/mpris/mpris_metadata.cpp'),
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      dependencies: [toolkit_dep, _desktop_sdbus_dep],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )

  test(
    'desktop-override-table',
    executable(
      'desktop-override-table-test',
      files('tests/override_table_test.cpp'),
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      link_with: [_desktop_config_lib, _desktop_config_schema_lib],
      dependencies: [toolkit_dep, _desktop_toml_dep],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )

  test(
    'desktop-wallpaper-state',
    executable(
      'desktop-wallpaper-state-test',
      files(
        'tests/wallpaper_state_test.cpp',
        'config/wallpaper_state.cpp',
      ),
      include_directories: [_desktop_include, include_directories('../toolkit/tests')],
      dependencies: [toolkit_dep, _desktop_toml_dep],
      cpp_args: pollen_cpp_args,
      build_by_default: false,
    ),
    suite: 'desktop',
    env: _desktop_env,
  )
endif
