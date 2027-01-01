umbriel_source_dir = meson.current_source_dir()
umbriel_generated_headers = []
umbriel_options = ['warning_level=2']

# wl_container_of recovers listener owners with offsetof on non-standard-layout classes, which
# GCC and clang support; silence the conditionally-supported warning at every expansion site.
umbriel_c_args = ['-DWLR_USE_UNSTABLE']
umbriel_cpp_args = ['-Wno-invalid-offsetof']

_umbriel_git_program = find_program('git', required: false)
if _umbriel_git_program.found()
  _umbriel_git_revision_h = vcs_tag(
    input: 'src/core/git_revision.h.in',
    output: 'umbriel_git_revision.h',
    command: [_umbriel_git_program, 'describe', '--tags', '--always', '--dirty=-dirty', '--abbrev=12'],
    fallback: 'unknown',
  )
  umbriel_generated_headers += _umbriel_git_revision_h
else
  _umbriel_git_revision_config = configuration_data()
  _umbriel_git_revision_config.set('VCS_TAG', 'unknown')
  _umbriel_git_revision_h = configure_file(
    input: 'src/core/git_revision.h.in',
    output: 'umbriel_git_revision.h',
    configuration: _umbriel_git_revision_config,
  )
endif

_umbriel_data_dir = get_option('prefix') / get_option('datadir')
_umbriel_data_dir_config = configuration_data()
_umbriel_data_dir_config.set_quoted('UMBRIEL_DATA_DIR', _umbriel_data_dir)
configure_file(
  input: 'src/config/data_dir.h.in',
  output: 'umbriel_data_dir.h',
  configuration: _umbriel_data_dir_config,
)
_umbriel_app_icon_paths = configuration_data()
_umbriel_app_icon_paths.set_quoted('UMBRIEL_BIN_DIR', get_option('prefix') / get_option('bindir'))
_umbriel_app_icon_paths.set_quoted('UMBRIEL_LIBEXEC_DIR', get_option('prefix') / get_option('libexecdir'))
configure_file(
  input: 'src/overview/app_icon_paths.h.in',
  output: 'umbriel_app_icon_paths.h',
  configuration: _umbriel_app_icon_paths,
)
_umbriel_init_system = get_option('umbriel_init')
_umbriel_systemd_session_services = _umbriel_init_system in ['all', 'systemd']
_umbriel_dinit_session_services = _umbriel_init_system in ['all', 'dinit']
_umbriel_session_services_config = configuration_data()
_umbriel_session_services_config.set10('UMBRIEL_SYSTEMD_SESSION_SERVICES', _umbriel_systemd_session_services)
configure_file(output: 'umbriel_session_services.h', configuration: _umbriel_session_services_config)

# Version floors here are the union of the compositor's needs and umbrielfx's.
umbriel_wayland_server_dep = dependency('wayland-server', version: '>=1.24')
umbriel_wayland_client_dep = dependency('wayland-client')
_umbriel_wayland_protocols_dep = dependency('wayland-protocols', version: '>=1.47')
# umbrielfx compiles against wlroots' private struct layouts, so it is pinned to
# one minor series rather than tracking whatever is installed. The floor is
# 0.20.1: its scene surface code reads `wlr_surface_output.suspended`.
umbriel_wlroots_dep = dependency('wlroots-0.20', version: ['>=0.20.1', '<0.21.0'])
# Harness-only behavior is compiled out of anything but a debug build unless requested, so a release cannot expose it.
_umbriel_harness_opt = get_option('umbriel_harness')
_umbriel_build_harness = _umbriel_harness_opt.enabled() or (_umbriel_harness_opt.auto() and get_option('buildtype') == 'debug')
if _umbriel_build_harness
  umbriel_cpp_args += ['-DUMBRIEL_HARNESS']
endif

if cpp.get_define('WLR_HAS_SESSION', prefix: '#include <wlr/config.h>', dependencies: umbriel_wlroots_dep) != '1'
  error('Umbriel requires wlroots built with session support')
endif
umbriel_wlr_has_drm_backend = cpp.get_define(
  'WLR_HAS_DRM_BACKEND',
  prefix: '#include <wlr/config.h>',
  dependencies: umbriel_wlroots_dep,
) == '1'
umbriel_cpp_args += ['-DUMBRIEL_HAS_DRM_BACKEND=' + umbriel_wlr_has_drm_backend.to_int().to_string()]
if cpp.get_define('WLR_HAS_LIBINPUT_BACKEND', prefix: '#include <wlr/config.h>', dependencies: umbriel_wlroots_dep) != '1'
  error('Umbriel requires wlroots built with the libinput backend')
endif
# X11 application support needs both an Xwayland-capable wlroots and every xcb library.
_umbriel_xwayland_opt = get_option('umbriel_xwayland')
umbriel_build_xwayland = false
_umbriel_xcb_deps = []
if not _umbriel_xwayland_opt.disabled()
  umbriel_build_xwayland = cpp.get_define(
    'WLR_HAS_XWAYLAND',
    prefix: '#include <wlr/config.h>',
    dependencies: umbriel_wlroots_dep,
  ) == '1'
  if _umbriel_xwayland_opt.enabled() and not umbriel_build_xwayland
    error('Umbriel requires wlroots built with Xwayland support; pass -Dumbriel_xwayland=disabled to build without it')
  endif
endif
if umbriel_build_xwayland
  umbriel_xcb_dep = dependency('xcb', required: _umbriel_xwayland_opt)
  umbriel_xcb_icccm_dep = dependency('xcb-icccm', required: _umbriel_xwayland_opt)
  _umbriel_xcb_ewmh_dep = dependency('xcb-ewmh', required: _umbriel_xwayland_opt)
  umbriel_xcb_shape_dep = dependency('xcb-shape', required: _umbriel_xwayland_opt)
  umbriel_xcb_randr_dep = dependency('xcb-randr', required: _umbriel_xwayland_opt)
  _umbriel_xcb_deps = [umbriel_xcb_dep, umbriel_xcb_icccm_dep, _umbriel_xcb_ewmh_dep, umbriel_xcb_shape_dep, umbriel_xcb_randr_dep]
  foreach _umbriel_dep : _umbriel_xcb_deps
    umbriel_build_xwayland = umbriel_build_xwayland and _umbriel_dep.found()
  endforeach
endif
umbriel_c_args += ['-DUMBRIEL_HAS_XWAYLAND=' + umbriel_build_xwayland.to_int().to_string()]
summary('Xwayland', umbriel_build_xwayland, bool_yn: true)

# jemalloc keeps a long-running compositor's heap compact: fewer arenas and fast page decay bound RSS. It interposes malloc only on glibc, so other libc builds
# skip it (auto) or fail (enabled).
_umbriel_jemalloc_option = get_option('jemalloc')
umbriel_is_glibc = cpp.get_define('__GLIBC__', prefix: '#include <features.h>') != ''
_umbriel_jemalloc_deps = []
_umbriel_jemalloc_cpp_args = []

if _umbriel_jemalloc_option.enabled() and not umbriel_is_glibc
  error('jemalloc support requires glibc')
endif

if umbriel_is_glibc
  _umbriel_jemalloc_dep = dependency('jemalloc', required: _umbriel_jemalloc_option)
  if _umbriel_jemalloc_dep.found()
    _umbriel_jemalloc_deps += [_umbriel_jemalloc_dep]
    _umbriel_jemalloc_cpp_args += ['-DUMBRIEL_USE_JEMALLOC=1']
  endif
endif

umbriel_xkbcommon_dep = dependency('xkbcommon', version: '>=1.10.0')
_umbriel_libinput_dep = dependency('libinput', version: '>=1.29')
_umbriel_libeis_dep = dependency('libeis-1.0', version: '>=1.3')
umbriel_pixman_dep = dependency('pixman-1', version: '>=0.43.0')
_umbriel_tomlplusplus_dep = dependency('tomlplusplus')
umbriel_nlohmann_json_dep = dependency('nlohmann_json')
umbriel_cairo_dep = dependency('cairo')
_umbriel_png_dep = dependency('libpng')
_umbriel_pangocairo_dep = dependency('pangocairo')
umbriel_libdrm_dep = dependency('libdrm', version: '>=2.4.129')
_umbriel_libdisplay_info_dep = dependency('libdisplay-info', version: '>=0.3.0')
_umbriel_libudev_dep = dependency('libudev', required: false)
# Optional ICC support: this single lookup feeds both the output characterization
# and umbrielfx's client-ICC evaluation, so -Dumbriel_lcms2=disabled builds an lcms2-free
# tree in which both compile their inert fallbacks.
umbriel_lcms2_dep = dependency('lcms2', required: get_option('umbriel_lcms2'))
umbriel_c_args += ['-DUMBRIEL_HAS_LCMS2=' + umbriel_lcms2_dep.found().to_int().to_string()]
umbriel_native_drm_policy_supported = umbriel_wlr_has_drm_backend and _umbriel_libudev_dep.found()
_umbriel_native_drm_policy_deps = []
if umbriel_native_drm_policy_supported
  _umbriel_native_drm_policy_deps += _umbriel_libudev_dep
endif
umbriel_cpp_args += ['-DUMBRIEL_HAS_NATIVE_DRM_POLICY=' + umbriel_native_drm_policy_supported.to_int().to_string()]

umbriel_cpp_args += umbriel_c_args

_umbriel_input_capture_server_h = custom_target(
  'umbriel-input-capture-v1-server-protocol.h',
  input: '../protocols/wayland/umbriel-input-capture-v1.xml',
  output: 'umbriel-input-capture-v1-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_input_capture_client_h = custom_target(
  'umbriel-input-capture-v1-client-protocol.h',
  input: '../protocols/wayland/umbriel-input-capture-v1.xml',
  output: 'umbriel-input-capture-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_input_capture_protocol_c = custom_target(
  'umbriel-input-capture-v1-protocol.c',
  input: '../protocols/wayland/umbriel-input-capture-v1.xml',
  output: 'umbriel-input-capture-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

_umbriel_global_shortcuts_server_h = custom_target(
  'umbriel-global-shortcuts-v1-server-protocol.h',
  input: '../protocols/wayland/umbriel-global-shortcuts-v1.xml',
  output: 'umbriel-global-shortcuts-v1-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_global_shortcuts_client_h = custom_target(
  'umbriel-global-shortcuts-v1-client-protocol.h',
  input: '../protocols/wayland/umbriel-global-shortcuts-v1.xml',
  output: 'umbriel-global-shortcuts-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
_umbriel_global_shortcuts_protocol_c = custom_target(
  'umbriel-global-shortcuts-v1-protocol.c',
  input: '../protocols/wayland/umbriel-global-shortcuts-v1.xml',
  output: 'umbriel-global-shortcuts-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_screen_capture_client_h = custom_target(
  'umbriel-screen-capture-v1-client-protocol.h',
  input: '../protocols/wayland/umbriel-screen-capture-v1.xml',
  output: 'umbriel-screen-capture-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
_umbriel_screen_capture_server_h = custom_target(
  'umbriel-screen-capture-v1-server-protocol.h',
  input: '../protocols/wayland/umbriel-screen-capture-v1.xml',
  output: 'umbriel-screen-capture-v1-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_screen_capture_protocol_c = custom_target(
  'umbriel-screen-capture-v1-protocol.c',
  input: '../protocols/wayland/umbriel-screen-capture-v1.xml',
  output: 'umbriel-screen-capture-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

_umbriel_capture_scale_server_h = custom_target(
  'umbriel-capture-scale-v1-server-protocol.h',
  input: '../protocols/wayland/umbriel-capture-scale-v1.xml',
  output: 'umbriel-capture-scale-v1-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_capture_scale_client_h = custom_target(
  'umbriel-capture-scale-v1-client-protocol.h',
  input: '../protocols/wayland/umbriel-capture-scale-v1.xml',
  output: 'umbriel-capture-scale-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_capture_scale_protocol_c = custom_target(
  'umbriel-capture-scale-v1-protocol.c',
  input: '../protocols/wayland/umbriel-capture-scale-v1.xml',
  output: 'umbriel-capture-scale-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

_umbriel_output_region_capture_server_h = custom_target(
  'umbriel-output-region-capture-v1-server-protocol.h',
  input: '../protocols/wayland/umbriel-output-region-capture-v1.xml',
  output: 'umbriel-output-region-capture-v1-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_output_region_capture_client_h = custom_target(
  'umbriel-output-region-capture-v1-client-protocol.h',
  input: '../protocols/wayland/umbriel-output-region-capture-v1.xml',
  output: 'umbriel-output-region-capture-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_output_region_capture_protocol_c = custom_target(
  'umbriel-output-region-capture-v1-protocol.c',
  input: '../protocols/wayland/umbriel-output-region-capture-v1.xml',
  output: 'umbriel-output-region-capture-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

_umbriel_toplevel_icon_server_h = custom_target(
  'umbriel-toplevel-icon-v1-server-protocol.h',
  input: '../protocols/wayland/umbriel-toplevel-icon-v1.xml',
  output: 'umbriel-toplevel-icon-v1-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_toplevel_icon_client_h = custom_target(
  'umbriel-toplevel-icon-v1-client-protocol.h',
  input: '../protocols/wayland/umbriel-toplevel-icon-v1.xml',
  output: 'umbriel-toplevel-icon-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_toplevel_icon_protocol_c = custom_target(
  'umbriel-toplevel-icon-v1-protocol.c',
  input: '../protocols/wayland/umbriel-toplevel-icon-v1.xml',
  output: 'umbriel-toplevel-icon-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

# umbrielfx's vendored layer-shell scene helper needs this server header, so it
# is generated before the subdir that consumes it.
umbriel_layer_shell_protocol_h = custom_target(
  'wlr-layer-shell-unstable-v1-protocol.h',
  input: '../protocols/wayland/wlr-layer-shell-unstable-v1.xml',
  output: 'wlr-layer-shell-unstable-v1-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)

# wlroots' layer-shell header includes the generated header by name, so any
# target reaching src/wlr.h needs it generated and on its include path. It lands
# in the Umbriel build directory, which nested targets must include explicitly.
_umbriel_layer_shell_protocol_dep = declare_dependency(
  sources: umbriel_layer_shell_protocol_h,
  include_directories: include_directories('.'),
)

# Off by default: an enabled client opens a listening socket. The probe is
# `___tracy_connected` because the no-op stub still links and records nothing.
umbriel_tracy_dep = dependency('tracy', required: get_option('umbriel_tracy'))
if umbriel_tracy_dep.found()
  if not cpp.has_function(
    '___tracy_connected',
    args: ['-DTRACY_ENABLE', '-DTRACY_ON_DEMAND'],
    prefix: '#include <tracy/TracyC.h>',
    dependencies: umbriel_tracy_dep,
  )
    error('the Tracy client must be built with TRACY_ENABLE=ON and TRACY_ON_DEMAND=ON')
  endif
  # C++ needs the same definitions so both sets of zones share one timeline.
  umbriel_cpp_args += ['-DTRACY_ENABLE', '-DTRACY_ON_DEMAND']
endif

# Umbriel's fork of the wlroots scene graph and renderer. No installed package
# can supply it, so it is never probed for.
subdir('umbrielfx')

# wlroots cursor-shape header pulls enum defs from wayland-protocols.
_umbriel_wayland_protocols_enums = declare_dependency(
  include_directories: include_directories(
    _umbriel_wayland_protocols_dep.get_variable(pkgconfig: 'includedir'),
    is_system: true,
  ),
)

umbriel_layer_shell_client_h = custom_target(
  'wlr-layer-shell-unstable-v1-client-protocol.h',
  input: '../protocols/wayland/wlr-layer-shell-unstable-v1.xml',
  output: 'wlr-layer-shell-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_layer_shell_client_c = custom_target(
  'wlr-layer-shell-unstable-v1-client-protocol.c',
  input: '../protocols/wayland/wlr-layer-shell-unstable-v1.xml',
  output: 'wlr-layer-shell-unstable-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_wlr_data_control_client_h = custom_target(
  'wlr-data-control-unstable-v1-client-protocol.h',
  input: 'protocols/wlr-data-control-unstable-v1.xml',
  output: 'wlr-data-control-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_wlr_data_control_client_c = custom_target(
  'wlr-data-control-unstable-v1-client-protocol.c',
  input: 'protocols/wlr-data-control-unstable-v1.xml',
  output: 'wlr-data-control-unstable-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_ext_data_control_client_h = custom_target(
  'ext-data-control-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/ext-data-control/ext-data-control-v1.xml',
  output: 'ext-data-control-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_ext_data_control_client_c = custom_target(
  'ext-data-control-v1-client-protocol.c',
  input: wayland_protocols_dir / 'staging/ext-data-control/ext-data-control-v1.xml',
  output: 'ext-data-control-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_foreign_toplevel_client_h = custom_target(
  'wlr-foreign-toplevel-management-unstable-v1-client-protocol.h',
  input: '../protocols/wayland/wlr-foreign-toplevel-management-unstable-v1.xml',
  output: 'wlr-foreign-toplevel-management-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_foreign_toplevel_client_c = custom_target(
  'wlr-foreign-toplevel-management-unstable-v1-client-protocol.c',
  input: '../protocols/wayland/wlr-foreign-toplevel-management-unstable-v1.xml',
  output: 'wlr-foreign-toplevel-management-unstable-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_xdg_shell_client_h = custom_target(
  'xdg-shell-client-protocol.h',
  input: wayland_protocols_dir / 'stable/xdg-shell/xdg-shell.xml',
  output: 'xdg-shell-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_xdg_shell_client_c = custom_target(
  'xdg-shell-client-protocol.c',
  input: wayland_protocols_dir / 'stable/xdg-shell/xdg-shell.xml',
  output: 'xdg-shell-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

_umbriel_toplevel_drag_xml = wayland_protocols_dir / 'staging/xdg-toplevel-drag/xdg-toplevel-drag-v1.xml'
_umbriel_toplevel_drag_server_h = custom_target(
  'xdg-toplevel-drag-v1-server-protocol.h',
  input: _umbriel_toplevel_drag_xml,
  output: 'xdg-toplevel-drag-v1-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_toplevel_drag_client_h = custom_target(
  'xdg-toplevel-drag-v1-client-protocol.h',
  input: _umbriel_toplevel_drag_xml,
  output: 'xdg-toplevel-drag-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_toplevel_drag_c = custom_target(
  'xdg-toplevel-drag-v1-protocol.c',
  input: _umbriel_toplevel_drag_xml,
  output: 'xdg-toplevel-drag-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

_umbriel_pointer_gestures_server_h = custom_target(
  'pointer-gestures-unstable-v1-server-protocol.h',
  input: wayland_protocols_dir / 'unstable/pointer-gestures/pointer-gestures-unstable-v1.xml',
  output: 'pointer-gestures-unstable-v1-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)

_umbriel_pointer_warp_xml = wayland_protocols_dir / 'staging/pointer-warp/pointer-warp-v1.xml'
_umbriel_pointer_warp_server_h = custom_target(
  'pointer-warp-v1-server-protocol.h',
  input: _umbriel_pointer_warp_xml,
  output: 'pointer-warp-v1-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_pointer_warp_client_h = custom_target(
  'pointer-warp-v1-client-protocol.h',
  input: _umbriel_pointer_warp_xml,
  output: 'pointer-warp-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_pointer_warp_protocol_c = custom_target(
  'pointer-warp-v1-protocol.c',
  input: _umbriel_pointer_warp_xml,
  output: 'pointer-warp-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_text_input_client_h = custom_target(
  'text-input-unstable-v3-client-protocol.h',
  input: '../protocols/wayland/text-input-unstable-v3.xml',
  output: 'text-input-unstable-v3-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_text_input_client_c = custom_target(
  'text-input-unstable-v3-client-protocol.c',
  input: '../protocols/wayland/text-input-unstable-v3.xml',
  output: 'text-input-unstable-v3-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_legacy_decoration_client_h = custom_target(
  'server-decoration-client-protocol.h',
  input: 'protocols/server-decoration.xml',
  output: 'server-decoration-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_legacy_decoration_client_c = custom_target(
  'server-decoration-client-protocol.c',
  input: 'protocols/server-decoration.xml',
  output: 'server-decoration-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_xdg_decoration_client_h = custom_target(
  'xdg-decoration-unstable-v1-client-protocol.h',
  input: wayland_protocols_dir / 'unstable/xdg-decoration/xdg-decoration-unstable-v1.xml',
  output: 'xdg-decoration-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_xdg_decoration_client_c = custom_target(
  'xdg-decoration-unstable-v1-client-protocol.c',
  input: wayland_protocols_dir / 'unstable/xdg-decoration/xdg-decoration-unstable-v1.xml',
  output: 'xdg-decoration-unstable-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_xdg_activation_client_h = custom_target(
  'xdg-activation-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/xdg-activation/xdg-activation-v1.xml',
  output: 'xdg-activation-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_xdg_activation_client_c = custom_target(
  'xdg-activation-v1-client-protocol.c',
  input: wayland_protocols_dir / 'staging/xdg-activation/xdg-activation-v1.xml',
  output: 'xdg-activation-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_xdg_toplevel_tag_client_h = custom_target(
  'xdg-toplevel-tag-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/xdg-toplevel-tag/xdg-toplevel-tag-v1.xml',
  output: 'xdg-toplevel-tag-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_xdg_toplevel_tag_client_c = custom_target(
  'xdg-toplevel-tag-v1-client-protocol.c',
  input: wayland_protocols_dir / 'staging/xdg-toplevel-tag/xdg-toplevel-tag-v1.xml',
  output: 'xdg-toplevel-tag-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_xdg_toplevel_icon_client_h = custom_target(
  'xdg-toplevel-icon-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/xdg-toplevel-icon/xdg-toplevel-icon-v1.xml',
  output: 'xdg-toplevel-icon-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_xdg_toplevel_icon_client_c = custom_target(
  'xdg-toplevel-icon-v1-client-protocol.c',
  input: wayland_protocols_dir / 'staging/xdg-toplevel-icon/xdg-toplevel-icon-v1.xml',
  output: 'xdg-toplevel-icon-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_xdg_dialog_client_h = custom_target(
  'xdg-dialog-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/xdg-dialog/xdg-dialog-v1.xml',
  output: 'xdg-dialog-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_xdg_dialog_client_c = custom_target(
  'xdg-dialog-v1-client-protocol.c',
  input: wayland_protocols_dir / 'staging/xdg-dialog/xdg-dialog-v1.xml',
  output: 'xdg-dialog-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_xdg_foreign_client_h = custom_target(
  'xdg-foreign-unstable-v2-client-protocol.h',
  input: wayland_protocols_dir / 'unstable/xdg-foreign/xdg-foreign-unstable-v2.xml',
  output: 'xdg-foreign-unstable-v2-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_xdg_foreign_client_c = custom_target(
  'xdg-foreign-unstable-v2-client-protocol.c',
  input: wayland_protocols_dir / 'unstable/xdg-foreign/xdg-foreign-unstable-v2.xml',
  output: 'xdg-foreign-unstable-v2-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_content_type_client_h = custom_target(
  'content-type-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/content-type/content-type-v1.xml',
  output: 'content-type-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_content_type_client_c = custom_target(
  'content-type-v1-client-protocol.c',
  input: wayland_protocols_dir / 'staging/content-type/content-type-v1.xml',
  output: 'content-type-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_color_management_client_h = custom_target(
  'color-management-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/color-management/color-management-v1.xml',
  output: 'color-management-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_color_management_client_c = custom_target(
  'color-management-v1-client-protocol.c',
  input: wayland_protocols_dir / 'staging/color-management/color-management-v1.xml',
  output: 'color-management-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_tearing_control_client_h = custom_target(
  'tearing-control-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/tearing-control/tearing-control-v1.xml',
  output: 'tearing-control-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_tearing_control_client_c = custom_target(
  'tearing-control-v1-client-protocol.c',
  input: wayland_protocols_dir / 'staging/tearing-control/tearing-control-v1.xml',
  output: 'tearing-control-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

_umbriel_color_management_server_h = custom_target(
  'color-management-v1-server-protocol.h',
  input: wayland_protocols_dir / 'staging/color-management/color-management-v1.xml',
  output: 'color-management-v1-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
_umbriel_color_management_server_c = custom_target(
  'color-management-v1-server-protocol.c',
  input: wayland_protocols_dir / 'staging/color-management/color-management-v1.xml',
  output: 'color-management-v1-server-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)
_umbriel_ext_background_effect_xml = wayland_protocols_dir / 'staging/ext-background-effect/ext-background-effect-v1.xml'
_umbriel_overview_search_xml = files('../protocols/wayland/umbriel-overview-search-v1.xml')
_umbriel_overview_search_server_h = custom_target(
  'umbriel-overview-search-v1-server-protocol.h',
  input: _umbriel_overview_search_xml,
  output: 'umbriel-overview-search-v1-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
_umbriel_overview_search_server_c = custom_target(
  'umbriel-overview-search-v1-server-protocol.c',
  input: _umbriel_overview_search_xml,
  output: 'umbriel-overview-search-v1-server-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)
_umbriel_shell_material_xml = files('../protocols/wayland/umbriel-shell-material-v1.xml')
_umbriel_shell_material_server_h = custom_target(
  'umbriel-shell-material-v1-server-protocol.h',
  input: _umbriel_shell_material_xml,
  output: 'umbriel-shell-material-v1-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_shell_material_client_h = custom_target(
  'umbriel-shell-material-v1-client-protocol.h',
  input: _umbriel_shell_material_xml,
  output: 'umbriel-shell-material-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_shell_material_server_c = custom_target(
  'umbriel-shell-material-v1-server-protocol.c',
  input: _umbriel_shell_material_xml,
  output: 'umbriel-shell-material-v1-server-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)
_umbriel_ext_background_effect_server_h = custom_target(
  'ext-background-effect-v1-server-protocol.h',
  input: _umbriel_ext_background_effect_xml,
  output: 'ext-background-effect-v1-server-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
_umbriel_ext_background_effect_server_c = custom_target(
  'ext-background-effect-v1-server-protocol.c',
  input: _umbriel_ext_background_effect_xml,
  output: 'ext-background-effect-v1-server-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)
umbriel_ext_background_effect_client_h = custom_target(
  'ext-background-effect-v1-client-protocol.h',
  input: _umbriel_ext_background_effect_xml,
  output: 'ext-background-effect-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_ext_background_effect_client_c = custom_target(
  'ext-background-effect-v1-client-protocol.c',
  input: _umbriel_ext_background_effect_xml,
  output: 'ext-background-effect-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

_umbriel_xdg_output_server_h = custom_target(
  'xdg-output-unstable-v1-protocol.h',
  input: wayland_protocols_dir / 'unstable/xdg-output/xdg-output-unstable-v1.xml',
  output: 'xdg-output-unstable-v1-protocol.h',
  command: [wayland_scanner, 'server-header', '@INPUT@', '@OUTPUT@'],
)
_umbriel_xdg_output_server_c = custom_target(
  'xdg-output-unstable-v1-protocol.c',
  input: wayland_protocols_dir / 'unstable/xdg-output/xdg-output-unstable-v1.xml',
  output: 'xdg-output-unstable-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_viewporter_client_h = custom_target(
  'viewporter-client-protocol.h',
  input: wayland_protocols_dir / 'stable/viewporter/viewporter.xml',
  output: 'viewporter-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_viewporter_client_c = custom_target(
  'viewporter-protocol.c',
  input: wayland_protocols_dir / 'stable/viewporter/viewporter.xml',
  output: 'viewporter-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_fractional_scale_client_h = custom_target(
  'fractional-scale-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/fractional-scale/fractional-scale-v1.xml',
  output: 'fractional-scale-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_fractional_scale_client_c = custom_target(
  'fractional-scale-v1-protocol.c',
  input: wayland_protocols_dir / 'staging/fractional-scale/fractional-scale-v1.xml',
  output: 'fractional-scale-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_linux_dmabuf_client_h = custom_target(
  'linux-dmabuf-v1-client-protocol.h',
  input: wayland_protocols_dir / 'stable/linux-dmabuf/linux-dmabuf-v1.xml',
  output: 'linux-dmabuf-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_linux_dmabuf_client_c = custom_target(
  'linux-dmabuf-v1-protocol.c',
  input: wayland_protocols_dir / 'stable/linux-dmabuf/linux-dmabuf-v1.xml',
  output: 'linux-dmabuf-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_linux_drm_syncobj_client_h = custom_target(
  'linux-drm-syncobj-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/linux-drm-syncobj/linux-drm-syncobj-v1.xml',
  output: 'linux-drm-syncobj-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_linux_drm_syncobj_client_c = custom_target(
  'linux-drm-syncobj-v1-protocol.c',
  input: wayland_protocols_dir / 'staging/linux-drm-syncobj/linux-drm-syncobj-v1.xml',
  output: 'linux-drm-syncobj-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_ext_image_capture_source_client_h = custom_target(
  'ext-image-capture-source-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/ext-image-capture-source/ext-image-capture-source-v1.xml',
  output: 'ext-image-capture-source-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)

umbriel_ext_image_capture_source_client_c = custom_target(
  'ext-image-capture-source-v1-protocol.c',
  input: wayland_protocols_dir / 'staging/ext-image-capture-source/ext-image-capture-source-v1.xml',
  output: 'ext-image-capture-source-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_ext_image_copy_capture_client_h = custom_target(
  'ext-image-copy-capture-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml',
  output: 'ext-image-copy-capture-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)

umbriel_ext_image_copy_capture_client_c = custom_target(
  'ext-image-copy-capture-v1-client-protocol.c',
  input: wayland_protocols_dir / 'staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml',
  output: 'ext-image-copy-capture-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_ext_foreign_toplevel_list_client_h = custom_target(
  'ext-foreign-toplevel-list-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/ext-foreign-toplevel-list/ext-foreign-toplevel-list-v1.xml',
  output: 'ext-foreign-toplevel-list-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_ext_foreign_toplevel_list_protocol_c = custom_target(
  'ext-foreign-toplevel-list-v1-protocol.c',
  input: wayland_protocols_dir / 'staging/ext-foreign-toplevel-list/ext-foreign-toplevel-list-v1.xml',
  output: 'ext-foreign-toplevel-list-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_idle_inhibit_client_h = custom_target(
  'idle-inhibit-unstable-v1-client-protocol.h',
  input: wayland_protocols_dir / 'unstable/idle-inhibit/idle-inhibit-unstable-v1.xml',
  output: 'idle-inhibit-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_idle_inhibit_client_c = custom_target(
  'idle-inhibit-unstable-v1-protocol.c',
  input: wayland_protocols_dir / 'unstable/idle-inhibit/idle-inhibit-unstable-v1.xml',
  output: 'idle-inhibit-unstable-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)
umbriel_constraint_client_protocols = []
foreach _umbriel_protocol : ['pointer-constraints', 'relative-pointer', 'pointer-gestures']
  _umbriel_protocol_xml = wayland_protocols_dir / 'unstable' / _umbriel_protocol / (_umbriel_protocol + '-unstable-v1.xml')
  _umbriel_constraint_client_h = custom_target(
    _umbriel_protocol + '-unstable-v1-client-protocol.h',
    input: _umbriel_protocol_xml,
    output: _umbriel_protocol + '-unstable-v1-client-protocol.h',
    command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
  )
  umbriel_generated_headers += _umbriel_constraint_client_h
  umbriel_constraint_client_protocols += _umbriel_constraint_client_h
  umbriel_constraint_client_protocols += custom_target(
    _umbriel_protocol + '-unstable-v1-protocol.c',
    input: _umbriel_protocol_xml,
    output: _umbriel_protocol + '-unstable-v1-protocol.c',
    command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
  )
endforeach

umbriel_keyboard_shortcuts_inhibit_client_h = custom_target(
  'keyboard-shortcuts-inhibit-unstable-v1-client-protocol.h',
  input: wayland_protocols_dir / 'unstable/keyboard-shortcuts-inhibit/keyboard-shortcuts-inhibit-unstable-v1.xml',
  output: 'keyboard-shortcuts-inhibit-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_keyboard_shortcuts_inhibit_client_c = custom_target(
  'keyboard-shortcuts-inhibit-unstable-v1-protocol.c',
  input: wayland_protocols_dir / 'unstable/keyboard-shortcuts-inhibit/keyboard-shortcuts-inhibit-unstable-v1.xml',
  output: 'keyboard-shortcuts-inhibit-unstable-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)
umbriel_ext_idle_notify_client_h = custom_target(
  'ext-idle-notify-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/ext-idle-notify/ext-idle-notify-v1.xml',
  output: 'ext-idle-notify-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_ext_idle_notify_client_c = custom_target(
  'ext-idle-notify-v1-protocol.c',
  input: wayland_protocols_dir / 'staging/ext-idle-notify/ext-idle-notify-v1.xml',
  output: 'ext-idle-notify-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_ext_session_lock_client_h = custom_target(
  'ext-session-lock-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/ext-session-lock/ext-session-lock-v1.xml',
  output: 'ext-session-lock-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_ext_session_lock_client_c = custom_target(
  'ext-session-lock-v1-protocol.c',
  input: wayland_protocols_dir / 'staging/ext-session-lock/ext-session-lock-v1.xml',
  output: 'ext-session-lock-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_security_context_client_h = custom_target(
  'security-context-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/security-context/security-context-v1.xml',
  output: 'security-context-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_security_context_client_c = custom_target(
  'security-context-v1-protocol.c',
  input: wayland_protocols_dir / 'staging/security-context/security-context-v1.xml',
  output: 'security-context-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_output_mgmt_client_h = custom_target(
  'wlr-output-management-unstable-v1-client-protocol.h',
  input: '../protocols/wayland/wlr-output-management-unstable-v1.xml',
  output: 'wlr-output-management-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_output_mgmt_client_c = custom_target(
  'wlr-output-management-unstable-v1-protocol.c',
  input: '../protocols/wayland/wlr-output-management-unstable-v1.xml',
  output: 'wlr-output-management-unstable-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_virtual_pointer_client_h = custom_target(
  'wlr-virtual-pointer-unstable-v1-client-protocol.h',
  input: '../protocols/wayland/wlr-virtual-pointer-unstable-v1.xml',
  output: 'wlr-virtual-pointer-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_virtual_pointer_client_c = custom_target(
  'wlr-virtual-pointer-unstable-v1-protocol.c',
  input: '../protocols/wayland/wlr-virtual-pointer-unstable-v1.xml',
  output: 'wlr-virtual-pointer-unstable-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_virtual_keyboard_client_h = custom_target(
  'virtual-keyboard-unstable-v1-client-protocol.h',
  input: '../protocols/wayland/virtual-keyboard-unstable-v1.xml',
  output: 'virtual-keyboard-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_virtual_keyboard_client_c = custom_target(
  'virtual-keyboard-unstable-v1-protocol.c',
  input: '../protocols/wayland/virtual-keyboard-unstable-v1.xml',
  output: 'virtual-keyboard-unstable-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_input_method_client_h = custom_target(
  'input-method-unstable-v2-client-protocol.h',
  input: 'protocols/input-method-unstable-v2.xml',
  output: 'input-method-unstable-v2-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_input_method_client_c = custom_target(
  'input-method-unstable-v2-protocol.c',
  input: 'protocols/input-method-unstable-v2.xml',
  output: 'input-method-unstable-v2-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_ext_workspace_client_h = custom_target(
  'ext-workspace-v1-client-protocol.h',
  input: wayland_protocols_dir / 'staging/ext-workspace/ext-workspace-v1.xml',
  output: 'ext-workspace-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
umbriel_ext_workspace_client_c = custom_target(
  'ext-workspace-v1-protocol.c',
  input: wayland_protocols_dir / 'staging/ext-workspace/ext-workspace-v1.xml',
  output: 'ext-workspace-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

umbriel_generated_headers += [
  _umbriel_input_capture_server_h,
  umbriel_input_capture_client_h,
  _umbriel_global_shortcuts_server_h,
  umbriel_global_shortcuts_client_h,
  umbriel_screen_capture_client_h,
  _umbriel_screen_capture_server_h,
  _umbriel_capture_scale_server_h,
  umbriel_capture_scale_client_h,
  _umbriel_output_region_capture_server_h,
  umbriel_output_region_capture_client_h,
  _umbriel_toplevel_icon_server_h,
  umbriel_toplevel_icon_client_h,
  umbriel_layer_shell_protocol_h,
  umbriel_layer_shell_client_h,
  umbriel_wlr_data_control_client_h,
  umbriel_ext_data_control_client_h,
  umbriel_foreign_toplevel_client_h,
  umbriel_xdg_shell_client_h,
  _umbriel_toplevel_drag_server_h,
  umbriel_toplevel_drag_client_h,
  _umbriel_pointer_gestures_server_h,
  _umbriel_pointer_warp_server_h,
  umbriel_pointer_warp_client_h,
  umbriel_text_input_client_h,
  umbriel_legacy_decoration_client_h,
  umbriel_xdg_decoration_client_h,
  umbriel_xdg_activation_client_h,
  umbriel_xdg_toplevel_tag_client_h,
  umbriel_xdg_toplevel_icon_client_h,
  umbriel_xdg_dialog_client_h,
  umbriel_xdg_foreign_client_h,
  umbriel_content_type_client_h,
  umbriel_color_management_client_h,
  umbriel_tearing_control_client_h,
  _umbriel_color_management_server_h,
  _umbriel_overview_search_server_h,
  _umbriel_shell_material_server_h,
  umbriel_shell_material_client_h,
  _umbriel_ext_background_effect_server_h,
  umbriel_ext_background_effect_client_h,
  _umbriel_xdg_output_server_h,
  umbriel_viewporter_client_h,
  umbriel_fractional_scale_client_h,
  umbriel_linux_dmabuf_client_h,
  umbriel_linux_drm_syncobj_client_h,
  umbriel_ext_image_capture_source_client_h,
  umbriel_ext_image_copy_capture_client_h,
  umbriel_ext_foreign_toplevel_list_client_h,
  umbriel_idle_inhibit_client_h,
  umbriel_keyboard_shortcuts_inhibit_client_h,
  umbriel_ext_idle_notify_client_h,
  umbriel_ext_session_lock_client_h,
  umbriel_security_context_client_h,
  umbriel_output_mgmt_client_h,
  umbriel_virtual_pointer_client_h,
  umbriel_virtual_keyboard_client_h,
  umbriel_input_method_client_h,
  umbriel_ext_workspace_client_h,
]

# Logic with no dependency on the compositor: string parsing and layout geometry. Built once and linked by both the
# compositor and the tests, so a test never recompiles a translation unit. Keep this list free of anything needing
# umbrielfx, pango, or a running server.
_umbriel_pure_sources = files(
  'src/config/change.cpp',
  'src/config/resolve_layout.cpp',
  'src/config/resolve_outputs.cpp',
  'src/config/resolve_rules.cpp',
  'src/config/resolve_workspaces.cpp',
  'src/config/action_args.cpp',
  'src/config/action_parse.cpp',
  'src/config/action_specs.cpp',
  'src/config/chord.cpp',
  'src/config/default_keybinds.cpp',
  'src/config/effect_actions.cpp',
  'src/config/screenshot_options.cpp',
  'src/config/value_parse.cpp',
  'src/core/ipc_commands.cpp',
  'src/config/section.cpp',
  'src/config/effects.cpp',
  'src/input/hot_edge.cpp',
  'src/input/lid_state.cpp',
  'src/input/dwell.cpp',
  'src/input/modifier_tap.cpp',
  'src/core/swipe_tracker.cpp',
  'src/input/keyboard_layout.cpp',
  'src/input/keyboard_leds.cpp',
  'src/input/keyboard_state.cpp',
  'src/input/input_capture_geometry.cpp',
  'src/input/surface_layouts.cpp',
  'src/input/shortcuts_inhibit.cpp',
  'src/input/shortcut_keysym.cpp',
  'src/config/global_shortcut_trigger.cpp',
  'src/input/xcursor_matcher.cpp',
  'src/layout/layout.cpp',
  'src/scene/ssd_frame_geometry.cpp',
  'src/layout/layout_motion.cpp',
  'src/layout/column_stack.cpp',
  'src/layout/strip_geometry.cpp',
  'src/layout/strip_scroll.cpp',
  'src/layout/scrolling.cpp',
  'src/layout/scrolling_resize.cpp',
  'src/layout/scrolling_snapshot.cpp',
  'src/layout/dwindle.cpp',
  'src/layout/master.cpp',
  'src/layout/master_areas.cpp',
  'src/layout/master_geometry.cpp',
  'src/layout/master_resize.cpp',
  'src/layout/stacking.cpp',
  'src/output/direction.cpp',
  'src/core/output_identity.cpp',
  'src/output/greeter_layout.cpp',
  'src/output/enable_overrides.cpp',
  'src/output/format_sequence.cpp',
  'src/output/gamma_transition.cpp',
  'src/output/mode_selection.cpp',
  'src/output/cursor_plane_pace.cpp',
  'src/output/allocator_policy.cpp',
  'src/server/drm_policy.cpp',
  'src/scene/cheatsheet_rows.cpp',
  'src/scene/effect_selection.cpp',
  'src/overview/shortcut_labels.cpp',
  'src/overview/spread_geometry.cpp',
  'src/scene/border_ring.cpp',
  'src/view/effects_rules.cpp',
  'src/view/floating.cpp',
  'src/config/window_region.cpp',
  'src/view/drag_physics.cpp',
  'src/view/popup_constraint.cpp',
)

if umbriel_build_xwayland
  _umbriel_pure_sources += files(
    'src/xwayland/wm_icon.cpp',
    'src/xwayland/xsettings.cpp',
  )
endif

_umbriel_pure_deps = [
  umbriel_wlroots_dep,
  umbriel_xkbcommon_dep,
  umbrielfx_dep,
  _umbriel_tomlplusplus_dep,
  _umbriel_layer_shell_protocol_dep,
]

_umbriel_pure = static_library(
  'umbriel-pure',
  _umbriel_pure_sources,
  include_directories: include_directories('src', '../protocols'),
  c_args: umbriel_c_args,
  cpp_args: umbriel_cpp_args,
  override_options: umbriel_options,
  dependencies: _umbriel_pure_deps,
)

# What a test needs to use the pure layer: the library, the include root, and
# the dependencies its headers pull in (umbrielfx for the border ring's corner radii).
umbriel_pure_dep = declare_dependency(
  link_with: _umbriel_pure,
  include_directories: include_directories('src'),
  dependencies: _umbriel_pure_deps,
)

# The compositor itself. main.cpp is deliberately not here: everything lives in a library so a test can link any of it without re-listing or recompiling sources,
# and the executable is just an entry point.
_umbriel_core_sources = files(
  'src/core/animated_color.cpp',
  'src/core/animated_value.cpp',
  'src/core/animation_transition.cpp',
  'src/core/application_scope.cpp',
  'src/core/client_pid.cpp',
  'src/core/curve_parse.cpp',
  'src/core/easing.cpp',
  'src/core/monotonic_easing.cpp',
  'src/core/spring.cpp',
  'src/scene/effect_registry.cpp',
  'src/scene/effect_cadence.cpp',
  'src/scene/output_effects.cpp',
  'src/core/fdlimit.cpp',
  'src/core/log.cpp',
  'src/core/private_state_file.cpp',
  'src/core/scheduling.cpp',
  'src/config/config.cpp',
  'src/config/fields.cpp',
  'src/config/fields_animation.cpp',
  'src/config/fields_drm.cpp',
  'src/config/fields_effects.cpp',
  'src/config/fields_general.cpp',
  'src/config/fields_input.cpp',
  'src/config/fields_keybinds.cpp',
  'src/config/global_shortcuts.cpp',
  'src/config/fields_layout.cpp',
  'src/config/fields_output.cpp',
  'src/config/fields_rules.cpp',
  'src/config/action_request.cpp',
  'src/config/store.cpp',
  'src/config/config_merge.cpp',
  'src/config/overrides.cpp',
  'src/config/config_watcher.cpp',
  'src/config/schema.cpp',
  'src/scene/background_effect.cpp',
  'src/server/backend_manager.cpp',
  'src/server/buffer_protocols.cpp',
  'src/server/drm_lease.cpp',
  'src/output/allocator.cpp',
  'src/output/display_gpu_allocators.cpp',
  'src/output/render_device.cpp',
  'src/server/renderer_recovery.cpp',
  'src/view/activation.cpp',
  'src/server/server.cpp',
  'src/scene/overlays.cpp',
  'src/scene/desktop_chrome.cpp',
  'src/server/permission_prompt.cpp',
  'src/server/permissions.cpp',
  'src/scene/scene_roots.cpp',
  'src/server/config_reload.cpp',
  'src/server/server_events.cpp',
  'src/server/capture_scale_protocol.cpp',
  'src/server/output_region_capture_protocol.cpp',
  'src/view/toplevel_icon_protocol.cpp',
  'src/core/animation_clock.cpp',
  'src/core/seat_focus.cpp',
  'src/focus/focus_manager.cpp',
  'src/focus/hit_test.cpp',
  'src/focus/hover_raise.cpp',
  'src/layer/layer_surfaces.cpp',
  'src/scene/desktop_output.cpp',
  'src/scene/desktop_outputs.cpp',
  'src/server/application_launcher.cpp',
  'src/server/session_runtime.cpp',
  'src/view/capture_sessions.cpp',
  'src/view/client_frames.cpp',
  'src/scene/close_snapshots.cpp',
  'src/server/client_policy.cpp',
  'src/server/lock_controller.cpp',
  'src/server/session_isolation.cpp',
  'src/output/output_topology.cpp',
  'src/output/output_transaction.cpp',
  'src/output/boundary_frames.cpp',
  'src/output/capture_frames.cpp',
  'src/output/configured_state.cpp',
  'src/output/cursor_plane.cpp',
  'src/output/desktop_frame.cpp',
  'src/output/frame_retry.cpp',
  'src/output/layer_arrangement.cpp',
  'src/output/output_color.cpp',
  'src/output/output_content.cpp',
  'src/output/output_settings.cpp',
  'src/output/presentation_plot.cpp',
  'src/output/presentation_policy.cpp',
  'src/output/scanout_observer.cpp',
  'src/output/scratch_retirement.cpp',
  'src/server/dmabuf_implicit_barrier.cpp',
  'src/server/syncobj_acquire_barrier.cpp',
  'src/server/syncobj_bufferless_commit.cpp',
  'src/server/syncobj_superseded_release.cpp',
  'src/server/syncobj_unmap_release.cpp',
  'src/server/action_dispatcher.cpp',
  'src/server/actions.cpp',
  'src/server/server_input.cpp',
  'src/server/server_output.cpp',
  'src/server/server_view.cpp',
  'src/server/actions/capture.cpp',
  'src/server/actions/effects.cpp',
  'src/server/actions/focus.cpp',
  'src/server/actions/input.cpp',
  'src/server/actions/layout.cpp',
  'src/server/actions/navigation.cpp',
  'src/server/actions/outputs.cpp',
  'src/server/actions/overview.cpp',
  'src/server/actions/scratchpads.cpp',
  'src/server/actions/session.cpp',
  'src/server/actions/targets.cpp',
  'src/server/actions/windows.cpp',
  'src/server/actions/workspaces.cpp',
  'src/server/clipboard_image.cpp',
  'src/server/screenshot.cpp',
  'src/server/screenshot_capture.cpp',
  'src/server/screenshot_encoder.cpp',
  'src/server/screenshot_job.cpp',
  'src/server/screenshot_protocol.cpp',
  'src/server/screenshot_request.cpp',
  'src/server/screenshot_worker.cpp',
  'src/scene/capture_overlay.cpp',
  'src/scene/color_pick.cpp',
  'src/scene/color_picker_overlay.cpp',
  'src/scene/dmabuf_readback.cpp',
  'src/scene/region_overlay.cpp',
  'src/scene/screenshot_selection.cpp',
  'src/view/effect_selections.cpp',
  'src/output/output.cpp',
  'src/output/session_handoff.cpp',
  'src/output/scanout_surface.cpp',
  'src/output/output_zoom.cpp',
  'src/output/panel_profile.cpp',
  'src/output/hdr_metadata.cpp',
  'src/output/colorimetry.cpp',
  'src/output/color_manager.cpp',
  'src/output/icc_creator.cpp',
  'src/output/image_description.cpp',
  'src/output/parametric_creator.cpp',
  'src/output/protocol_color_description.cpp',
  'src/input/seat.cpp',
  'src/input/bindings.cpp',
  'src/input/capture_approvals.cpp',
  'src/input/capture_devices.cpp',
  'src/input/capture_session.cpp',
  'src/input/client_cursor.cpp',
  'src/input/client_gesture.cpp',
  'src/input/drop_zone_preview.cpp',
  'src/input/dwell_input.cpp',
  'src/input/frame_controls.cpp',
  'src/input/hit_rules.cpp',
  'src/input/hot_zones.cpp',
  'src/input/hover_focus.cpp',
  'src/input/input_activity.cpp',
  'src/input/key_router.cpp',
  'src/input/keyboards.cpp',
  'src/input/pointer_buttons.cpp',
  'src/input/pointer_constraints.cpp',
  'src/input/pointer_devices.cpp',
  'src/input/pointer_focus.cpp',
  'src/input/pointer_grab.cpp',
  'src/input/pointer_hit.cpp',
  'src/input/pointer_warp_protocol.cpp',
  'src/input/shortcuts_inhibitors.cpp',
  'src/input/strip_pan.cpp',
  'src/input/switches.cpp',
  'src/input/tablet_devices.cpp',
  'src/input/tablet_tools.cpp',
  'src/input/tiled_edges.cpp',
  'src/input/touch_devices.cpp',
  'src/input/touch_points.cpp',
  'src/input/wheel_input.cpp',
  'src/input/window_drag.cpp',
  'src/input/window_move.cpp',
  'src/input/window_resize.cpp',
  'src/input/toplevel_drag.cpp',
  'src/input/keyboard.cpp',
  'src/input/system_keymap.cpp',
  'src/input/text_input.cpp',
  'src/input/cursor.cpp',
  'src/input/gestures.cpp',
  'src/input/cursor_image.cpp',
  'src/input/drag_edge_scroll.cpp',
  'src/view/view.cpp',
  'src/view/alone_effects.cpp',
  'src/view/animation_rules.cpp',
  'src/view/capture_protection.cpp',
  'src/view/drag_presentation.cpp',
  'src/view/effect_bindings.cpp',
  'src/view/floating_geometry.cpp',
  'src/view/floating_region.cpp',
  'src/view/floating_size.cpp',
  'src/view/focus_chrome.cpp',
  'src/view/foreign_toplevel.cpp',
  'src/view/fullscreen_state.cpp',
  'src/view/lifecycle_fade.cpp',
  'src/view/maximize_state.cpp',
  'src/view/minimize_state.cpp',
  'src/view/opening_configure.cpp',
  'src/view/opening_placement.cpp',
  'src/view/opening_rules.cpp',
  'src/view/rule_destination.cpp',
  'src/view/rule_effects.cpp',
  'src/view/scene_stacking.cpp',
  'src/view/shell_role.cpp',
  'src/view/surface_content.cpp',
  'src/view/view_blur.cpp',
  'src/view/view_icon.cpp',
  'src/view/view_motion.cpp',
  'src/view/view_opacity.cpp',
  'src/view/window_activation.cpp',
  'src/view/window_placement.cpp',
  'src/view/window_presentation.cpp',
  'src/view/window_rules.cpp',
  'src/view/window_snapshots.cpp',
  'src/view/xdg_role.cpp',
  'src/view/decoration.cpp',
  'src/view/effects.cpp',
  'src/view/presentation.cpp',
  'src/view/registry.cpp',
  'src/view/idle_inhibitors.cpp',
  'src/input/input_capture.cpp',
  'src/input/input_capture_permissions.cpp',
  'src/input/global_shortcuts.cpp',
  'src/input/global_shortcuts_bridge.cpp',
  'src/input/global_shortcuts_controller.cpp',
  'src/input/global_shortcuts_input.cpp',
  'src/input/global_shortcuts_store.cpp',
  'src/core/file_transfer.cpp',
  'src/core/process.cpp',
  'src/core/process_syscall.cpp',
  'src/core/sd_bus.cpp',
  'src/view/view_capture.cpp',
  'src/view/view_attachment.cpp',
  'src/view/view_chrome.cpp',
  'src/view/popup.cpp',
  'src/view/window_protocols.cpp',
  'src/layer/layer_surface.cpp',
  'src/layer/material/backing.cpp',
  'src/layer/material/group.cpp',
  'src/layer/material/join.cpp',
  'src/layer/material/mask.cpp',
  'src/layer/material/material.cpp',
  'src/layer/material/outline.cpp',
  'src/layer/material/protocol.cpp',
  'src/layer/material/region.cpp',
  'src/layer/material/shell_material.cpp',
  'src/layer/material/stack.cpp',
  'src/layer/material/surface.cpp',
  'src/scene/color_description.cpp',
  'src/scene/surface_colors.cpp',
  'src/scene/glass_shape.cpp',
  'src/scene/surface_blur.cpp',
  'src/scene/surface_shape.cpp',
  'src/scene/update_batch.cpp',
  'src/scene/hint_rect.cpp',
  'src/scene/border_rect.cpp',
  'src/scene/surface_shadow.cpp',
  'src/scene/config_banner.cpp',
  'src/scene/quit_confirm.cpp',
  'src/scene/cheatsheet.cpp',
  'src/scene/text_buffer.cpp',
  'src/scene/shortcut_approval.cpp',
  'src/scene/cairo_buffer.cpp',
  'src/scene/title_bar_icon.cpp',
  'src/scene/tab_bar.cpp',
  'src/scene/ssd_frame.cpp',
  'src/scene/tab_bar_style.cpp',
  'src/scene/tab_label_cache.cpp',
  'src/lock/greeter_process.cpp',
  'src/lock/locked_hint.cpp',
  'src/lock/session_lock.cpp',
  'src/overview/overview.cpp',
  'src/overview/card.cpp',
  'src/overview/card_badge.cpp',
  'src/overview/card_controls.cpp',
  'src/overview/card_drag.cpp',
  'src/overview/card_miniature.cpp',
  'src/overview/desktop_mirrors.cpp',
  'src/overview/filmstrip_navigation.cpp',
  'src/overview/filmstrip_pointer.cpp',
  'src/overview/hidden_desktop.cpp',
  'src/overview/output_presentation.cpp',
  'src/overview/preview_hits.cpp',
  'src/overview/preview_metrics.cpp',
  'src/overview/preview_nodes.cpp',
  'src/overview/shortcut_badges.cpp',
  'src/overview/stage.cpp',
  'src/overview/workspace_background.cpp',
  'src/overview/workspace_strip.cpp',
  'src/overview/zoom.cpp',
  'src/overview/search.cpp',
  'src/overview/app_icons.cpp',
  'src/overview/switcher.cpp',
  'src/overview/window_mirror.cpp',
  'src/overview/surface_mirror.cpp',
  'src/overview/spread.cpp',
  'src/workspace/column_extents.cpp',
  'src/workspace/displaced_home.cpp',
  'src/workspace/drop_target.cpp',
  'src/workspace/floating_arrangement.cpp',
  'src/workspace/floating_stack.cpp',
  'src/workspace/focus_memory.cpp',
  'src/workspace/named_columns.cpp',
  'src/workspace/scratchpad.cpp',
  'src/workspace/scratchpad_away.cpp',
  'src/workspace/scratchpad_backdrop.cpp',
  'src/workspace/scratchpad_fades.cpp',
  'src/workspace/scratchpad_focus.cpp',
  'src/workspace/scratchpad_geometry.cpp',
  'src/workspace/scratchpad_pads.cpp',
  'src/workspace/scratchpad_returns.cpp',
  'src/workspace/scratchpad_roster.cpp',
  'src/workspace/switch_transition.cpp',
  'src/workspace/tab_presenter.cpp',
  'src/workspace/tile_cover.cpp',
  'src/workspace/tile_projection.cpp',
  'src/workspace/view_constraints.cpp',
  'src/workspace/window_commands.cpp',
  'src/workspace/window_focus.cpp',
  'src/workspace/window_resize.cpp',
  'src/workspace/window_transfer.cpp',
  'src/workspace/workspace.cpp',
  'src/workspace/workspace_commands.cpp',
  'src/workspace/workspace_context.cpp',
  'src/workspace/workspace_displacement.cpp',
  'src/workspace/workspace_group.cpp',
  'src/workspace/workspace_handle.cpp',
  'src/workspace/workspace_home.cpp',
  'src/workspace/workspace_inventory.cpp',
  'src/workspace/workspace_layouts.cpp',
  'src/workspace/workspace_occupancy.cpp',
  'src/workspace/workspace_order.cpp',
  'src/workspace/workspace_protocol.cpp',
  'src/workspace/workspace_reflow.cpp',
  'src/workspace/workspace_slide.cpp',
  'src/workspace/workspace_snapshots.cpp',
  'src/workspace/workspace_trees.cpp',
  'src/cli/ipc_client.cpp',
  'src/cli/ipc_print.cpp',
  'src/cli/complete.cpp',
  'src/cli/completion_script.cpp',
  'src/server/event_pacer.cpp',
  'src/server/ipc.cpp',
  'src/server/ipc/config_commands.cpp',
  'src/server/ipc/connection.cpp',
  'src/server/ipc/desktop_snapshots.cpp',
  'src/server/ipc/display_report.cpp',
  'src/server/ipc/frame_waits.cpp',
  'src/server/ipc/handlers.cpp',
  'src/server/ipc/live_effect_inputs.cpp',
  'src/server/ipc/output_commands.cpp',
  'src/server/ipc/permission_commands.cpp',
  'src/server/ipc/session_snapshots.cpp',
  'src/server/ipc/subscriptions.cpp',
  'src/server/ipc/transport.cpp',
  'src/output/output_preview.cpp',
)

if _umbriel_build_harness
  _umbriel_core_sources += files('src/server/ipc/harness_commands.cpp')
endif

if umbriel_build_xwayland
  _umbriel_core_sources += files(
    'src/input/eis.cpp',
    'src/input/eis_socket.cpp',
    'src/view/xwayland_role.cpp',
    'src/xwayland/frame_extents.cpp',
    'src/xwayland/managed_geometry.cpp',
    'src/xwayland/outputs.cpp',
    'src/xwayland/primary.cpp',
    'src/xwayland/shape.cpp',
    'src/xwayland/unmanaged.cpp',
    'src/xwayland/window.cpp',
    'src/xwayland/x11_text.cpp',
    'src/xwayland/xwayland.cpp',
  )
endif

# The ICC characterization unit has two shapes: lcms2 parsing, or an inert
# fallback that reports "ICC unsupported" (mirroring umbrielfx's color_fallback).
if umbriel_lcms2_dep.found()
  _umbriel_core_sources += files('src/output/colorimetry_icc_lcms2.cpp')
else
  _umbriel_core_sources += files('src/output/colorimetry_icc_fallback.cpp')
endif

_umbriel_core_deps = [
  shell_completion_dep,
  _umbriel_libeis_dep,
  umbrielfx_dep,
  umbriel_wlroots_dep,
  umbriel_wayland_server_dep,
  umbriel_wayland_client_dep,
  _umbriel_wayland_protocols_enums,
  umbriel_xkbcommon_dep,
  _umbriel_libinput_dep,
  umbriel_pixman_dep,
  _umbriel_tomlplusplus_dep,
  umbriel_cairo_dep,
  _umbriel_png_dep,
  _umbriel_pangocairo_dep,
  umbriel_libdrm_dep,
  _umbriel_libdisplay_info_dep,
  _umbriel_native_drm_policy_deps,
  umbriel_nlohmann_json_dep,
  _umbriel_layer_shell_protocol_dep,
]
if umbriel_build_xwayland
  _umbriel_core_deps += _umbriel_xcb_deps
endif
if umbriel_lcms2_dep.found()
  _umbriel_core_deps += umbriel_lcms2_dep
endif

_umbriel_core = static_library(
  'umbriel-core',
  _umbriel_core_sources + [
    _umbriel_input_capture_server_h,
    umbriel_input_capture_protocol_c,
    _umbriel_global_shortcuts_server_h,
    _umbriel_global_shortcuts_protocol_c,
    _umbriel_screen_capture_server_h,
    umbriel_screen_capture_protocol_c,
    _umbriel_capture_scale_server_h,
    umbriel_capture_scale_protocol_c,
    _umbriel_output_region_capture_server_h,
    umbriel_output_region_capture_protocol_c,
    umbriel_ext_image_capture_source_client_c,
    _umbriel_toplevel_icon_server_h,
    umbriel_toplevel_icon_protocol_c,
    umbriel_ext_foreign_toplevel_list_protocol_c,
    _umbriel_toplevel_drag_server_h,
    umbriel_toplevel_drag_c,
    _umbriel_pointer_gestures_server_h,
    _umbriel_pointer_warp_server_h,
    umbriel_pointer_warp_protocol_c,
    umbriel_xdg_shell_client_c,
    _umbriel_color_management_server_h,
    _umbriel_color_management_server_c,
    _umbriel_ext_background_effect_server_h,
    _umbriel_ext_background_effect_server_c,
    _umbriel_overview_search_server_h,
    _umbriel_overview_search_server_c,
    _umbriel_shell_material_server_h,
    umbriel_shell_material_server_c,
    _umbriel_xdg_output_server_h,
    _umbriel_xdg_output_server_c,
  ],
  include_directories: include_directories('src', '../protocols'),
  link_with: _umbriel_pure,
  c_args: umbriel_c_args,
  cpp_args: umbriel_cpp_args,
  override_options: umbriel_options,
  dependencies: _umbriel_core_deps,
)

# A test over compositor code links this and nothing else. It is far heavier than umbriel_pure_dep (umbrielfx, pango, cairo), so prefer the pure layer wherever the
# code under test allows it.
umbriel_core_dep = declare_dependency(
  link_with: _umbriel_core,
  include_directories: include_directories('src'),
  dependencies: _umbriel_core_deps,
)

# build_info.cpp is the only unit compiled against the generated revision header
# and the version define, and it stays out of umbriel_core so a new commit
# rebuilds one small object and relinks the compositor instead of the library
# every test links.
umbriel_exe = executable(
  'umbriel',
  ['src/main.cpp', 'src/core/build_info.cpp', _umbriel_git_revision_h],
  override_options: umbriel_options,
  cpp_args: umbriel_cpp_args + _umbriel_jemalloc_cpp_args + ['-DUMBRIEL_VERSION="' + meson.project_version() + '"'],
  dependencies: [umbriel_core_dep] + _umbriel_jemalloc_deps,
  install: true,
  install_tag: 'umbriel',
)

# Loads themed icons outside the compositor, which must not stall or crash on an icon file.
_umbriel_app_icon = executable('umbriel-app-icon', 'app_icon/main.cpp',
  dependencies: [toolkit_dep, pollen_desktop_ipc_dep],
  cpp_args: pollen_cpp_args,
  install: true,
  install_dir: get_option('libexecdir'),
  install_rpath: toolkit_install_dir,
  install_tag: 'umbriel',
)

# Unit tests and the harness clients check.sh drives.
if build_tests
  subdir('tests')
  alias_target('unit-tests', umbriel_unit_test_targets)
  alias_target('harness-clients', umbriel_harness_client_targets, _umbriel_app_icon)
endif

install_data(
  '../brand/logo/umbriel.svg',
  install_dir: get_option('datadir') / 'icons/hicolor/scalable/apps',
  install_tag: 'umbriel',
)
install_data(
  'data/umbriel.desktop',
  install_dir: get_option('datadir') / 'wayland-sessions',
  install_tag: 'umbriel',
)

_umbriel_session_config = configuration_data()
_umbriel_session_config.set('UMBRIEL_INIT', _umbriel_init_system)
_umbriel_session_config.set('UMBRIEL_DEFAULT_CONFIG', _umbriel_data_dir / 'umbriel/config.toml')
_umbriel_session_config.set(
  'UMBRIEL_EXECUTABLE',
  get_option('prefix') / get_option('bindir') / 'umbriel',
)
configure_file(
  input: 'data/start-umbriel.in',
  output: 'start-umbriel',
  configuration: _umbriel_session_config,
  install: true,
  install_dir: get_option('bindir'),
  install_tag: 'umbriel',
  install_mode: 'rwxr-xr-x',
)
install_symlink(
  'start-umbriel-desktop',
  pointing_to: 'start-umbriel',
  install_dir: get_option('bindir'),
  install_tag: 'umbriel',
)
if build_tests
  _umbriel_test_launchers = {}
  foreach _umbriel_init_mode : ['all', 'systemd', 'dinit', 'none']
    _umbriel_test_session_config = configuration_data()
    _umbriel_test_session_config.set('UMBRIEL_EXECUTABLE', '/bin/sh')
    _umbriel_test_session_config.set('UMBRIEL_DEFAULT_CONFIG', '/test data/umbriel/config.toml')
    _umbriel_test_session_config.set('UMBRIEL_INIT', _umbriel_init_mode)
    _umbriel_test_launchers += {
      _umbriel_init_mode: configure_file(
        input: 'data/start-umbriel.in',
        output: 'test-start-umbriel-' + _umbriel_init_mode,
        configuration: _umbriel_test_session_config,
      ),
    }
  endforeach
  test(
    'session-launcher',
    find_program('bash'),
    suite: 'umbriel',
    args: [files('tests/session_launcher.sh'), _umbriel_test_launchers['all']],
  )
  test(
    'session-packaging',
    find_program('python3'),
    suite: 'umbriel',
    args: [
      files('tests/session_packaging.py'),
      meson.project_build_root(),
      _umbriel_init_system,
      _umbriel_test_launchers['all'],
      _umbriel_test_launchers['systemd'],
      _umbriel_test_launchers['dinit'],
      _umbriel_test_launchers['none'],
    ],
  )
endif
if _umbriel_systemd_session_services
  configure_file(
    input: 'data/umbriel.service.in',
    output: 'umbriel.service',
    configuration: _umbriel_session_config,
    install_dir: get_option('prefix') / 'lib' / 'systemd' / 'user',
    install_tag: 'umbriel',
  )
  install_data(
    'data/umbriel-session.target',
    'data/umbriel-shutdown.target',
    install_dir: get_option('prefix') / 'lib' / 'systemd' / 'user',
    install_tag: 'umbriel',
  )
endif
if _umbriel_dinit_session_services
  install_data(
    'data/dinit/umbriel',
    install_dir: get_option('prefix') / 'lib' / 'dinit.d' / 'user',
    install_tag: 'umbriel',
  )
  install_data(
    'data/dinit/umbriel-session',
    install_dir: get_option('prefix') / 'lib' / 'dinit.d' / 'user',
    install_tag: 'umbriel',
  )
endif

install_data(
  'examples/config.toml',
  install_dir: get_option('datadir') / 'umbriel',
  install_tag: 'umbriel',
)
# Bundled effect presets: each directory holds the preset's shader and an
# effect.toml that defines it without selecting it. Users include the TOML and
# select the name.
foreach _umbriel_effect : ['animation/reveal', 'animation/squash', 'animation/workspace_wipe', 'border/pulse', 'border/audio', 'backdrop/glass', 'backdrop/liquid-glass', 'window/scanlines', 'screen/vignette', 'cursor/glow', 'cursor/trail', 'cursor/trail-path']
  install_data(
    'examples/effects' / _umbriel_effect / 'shader.glsl',
    'examples/effects' / _umbriel_effect / 'effect.toml',
    install_dir: get_option('datadir') / 'umbriel' / 'effects' / _umbriel_effect,
    install_tag: 'umbriel',
  )
endforeach
