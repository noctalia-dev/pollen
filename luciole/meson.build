dependency('wayland-protocols', version: '>=1.49')
_luciole_protocol_sources = []
luciole_protocol_headers = []
foreach _luciole_protocol : [
  ['xdg-decoration-unstable-v1', 'unstable/xdg-decoration/xdg-decoration-unstable-v1.xml'],
  ['xdg-foreign-unstable-v2', 'unstable/xdg-foreign/xdg-foreign-unstable-v2.xml'],
  ['xdg-dialog-v1', 'staging/xdg-dialog/xdg-dialog-v1.xml'],
]
  _luciole_header = custom_target(_luciole_protocol[0] + '-header',
    input: wayland_protocols_dir / _luciole_protocol[1],
    output: _luciole_protocol[0] + '-client-protocol.h',
    command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
  )
  _luciole_source = custom_target(_luciole_protocol[0] + '-source',
    input: wayland_protocols_dir / _luciole_protocol[1],
    output: _luciole_protocol[0] + '-protocol.c',
    command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
    depends: _luciole_header,
  )
  _luciole_protocol_sources += _luciole_source
  luciole_protocol_headers += _luciole_header
endforeach

_luciole_gio = dependency('gio-2.0', include_type: 'system', version: '>=2.76')
_luciole_gio_unix = dependency('gio-unix-2.0', include_type: 'system', version: '>=2.76')
_luciole_curl = dependency('libcurl', version: '>=7.85')
_luciole_xml = dependency('libxml-2.0', version: '>=2.9')
if not cpp.has_header('stb/stb_image_resize2.h')
  error('system stb/stb_image_resize2.h is required')
endif
_luciole_tomlplusplus = dependency('tomlplusplus', version: '>=3.4')
_luciole_xkbcommon = dependency('xkbcommon')

_luciole_build_config = configuration_data()
_luciole_build_config.set_quoted('LUCIOLE_VERSION', meson.project_version())
_luciole_build_config.set_quoted('LUCIOLE_BUILD_TYPE', get_option('buildtype'))
_luciole_build_config.set_quoted('LUCIOLE_COMPILER', cpp.get_id() + ' ' + cpp.version())
_luciole_build_info = configure_file(
  input: 'src/app/build_info.h.in',
  output: 'luciole_build_info.h',
  configuration: _luciole_build_config,
)
_luciole_build_revision = vcs_tag(
  input: 'src/app/build_revision.h.in',
  output: 'luciole_build_revision.h',
  fallback: 'unknown',
)
_luciole_fs = import('fs')
_luciole_completion_config = configuration_data()
_luciole_completion_config.set('BASH_COMPLETIONS', _luciole_fs.read('assets/completions/luciole.bash'))
_luciole_completion_config.set('ZSH_COMPLETIONS', _luciole_fs.read('assets/completions/_luciole'))
_luciole_completion_config.set('FISH_COMPLETIONS', _luciole_fs.read('assets/completions/luciole.fish'))
_luciole_completions = configure_file(
  input: 'src/app/completion_scripts.h.in',
  output: 'luciole_completions.h',
  configuration: _luciole_completion_config,
)
_luciole_app_icon = configure_file(
  input: 'src/app/app_icon.h.in',
  output: 'luciole_app_icon.h',
  configuration: {'APP_ICON': _luciole_fs.read('assets/icons/dev.noctalia.luciole.svg')},
)
_luciole_src_inc = include_directories('src')

_luciole_model_dep = declare_dependency(include_directories: _luciole_src_inc)

_luciole_event_loop_lib = static_library('luciole-event-loop',
  files('src/event_loop/glib_poll_source.cpp'),
  include_directories: _luciole_src_inc,
  cpp_args: pollen_cpp_args,
  dependencies: [_luciole_gio, toolkit_dep],
)
_luciole_event_loop_dep = declare_dependency(link_with: _luciole_event_loop_lib, include_directories: _luciole_src_inc,
  dependencies: [_luciole_gio, toolkit_dep],
)

_luciole_libarchive = dependency('libarchive')
_luciole_liblzma = dependency('liblzma')
_luciole_fs_lib = static_library('luciole-fs',
  files(
    'src/fs/archive_type.cpp',
    'src/fs/atomic_file.cpp',
    'src/fs/background_job.cpp',
    'src/fs/blocking_workers.cpp',
    'src/fs/cancel_token.cpp',
    'src/fs/custom_icons.cpp',
    'src/fs/directory_entries.cpp',
    'src/fs/directory_session.cpp',
    'src/fs/directory_watch.cpp',
    'src/fs/drive_monitor.cpp',
    'src/fs/disk_usage.cpp',
    'src/fs/disk_usage_walk.cpp',
    'src/fs/entry_access.cpp',
    'src/fs/file_error.cpp',
    'src/fs/file_icon_source.cpp',
    'src/fs/file_filter.cpp',
    'src/fs/file_metadata.cpp',
    'src/fs/file_query.cpp',
    'src/fs/filename.cpp',
    'src/fs/folder_icon.cpp',
    'src/fs/folder_totals.cpp',
    'src/fs/folder_item_count.cpp',
    'src/fs/folder_totals_walk.cpp',
    'src/fs/gio_interop.cpp',
    'src/fs/heap_trim.cpp',
    'src/fs/interned_text.cpp',
    'src/fs/link_target.cpp',
    'src/fs/location.cpp',
    'src/fs/location_mount.cpp',
    'src/fs/mount_interaction.cpp',
    'src/fs/native_listing.cpp',
    'src/fs/probe/folder_observation.cpp',
    'src/fs/probe/folder_probe.cpp',
    'src/fs/probe/probe_job.cpp',
    'src/fs/session/catalogue_facts.cpp',
    'src/fs/session/content_types.cpp',
    'src/fs/session/entry_compare.cpp',
    'src/fs/session/entry_decorator.cpp',
    'src/fs/session/entry_ids.cpp',
    'src/fs/session/entry_reader.cpp',
    'src/fs/session/folder_changes.cpp',
    'src/fs/session/folder_enumeration.cpp',
    'src/fs/session/folder_media.cpp',
    'src/fs/session/folder_metadata.cpp',
    'src/fs/session/folder_monitor.cpp',
    'src/fs/session/folder_patch.cpp',
    'src/fs/session/folder_polling.cpp',
    'src/fs/removable_block_device.cpp',
    'src/fs/removable_mounts.cpp',
    'src/fs/system_mounts.cpp',
    'src/fs/systemd_mounts.cpp',
    'src/fs/system_mount_monitor.cpp',
    'src/fs/network_listing.cpp',
    'src/fs/ws_discovery.cpp',
    'src/fs/ws_discovery_metadata.cpp',
    'src/fs/ws_discovery_protocol.cpp',
    'src/fs/transfer_location.cpp',
    'src/fs/parallel_tree_walk.cpp',
    'src/fs/posix_fd.cpp',
    'src/fs/storage_kind.cpp',
    'src/fs/recursive_search.cpp',
    'src/fs/recent_files.cpp',
    'src/fs/trash_info.cpp',
    'src/fs/trash_availability.cpp',
    'src/fs/xdg_dirs.cpp',
  ),
  include_directories: _luciole_src_inc,
  cpp_args: pollen_cpp_args,
  dependencies: [_luciole_gio, _luciole_gio_unix, _luciole_libarchive, _luciole_liblzma, _luciole_curl, _luciole_xml, toolkit_dep],
)
_luciole_fs_dep = declare_dependency(link_with: _luciole_fs_lib, include_directories: _luciole_src_inc,
  dependencies: [_luciole_gio, _luciole_gio_unix, _luciole_libarchive, _luciole_liblzma, _luciole_curl, _luciole_xml, toolkit_dep],
)

_luciole_config_lib = static_library('luciole-config',
  files(
    'src/config/diagnostic.cpp',
    'src/config/folder_view_store.cpp',
    'src/config/keybinds.cpp',
    'src/config/settings.cpp',
    'src/config/shared_bookmarks.cpp',
    'src/config/state_store.cpp',
    'src/config/toml_decoder.cpp',
    'src/config/view_preference_writer.cpp',
  ),
  include_directories: _luciole_src_inc,
  cpp_args: pollen_cpp_args,
  dependencies: [_luciole_model_dep, _luciole_fs_dep, _luciole_tomlplusplus, _luciole_xkbcommon, toolkit_dep],
)
_luciole_config_dep = declare_dependency(link_with: _luciole_config_lib, include_directories: _luciole_src_inc,
  dependencies: [_luciole_model_dep, _luciole_fs_dep, _luciole_xkbcommon, toolkit_dep],
)

_luciole_browser_lib = static_library('luciole-browser',
  files(
    'src/browser/action_registry.cpp',
    'src/browser/browser_controller.cpp',
    'src/browser/chooser_policy.cpp',
    'src/browser/directory_model.cpp',
    'src/browser/file_groups.cpp',
    'src/browser/directory_tree.cpp',
    'src/browser/entry_activation.cpp',
    'src/browser/entry_details.cpp',
    'src/browser/folder_measures.cpp',
    'src/browser/folder_mount.cpp',
    'src/browser/folder_views.cpp',
    'src/browser/selection_details.cpp',
    'src/browser/job_routing.cpp',
    'src/browser/location_presentation.cpp',
    'src/browser/miller_columns.cpp',
    'src/browser/path_completion.cpp',
    'src/browser/places.cpp',
    'src/browser/selection_tools.cpp',
    'src/browser/tab_workspace.cpp',
    'src/browser/time_format.cpp',
    'src/browser/visit_history.cpp',
  ),
  include_directories: _luciole_src_inc,
  cpp_args: pollen_cpp_args,
  dependencies: [_luciole_model_dep, _luciole_fs_dep, _luciole_config_dep, toolkit_dep],
)
_luciole_browser_dep = declare_dependency(link_with: _luciole_browser_lib, include_directories: _luciole_src_inc,
  dependencies: [_luciole_model_dep, _luciole_fs_dep, _luciole_config_dep, toolkit_dep],
)

_luciole_libacl = dependency('libacl')
_luciole_operations_lib = static_library('luciole-operations',
  files(
    'src/operations/archive/archive_icons.cpp',
    'src/operations/archive/archive_input.cpp',
    'src/operations/archive/archive_provider_process.cpp',
    'src/operations/archive/archive_rar_input.cpp',
    'src/operations/archive/archive_sevenzip.cpp',
    'src/operations/archive/archive_xz_input.cpp',
    'src/operations/archive/archive_service.cpp',
    'src/operations/archive/archive_batch.cpp',
    'src/operations/archive/archive_reader.cpp',
    'src/operations/archive/archive_support.cpp',
    'src/operations/archive/archive_writer.cpp',
    'src/operations/batch_rename_service.cpp',
    'src/operations/create_service.cpp',
    'src/operations/history/create_receipt.cpp',
    'src/operations/history/move_receipt.cpp',
    'src/operations/history/move_sequence.cpp',
    'src/operations/history/copy_receipt.cpp',
    'src/operations/history/copied_move_receipt.cpp',
    'src/operations/history/copy_history_tree.cpp',
    'src/operations/creation_stage.cpp',
    'src/operations/history/history_mount.cpp',
    'src/operations/empty_trash_service.cpp',
    'src/operations/permission/permission_accounts.cpp',
    'src/operations/permission/permission_jobs.cpp',
    'src/operations/permission/permission_service.cpp',
    'src/operations/permission/permission_target.cpp',
    'src/operations/permission/permission_walk.cpp',
    'src/operations/permission/posix_acl.cpp',
    'src/operations/rename_service.cpp',
    'src/operations/history/rename_receipt.cpp',
    'src/operations/restore_service.cpp',
    'src/operations/template_catalog.cpp',
    'src/operations/transfer/native_history.cpp',
    'src/operations/transfer/native_transfer.cpp',
    'src/operations/transfer/transfer_copy.cpp',
    'src/operations/transfer/transfer_estimate.cpp',
    'src/operations/transfer/transfer_meter.cpp',
    'src/operations/transfer/transfer_pacing.cpp',
    'src/operations/transfer/transfer_rate.cpp',
    'src/operations/transfer/transfer_service.cpp',
    'src/operations/history/operation_history.cpp',
    'src/operations/history/output_proof.cpp',
    'src/operations/history/owned_outputs.cpp',
    'src/operations/history/parent_bindings.cpp',
    'src/operations/history/removed_folder_facts.cpp',
    'src/operations/transfer/provider_transfer.cpp',
    'src/operations/transfer/provider_device_upload.cpp',
    'src/operations/transfer/provider_download.cpp',
    'src/operations/transfer/provider_node.cpp',
    'src/operations/transfer/provider_remote_history.cpp',
    'src/operations/transfer/provider_tree.cpp',
    'src/operations/transfer/provider_item.cpp',
    'src/operations/history/provider_copy_proof.cpp',
    'src/operations/history/provider_copy_effect.cpp',
    'src/operations/history/provider_copy_receipt.cpp',
    'src/operations/history/provider_local_copies.cpp',
    'src/operations/history/provider_marker_folder.cpp',
    'src/operations/history/provider_move_receipt.cpp',
    'src/operations/transfer/transfer_staging.cpp',
    'src/operations/transfer/transfer_writeback.cpp',
    'src/operations/trash_item.cpp',
    'src/operations/history/trash_receipt.cpp',
    'src/operations/trash_service.cpp',
  ),
  include_directories: _luciole_src_inc,
  cpp_args: pollen_cpp_args,
  dependencies: [_luciole_fs_dep, _luciole_libacl, _luciole_libarchive, _luciole_liblzma, dependency('threads'), toolkit_dep],
)
_luciole_operations_dep = declare_dependency(link_with: _luciole_operations_lib, include_directories: _luciole_src_inc,
  dependencies: [_luciole_fs_dep, _luciole_libacl, _luciole_libarchive, _luciole_liblzma, dependency('threads'), toolkit_dep],
)

_luciole_libpng = dependency('libpng')
_luciole_imaging_lib = static_library('luciole-imaging',
  files(
    'src/imaging/png_decoder.cpp',
    'src/imaging/raster_decoder.cpp',
    'src/imaging/svg_rasterizer.cpp',
  ),
  include_directories: _luciole_src_inc,
  cpp_args: pollen_cpp_args,
  dependencies: [_luciole_fs_dep, toolkit_dep, _luciole_libpng, dependency('librsvg-2.0')],
)
_luciole_imaging_dep = declare_dependency(link_with: _luciole_imaging_lib, include_directories: _luciole_src_inc,
  dependencies: [_luciole_fs_dep, toolkit_dep],
)

_luciole_system_lib = static_library('luciole-system',
  files(
    'src/system/icon_preferences.cpp',
    'src/system/theme_icons.cpp',
  ),
  include_directories: _luciole_src_inc,
  cpp_args: pollen_cpp_args,
  dependencies: [_luciole_gio, toolkit_dep],
)
_luciole_system_dep = declare_dependency(link_with: _luciole_system_lib, include_directories: _luciole_src_inc,
  dependencies: [_luciole_gio, toolkit_dep],
)

_luciole_thumbnails_lib = static_library('luciole-thumbnails',
  files(
    'src/thumbnails/file_icon_cache.cpp',
    'src/thumbnails/installed_thumbnailers.cpp',
    'src/thumbnails/preview_highlight.cpp',
    'src/thumbnails/preview_service.cpp',
    'src/thumbnails/preview_metadata.cpp',
    'src/thumbnails/metadata_probe.cpp',
    'src/thumbnails/metadata_parse.cpp',
    'src/thumbnails/metadata_exif.cpp',
    'src/thumbnails/metadata_worker.cpp',
    'src/thumbnails/provider_process.cpp',
    'src/thumbnails/thumbnail_codec.cpp',
    'src/thumbnails/thumbnail_provider.cpp',
    'src/thumbnails/thumbnail_service.cpp',
    'src/thumbnails/thumbnail_store.cpp',
    'src/thumbnails/thumbnail_worker.cpp',
  ),
  include_directories: _luciole_src_inc,
  cpp_args: pollen_cpp_args,
  dependencies: [_luciole_model_dep, _luciole_fs_dep, _luciole_imaging_dep, _luciole_system_dep, toolkit_dep, _luciole_libpng, dependency('nlohmann_json')],
)
_luciole_thumbnails_dep = declare_dependency(link_with: _luciole_thumbnails_lib, include_directories: _luciole_src_inc,
  dependencies: [_luciole_model_dep, _luciole_fs_dep, _luciole_imaging_dep, toolkit_dep],
)

_luciole_wayland_client = dependency('wayland-client')
_luciole_clipboard_lib = static_library('luciole-clipboard',
  files(
    'src/clipboard/file_payload.cpp',
    'src/clipboard/text_clipboard.cpp',
  ),
  include_directories: _luciole_src_inc,
  cpp_args: pollen_cpp_args,
  dependencies: [_luciole_fs_dep, toolkit_dep, _luciole_wayland_client],
)
_luciole_clipboard_dep = declare_dependency(link_with: _luciole_clipboard_lib, include_directories: _luciole_src_inc,
  dependencies: [_luciole_fs_dep, toolkit_dep, _luciole_wayland_client],
)

_luciole_platform_lib = static_library('luciole-platform',
  files(
    'src/platform/desktop_integration.cpp',
    'src/platform/file_chooser_portal.cpp',
    'src/platform/modal_dialog.cpp',
    'src/platform/extraction_launcher.cpp',
    'src/platform/file_launcher.cpp',
    'src/platform/launch_activation.cpp',
    'src/platform/launch_context.cpp',
    'src/platform/program_launcher.cpp',
    'src/platform/terminal_launcher.cpp',
    'src/platform/terminal_command.cpp',
  ),
  _luciole_protocol_sources,
  luciole_protocol_headers,
  include_directories: _luciole_src_inc,
  cpp_args: pollen_cpp_args,
  dependencies: [_luciole_fs_dep, toolkit_dep, _luciole_wayland_client, _luciole_gio_unix, dependency('wayland-cursor')],
)
_luciole_platform_dep = declare_dependency(link_with: _luciole_platform_lib, include_directories: _luciole_src_inc,
  dependencies: [_luciole_fs_dep, toolkit_dep, _luciole_wayland_client, _luciole_gio_unix],
  sources: luciole_protocol_headers,
)

_luciole_ui_lib = static_library('luciole-ui',
  files(
    'src/ui/browser/action_shortcuts.cpp',
    'src/ui/browser/drive_glyph.cpp',
    'src/ui/browser/file_icon.cpp',
    'src/ui/browser/file_tooltip.cpp',
    'src/ui/browser/file_view.cpp',
    'src/ui/browser/file_error_text.cpp',
    'src/ui/browser/places_sidebar.cpp',
    'src/ui/browser/sidebar_tree_view.cpp',
    'src/ui/controls/acl_editor.cpp',
    'src/ui/controls/archive_view.cpp',
    'src/ui/controls/bulk_acl_editor.cpp',
    'src/ui/controls/card_style.cpp',
    'src/ui/controls/disk_usage_chart.cpp',
    'src/ui/controls/disk_usage_layout.cpp',
    'src/ui/controls/disk_usage_view.cpp',
    'src/ui/controls/sunburst_program.cpp',
    'src/ui/controls/operations_view.cpp',
    'src/ui/controls/file_preview_view.cpp',
    'src/ui/controls/file_metadata_view.cpp',
    'src/ui/controls/folder_totals_view.cpp',
    'src/ui/dialogs/place_icon_dialog.cpp',
    'src/ui/controls/icon_picker.cpp',
    'src/ui/controls/miller_view.cpp',
    'src/ui/controls/permission_editor.cpp',
    'src/ui/controls/permission_results_view.cpp',
    'src/ui/controls/recursive_permission_editor.cpp',
    'src/ui/controls/selection_contour.cpp',
    'src/ui/controls/tooltip_presenter.cpp',
    'src/ui/dialogs/archive_dialog.cpp',
    'src/ui/dialogs/batch_rename_dialog.cpp',
    'src/ui/dialogs/dialog_chrome.cpp',
    'src/ui/dialogs/link_dialog.cpp',
    'src/ui/dialogs/name_dialog.cpp',
    'src/ui/dialogs/mount_dialog.cpp',
    'src/ui/dialogs/settings_dialog.cpp',
    'src/ui/palette_file.cpp',
    'src/ui/text_edit_menu.cpp',
  ),
  include_directories: _luciole_src_inc,
  cpp_args: pollen_cpp_args,
  dependencies: [_luciole_model_dep, _luciole_browser_dep, _luciole_config_dep, _luciole_operations_dep, _luciole_thumbnails_dep, toolkit_dep, _luciole_tomlplusplus],
)
_luciole_ui_dep = declare_dependency(link_with: _luciole_ui_lib, include_directories: _luciole_src_inc,
  dependencies: [_luciole_model_dep, _luciole_browser_dep, _luciole_config_dep, _luciole_operations_dep, _luciole_thumbnails_dep, toolkit_dep],
)

_luciole_app_jobs_lib = static_library('luciole-app-jobs',
  files('src/app/operation_hub.cpp', 'src/app/job_activity.cpp', 'src/app/drive_removal.cpp'),
  include_directories: _luciole_src_inc,
  cpp_args: pollen_cpp_args,
  dependencies: [_luciole_browser_dep, _luciole_operations_dep],
)
_luciole_app_jobs_dep = declare_dependency(link_with: _luciole_app_jobs_lib, include_directories: _luciole_src_inc,
  dependencies: [_luciole_browser_dep, _luciole_operations_dep],
)

luciole_exe = executable('luciole',
  files(
    'src/app/application.cpp',
    'src/app/browser_window.cpp',
    'src/app/cli.cpp',
    'src/app/file_chooser_session.cpp',
    'src/app/file_manager_service.cpp',
    'src/app/instance_service.cpp',
    'src/app/library_setup.cpp',
    'src/app/main_loop.cpp',
    'src/app/page/about_controller.cpp',
    'src/app/page/active_popup.cpp',
    'src/app/page/application_chooser_controller.cpp',
    'src/app/page/archive_controller.cpp',
    'src/app/page/batch_rename_controller.cpp',
    'src/app/page/browser_page.cpp',
    'src/app/page/file_pane.cpp',
    'src/app/page/page_actions.cpp',
    'src/app/page/page_keyboard.cpp',
    'src/app/page/page_pointer.cpp',
    'src/app/page/page_settings.cpp',
    'src/app/page/page_popup.cpp',
    'src/app/page/open_controller.cpp',
    'src/app/page/pattern_controller.cpp',
    'src/app/page/reveal_controller.cpp',
    'src/app/page/toolbar_controller.cpp',
    'src/app/page/view_controller.cpp',
    'src/app/page/view_position.cpp',
    'src/app/page/zoom_controller.cpp',
    'src/app/page/create_controller.cpp',
    'src/app/page/details_header_controller.cpp',
    'src/app/page/disk_usage_controller.cpp',
    'src/app/page/dialog_dropdown.cpp',
    'src/app/page/program_controller.cpp',
    'src/app/page/drag_drop_controller.cpp',
    'src/app/page/file_keyboard_controller.cpp',
    'src/app/page/folder_icon_controller.cpp',
    'src/app/page/folder_updates.cpp',
    'src/app/page/folder_view_controller.cpp',
    'src/app/page/location_bar_controller.cpp',
    'src/app/page/menu_controller.cpp',
    'src/app/page/place_edit_controller.cpp',
    'src/app/page/mount_controller.cpp',
    'src/app/page/preview_controller.cpp',
    'src/app/page/properties_controller.cpp',
    'src/app/page/rename_controller.cpp',
    'src/app/page/settings_controller.cpp',
    'src/app/page/shortcuts_controller.cpp',
    'src/app/page/sidebar_controller.cpp',
    'src/app/page/status_bar_controller.cpp',
    'src/app/page/submenu_controller.cpp',
    'src/app/page/text_menu_controller.cpp',
    'src/app/page/transfer_controller.cpp',
    'src/app/page/operations_controller.cpp',
    'src/app/page/recent_controller.cpp',
    'src/app/page/trash_controller.cpp',
    'src/app/palette_watcher.cpp',
    'src/app/pane_dividers.cpp',
    'src/app/startup_trace.cpp',
    'src/app/session_saver.cpp',
    'src/app/tab_commands.cpp',
    'src/app/tab_strip.cpp',
    'src/app/workspace_application.cpp',
    'src/main.cpp',
  ),
  _luciole_build_info,
  _luciole_build_revision,
  _luciole_completions,
  _luciole_app_icon,
  include_directories: include_directories('src', '.'),
  cpp_args: pollen_cpp_args,
  dependencies: [_luciole_app_jobs_dep, _luciole_ui_dep, _luciole_clipboard_dep, _luciole_platform_dep, _luciole_imaging_dep, _luciole_system_dep, _luciole_event_loop_dep, _luciole_browser_dep,
    _luciole_config_dep, _luciole_operations_dep, _luciole_thumbnails_dep, toolkit_dep, _luciole_wayland_client, dependency('threads')],
  install: true,
  install_rpath: toolkit_install_dir,
  install_tag: 'luciole',
)

configure_file(
  input: 'assets/dbus/dev.noctalia.luciole.FileManager1.service.in',
  output: 'dev.noctalia.luciole.FileManager1.service',
  configuration: {'bindir': get_option('prefix') / get_option('bindir')},
  install_tag: 'luciole', install_dir: get_option('datadir') / 'dbus-1/services',
)

configure_file(
  input: 'assets/dbus/org.freedesktop.impl.portal.desktop.luciole.service.in',
  output: 'org.freedesktop.impl.portal.desktop.luciole.service',
  configuration: {'bindir': get_option('prefix') / get_option('bindir')},
  install_tag: 'luciole', install_dir: get_option('datadir') / 'dbus-1/services',
)
install_data('assets/portal/luciole.portal', install_tag: 'luciole', install_dir: get_option('datadir') / 'xdg-desktop-portal/portals')
install_data('LICENSE', install_tag: 'luciole', install_dir: get_option('datadir') / 'licenses/luciole')
install_subdir('assets/translations', install_tag: 'luciole', install_dir: get_option('datadir') / 'luciole/assets')
install_data('assets/completions/luciole.bash',
  install_tag: 'luciole', install_dir: get_option('datadir') / 'bash-completion/completions',
  rename: 'luciole',
)
install_data('assets/completions/_luciole', install_tag: 'luciole', install_dir: get_option('datadir') / 'zsh/site-functions')
install_data('assets/completions/luciole.fish', install_tag: 'luciole', install_dir: get_option('datadir') / 'fish/vendor_completions.d')
install_data('assets/desktop/dev.noctalia.luciole.desktop', install_tag: 'luciole', install_dir: get_option('datadir') / 'applications')
install_data('assets/desktop/dev.noctalia.luciole-chooser.desktop', install_tag: 'luciole', install_dir: get_option('datadir') / 'applications')
install_data('assets/icons/dev.noctalia.luciole.svg', install_tag: 'luciole', install_dir: get_option('datadir') / 'icons/hicolor/scalable/apps')

run_command('ln', '-sfnT', meson.current_source_dir() / 'assets', meson.current_build_dir() / 'assets', check: true)
meson.add_devenv({'LUCIOLE_APP_ASSETS_DIR': meson.current_source_dir() / 'assets'})

if build_tests
  subdir('tests')
endif
