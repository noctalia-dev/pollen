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

_desktop_cpp_args = pollen_cpp_args + ['-DPOLLEN_VERSION="' + meson.project_version() + '"']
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
  ['idle-inhibit-unstable-v1',
    wayland_protocols_dir / 'unstable/idle-inhibit/idle-inhibit-unstable-v1.xml'],
  ['umbriel-capture-scale-v1', files('protocols/umbriel-capture-scale-v1.xml')],
  ['umbriel-overview-search-v1', files('../protocols/wayland/umbriel-overview-search-v1.xml')],
  ['umbriel-screen-capture-v1', files('protocols/umbriel-screen-capture-v1.xml')],
  ['umbriel-toplevel-icon-v1', files('protocols/umbriel-toplevel-icon-v1.xml')],
  ['virtual-keyboard-unstable-v1', files('protocols/virtual-keyboard-unstable-v1.xml')],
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

_desktop_gio_unix_dep = dependency('gio-unix-2.0', include_type: 'system')
_desktop_process_lib = static_library('pollen-desktop-process',
  'system/process/gio_launch.cpp',
  'system/process/process.cpp',
  'system/process/process_discovery.cpp',
  'system/process/process_systemd.cpp',
  include_directories: _desktop_include,
  dependencies: [toolkit_dep, _desktop_sdbus_dep, _desktop_gio_unix_dep],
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

_desktop_layer_lib = static_library('pollen-desktop-layer',
  'shell/wayland/layer_shell.cpp',
  'shell/wayland/layer_surface.cpp',
  _desktop_wlr_ls_h,
  include_directories: _desktop_include,
  dependencies: [toolkit_dep, pollen_desktop_ipc_dep, _desktop_json_dep],
  cpp_args: pollen_cpp_args,
)

_desktop_prompt_lib = static_library('pollen-desktop-prompt',
  'prompt/loop.cpp',
  'prompt/panel.cpp',
  _desktop_wlr_ls_c,
  include_directories: _desktop_include,
  link_with: [_desktop_layer_lib, _theme_generator_lib],
  dependencies: [toolkit_dep, pollen_desktop_ipc_dep, umbriel_ipc_dep, _desktop_json_dep],
  cpp_args: pollen_cpp_args,
)

_desktop_polkit = executable('pollen-polkit',
  'polkit/agent.cpp',
  'polkit/dialog.cpp',
  include_directories: _desktop_include,
  link_with: _desktop_prompt_lib,
  dependencies: [toolkit_dep, pollen_desktop_ipc_dep, _desktop_json_dep, dependency('polkit-agent-1', include_type: 'system')],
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

install_data('assets/pollen.portal',
  install_dir: get_option('datadir') / 'xdg-desktop-portal' / 'portals',
  install_tag: 'pollen-desktop',
)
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
    'config/atomic_file.cpp',
    'config/file_lock.cpp',
    'ipc/server.cpp',
  ),
  include_directories: _desktop_include,
  dependencies: [toolkit_dep, pollen_desktop_ipc_dep, _desktop_toml_dep, _desktop_json_dep],
  cpp_args: pollen_cpp_args,
)

_desktop_umbriel_lib = static_library('pollen-desktop-umbriel',
  files(
    'umbriel/desktop_state.cpp',
    'umbriel/effect_audio.cpp',
    'umbriel/event_stream.cpp',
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
    'dbus/bluetooth/bluetooth_ipc.cpp',
    'dbus/bluetooth/bluetooth_props.cpp',
    'dbus/bluetooth/bluetooth_service.cpp',
    'dbus/bluetooth/bluetooth_uuid_names.cpp',
    'dbus/idle/screensaver_service.cpp',
    'dbus/logind/logind_service.cpp',
    'dbus/modem/modem_manager_service.cpp',
    'dbus/power/power_profiles_service.cpp',
    'dbus/secret/secret_collection_probe.cpp',
    'dbus/secret/secret_service_watch.cpp',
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
    'recording/recording_output.cpp',
    'security/encrypted_file_store.cpp',
    'security/secret_store.cpp',
    'security/secure_buffer.cpp',
    'security/storage_key_provider.cpp',
    'time/time_format.cpp',
    'time/time_service.cpp',
  ),
  link_with: [_desktop_cli, _desktop_process_lib],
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
  cpp_args: _desktop_cpp_args,
)

_desktop_media_sources = files(
  'dbus/mpris/mpris_active_policy.cpp',
  'dbus/mpris/mpris_art.cpp',
  'dbus/mpris/mpris_discovery.cpp',
  'dbus/mpris/mpris_ipc.cpp',
  'dbus/mpris/mpris_metadata.cpp',
  'dbus/mpris/mpris_position.cpp',
  'dbus/mpris/mpris_service.cpp',
  'dbus/mpris/mpris_snapshot.cpp',
)

_desktop_network_sources = files(
  'dbus/network/external_ip_service.cpp',
  'dbus/network/inetwork_service.cpp',
  'dbus/network/iwd_diagnostics.cpp',
  'dbus/network/iwd_secret_agent.cpp',
  'dbus/network/iwd_service.cpp',
  'dbus/network/network_backend.cpp',
  'dbus/network/network_display.cpp',
  'dbus/network/network_manager_service.cpp',
  'dbus/network/network_secret_agent.cpp',
  'dbus/network/network_secret_keyring.cpp',
  'dbus/network/nm_active_connections.cpp',
  'dbus/network/nm_ap_activator.cpp',
  'dbus/network/nm_portal.cpp',
  'dbus/network/nm_primary_link.cpp',
  'dbus/network/nm_profile.cpp',
  'dbus/network/nm_saved_connections.cpp',
  'dbus/network/nm_wifi_scanner.cpp',
  'dbus/network/vpn_auth_dialog.cpp',
  'dbus/network/wpa_supplicant_service.cpp',
)

_desktop_notifications_sources = files(
  'dbus/notification/notification_daemon.cpp',
  'dbus/notification/notification_poll_source.cpp',
  'dbus/notification/notification_service.cpp',
  'notification/notification_display_name.cpp',
  'notification/notification_filter.cpp',
  'notification/notification_history_store.cpp',
  'notification/notification_image.cpp',
  'notification/notification_manager.cpp',
  'notification/notifications.cpp',
)

_desktop_tray_sources = files(
  'dbus/tray/fcitx_status.cpp',
  'dbus/tray/tray_dbusmenu.cpp',
  'dbus/tray/tray_item_properties.cpp',
  'dbus/tray/tray_menus.cpp',
  'dbus/tray/tray_path_resolver.cpp',
  'dbus/tray/tray_service.cpp',
  'dbus/tray/tray_watcher.cpp',
)

_desktop_audio_sources = files(
  'pipewire/audio_card.cpp',
  'pipewire/audio_devices.cpp',
  'pipewire/audio_glyphs.cpp',
  'pipewire/audio_media_class.cpp',
  'pipewire/audio_route_selection.cpp',
  'pipewire/pipewire_error.cpp',
  'pipewire/pipewire_graph.cpp',
  'pipewire/pipewire_ipc.cpp',
  'pipewire/pipewire_props.cpp',
  'pipewire/pipewire_service.cpp',
  'pipewire/pipewire_spectrum.cpp',
  'pipewire/pipewire_state.cpp',
  'pipewire/privacy_capture_classification.cpp',
  'pipewire/privacy_filter.cpp',
  'pipewire/sound_player.cpp',
  'pipewire/wireplumber_mixer.cpp',
)

_desktop_brightness_sources = files(
  'system/brightness/backlight_sysfs.cpp',
  'system/brightness/brightness_ipc.cpp',
  'system/brightness/brightness_policy.cpp',
  'system/brightness/brightness_scheduler.cpp',
  'system/brightness/brightness_service.cpp',
  'system/brightness/ddc_client.cpp',
  'system/brightness/ddc_worker.cpp',
  'system/brightness/logind_backlight.cpp',
)

_desktop_system_sources = files(
  'system/battery_warning_monitor.cpp',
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
)

_desktop_media_system_lib = static_library('pollen-desktop-media-system',
  _desktop_media_sources,
  _desktop_network_sources,
  _desktop_notifications_sources,
  _desktop_tray_sources,
  _desktop_audio_sources,
  _desktop_brightness_sources,
  _desktop_system_sources,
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
  cpp_args: _desktop_cpp_args,
)

_desktop_screenshot_sources = files(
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
)

_desktop_idle_sources = files(
  'idle/idle_grace_overlay.cpp',
  'idle/idle_inhibitor.cpp',
  'idle/idle_manager.cpp',
  'idle/plugin_idle_watches.cpp',
)

_desktop_launcher_sources = files(
  'launcher/app_provider.cpp',
  'launcher/dmenu_ipc.cpp',
  'launcher/dmenu_socket_path.cpp',
  'launcher/dmenu_stdin_provider.cpp',
  'launcher/emoji_provider.cpp',
  'launcher/fuzzy_match.cpp',
  'launcher/list_provider.cpp',
  'launcher/math_provider.cpp',
  'launcher/panel_catalog.cpp',
  'launcher/panel_provider.cpp',
  'launcher/plugin_launcher_provider.cpp',
  'launcher/session_provider.cpp',
  'launcher/usage_tracker.cpp',
  'launcher/wallpaper_provider.cpp',
  'launcher/window_provider.cpp',
)

_desktop_capture_idle_launcher_lib = static_library('pollen-desktop-capture-idle-launcher',
  _desktop_screenshot_sources,
  _desktop_idle_sources,
  _desktop_launcher_sources,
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
  cpp_args: _desktop_cpp_args,
)

_desktop_scripting_lib = static_library('pollen-desktop-scripting',
  files(
    'scripting/api/api_module_context.cpp',
    'scripting/api/color_api.cpp',
    'scripting/api/files_api.cpp',
    'scripting/api/http_api.cpp',
    'scripting/api/idle_api.cpp',
    'scripting/api/layer_api.cpp',
    'scripting/api/lua_marshal.cpp',
    'scripting/api/media_api.cpp',
    'scripting/api/night_light_api.cpp',
    'scripting/api/notification_api.cpp',
    'scripting/api/platform_api.cpp',
    'scripting/api/process_api.cpp',
    'scripting/api/settings_api.cpp',
    'scripting/api/shell_api.cpp',
    'scripting/api/sound_api.cpp',
    'scripting/api/state_api.cpp',
    'scripting/api/system_stats_api.cpp',
    'scripting/api/text_api.cpp',
    'scripting/api/time_api.cpp',
    'scripting/api/umbriel_api.cpp',
    'scripting/api/wallpaper_api.cpp',
    'scripting/luau_host.cpp',
    'scripting/plugin_bindings.cpp',
    'scripting/plugin_browser.cpp',
    'scripting/plugin_catalog.cpp',
    'scripting/plugin_exit_reason.cpp',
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
    'scripting/plugin_source_review.cpp',
    'scripting/plugin_state_store.cpp',
    'scripting/runtime/script_executor.cpp',
    'scripting/runtime/script_health.cpp',
    'scripting/runtime/script_mailbox.cpp',
    'scripting/runtime/script_result_feed.cpp',
    'scripting/runtime/script_result_merge.cpp',
    'scripting/runtime/script_setting_reads.cpp',
    'scripting/runtime/script_side_effects.cpp',
    'scripting/script_caller.cpp',
    'scripting/script_io_pool.cpp',
    'scripting/script_runtime.cpp',
    'scripting/script_worker_pool.cpp',
    'scripting/ui/control_events.cpp',
    'scripting/ui/controls/container_controls.cpp',
    'scripting/ui/controls/control_type.cpp',
    'scripting/ui/controls/display_controls.cpp',
    'scripting/ui/controls/input_controls.cpp',
    'scripting/ui/controls/input_wrapper.cpp',
    'scripting/ui/controls/pixel_stream_controls.cpp',
    'scripting/ui/pixel_stream_view.cpp',
    'scripting/ui/ui_tree_props.cpp',
    'scripting/ui/ui_tree_reconciler.cpp',
    'scripting/umbriel_subscriptions.cpp',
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
  cpp_args: _desktop_cpp_args,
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
    'config/interface_settings.cpp',
    'config/output_config_resolve.cpp',
    'config/override_table.cpp',
    'config/plugin_widget_settings.cpp',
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
    'config/settings_schema.cpp',
    'config/state_store.cpp',
    'config/toml_json.cpp',
    'config/wallpaper_state.cpp',
    'config/widget_config.cpp',
    'config/widget_setting_overrides.cpp',
    'config/widget_settings_registry.cpp',
  ),
  include_directories: _desktop_include,
  dependencies: [toolkit_dep, pollen_desktop_ipc_dep, _desktop_toml_dep, _desktop_json_dep, _desktop_sdbus_dep],
  cpp_args: _desktop_cpp_args,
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

configure_file(output: 'pollen_recovery.h', configuration: desktop_recovery_codes)

_desktop_recovery_sources = files(
  'recovery/controller.cpp',
  'recovery/diagnostics.cpp',
  'recovery/heartbeat.cpp',
  'recovery/restart.cpp',
)

_desktop_recovery = executable('pollen-desktop-recovery',
  _desktop_revision,
  'app/build_info.cpp',
  'recovery/backtrace.cpp',
  'recovery/main.cpp',
  'recovery/dialog.cpp',
  'recovery/diagnostics.cpp',
  'recovery/report.cpp',
  'recovery/viewer.cpp',
  'recovery/restart.cpp',
  'recovery/watch.cpp',
  include_directories: _desktop_include,
  link_with: [_desktop_prompt_lib, _desktop_process_lib],
  dependencies: [toolkit_dep, pollen_desktop_ipc_dep, _desktop_json_dep],
  cpp_args: _desktop_cpp_args,
  install: true,
  install_dir: get_option('libexecdir'),
  install_rpath: toolkit_install_dir,
  install_tag: 'pollen-desktop',
)

_desktop_libraries = [
  _desktop_shell_lib,
  _desktop_scripting_lib,
  _desktop_capture_idle_launcher_lib,
  _desktop_media_system_lib,
  _desktop_services_lib,
  _desktop_config_schema_lib,
  _desktop_config_lib,
  _desktop_umbriel_lib,
  _desktop_theme_service_lib,
]

_desktop_dependencies = [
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
]

pollen_desktop_exe = executable('pollen-desktop',
  login_client,
  _desktop_revision,
  _desktop_recovery_sources,
  files(
    'app/application.cpp',
    'theme/login_sync.cpp',
    'app/application_events.cpp',
    'app/application_ipc.cpp',
    'app/application_plugins.cpp',
    'app/application_poll_sources.cpp',
    'app/application_services.cpp',
    'app/application_ui.cpp',
    'app/build_info.cpp',
    'app/main_loop.cpp',
    'app/script_api_wiring.cpp',
    'app/service_state_events.cpp',
    'app/settings_launcher.cpp',
    'app/shell_library.cpp',
    'app/xdg_paths.cpp',
    'cli/desktop.cpp',
    'main.cpp',
    'system/xdg_autostart.cpp',
  ),
  desktop_protocol_headers,
  _desktop_protocol_sources,
  include_directories: _desktop_include,
  link_with: [_desktop_cli] + _desktop_libraries,
  link_args: cpp.get_supported_link_arguments('-Wl,--build-id'),
  dependencies: _desktop_dependencies + [_desktop_jemalloc_dep, _desktop_gio_unix_dep],
  cpp_args: _desktop_cpp_args
    + (_desktop_jemalloc_dep.found() ? ['-DPOLLEN_USE_JEMALLOC=1'] : []),
  # libpollen-calc.so is dlopen()ed, not linked: build it with the program and find it through the run path.
  link_depends: [pollen_theme_exe, _desktop_calc_module, _desktop_recovery, _desktop_polkit],
  build_rpath: '$ORIGIN',
  install: true,
  install_rpath: toolkit_install_dir + ':' + _desktop_module_dir,
  install_tag: 'pollen-desktop',
)

if build_tests
  subdir('tests')
endif
