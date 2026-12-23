_theme_data_lib = static_library('pollen-theme-data',
  'builtin_palettes.cpp',
  'builtin_templates.cpp',
  'community_palettes.cpp',
  'community_templates.cpp',
  'community_template_cache.cpp',
  'custom_palettes.cpp',
  'fixed_palette_json.cpp',
  'json_output.cpp',
  'palette_mapping.cpp',
  'scheme.cpp',
  include_directories: _desktop_include,
  dependencies: [toolkit_dep, _desktop_toml_dep, _desktop_json_dep],
  cpp_args: pollen_cpp_args,
)

_desktop_theme_service_lib = static_library('pollen-desktop-theme-service',
  'app_theme_sync.cpp',
  'community_palette_service.cpp',
  'community_template_service.cpp',
  'theme_service.cpp',
  'template_apply_service.cpp',
  include_directories: _desktop_include,
  link_with: [_theme_data_lib, _desktop_process_lib],
  dependencies: [toolkit_dep, pollen_desktop_ipc_dep, _desktop_toml_dep, _desktop_json_dep, _desktop_sdbus_dep, _desktop_curl_dep],
  cpp_args: pollen_cpp_args + ['-DPOLLEN_VERSION="' + meson.project_version() + '"'],
)

subdir('generator')
