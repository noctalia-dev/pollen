# Pollen: one Meson project builds the whole repository.
#
# Each component is a directory added below with subdir(). A program gets a
# feature option in meson.options. Build the toolkit for programs that use it.
#
# Variable names: a component's outputs start with its directory name
# (toolkit_dep). Variables used inside a single meson.build start with an
# underscore and that name (_toolkit_sources), because every subdir() shares
# this project's variable namespace. Vendored libraries in third_party/ are
# named after the library (wuffs_dep).
#
# Every installed file carries install_tag with the name of the package that ships it
# (install_tag: 'pollen-toolkit'), so a split package installs its part of one build with
# `meson install --tags <package>`.
project('pollen', ['c', 'cpp'],
  version: files('VERSION'),
  meson_version: '>=1.1',
  default_options: [
    'cpp_std=c++23',
    'cpp_extensions=false',
    # Warnings come from pollen_cpp_args on Pollen's own targets, so vendored code stays quiet.
    'warning_level=0',
    # A new compiler warning must not break distribution builds; `just configure` passes -Dwerror=true.
    'werror=false',
    'b_ndebug=if-release',
  ],
)

cc = meson.get_compiler('c')
cpp = meson.get_compiler('cpp')

# libc++ needs an opt-in flag for its experimental library parts; libstdc++ exposes them unconditionally.
is_libcxx = cpp.get_define('_LIBCPP_VERSION', prefix: '#include <version>') != ''
if is_libcxx
  add_project_arguments('-fexperimental-library', language: 'cpp')
  add_project_link_arguments('-lc++experimental', language: 'cpp')
endif

# Standard library assertions outside release builds: an inverted std::clamp bound or an
# out-of-range index aborts during development instead of misbehaving silently.
if get_option('buildtype') != 'release'
  if is_libcxx
    add_project_arguments('-D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_EXTENSIVE', language: 'cpp')
  else
    add_project_arguments('-D_GLIBCXX_ASSERTIONS', language: 'cpp')
  endif
endif

# Every Pollen target compiles with these. PipeWire's pkg-config forces the two -fno-strict-*
# flags on its users, so all targets use them and follow the same rules.
pollen_cpp_args = [
  '-Wall', '-Wextra', '-Wno-missing-field-initializers', '-Wpedantic', '-Wconversion', '-Wshadow',
  '-fno-strict-aliasing', '-fno-strict-overflow',
]

sanitize = get_option('b_sanitize') != 'none'

# Test executables are defined unless -Dtests=disabled and build only for `meson test`,
# so a plain build compiles just the programs and libraries.
build_tests = get_option('tests').allowed()

build_umbriel = get_option('umbriel').allowed()
build_portal = get_option('portal').allowed()
build_portal_picker = build_portal and get_option('portal_picker')
build_calculator = get_option('calculator').allowed()
build_settings = get_option('settings').allowed()
build_desktop = get_option('desktop').allowed()
if build_desktop or get_option('session').allowed()
  desktop_recovery_codes = import('keyval').load('protocols/pollen-desktop-ipc/recovery.ini')
endif
build_luciole = get_option('luciole').allowed()
pinentry_assuan_dep = dependency('libassuan', required: get_option('pinentry'), include_type: 'system')
pinentry_error_dep = dependency('gpg-error', required: get_option('pinentry'), include_type: 'system')
build_pinentry = pinentry_assuan_dep.found() and pinentry_error_dep.found()
greeter_pam_dep = dependency('pam', required: get_option('greeter'))
build_greeter = greeter_pam_dep.found()
if not build_greeter and get_option('greeter_init') != 'none'
  error('greeter_init requires Pollen Greeter. Enable -Dgreeter=enabled and install the PAM development files.')
endif
pam_service = get_option('pam_service')
_pam_name = pam_service.replace('-', '_').replace('.', '_').replace('+', '_')
if pam_service in ['', '.', '..'] or _pam_name != _pam_name.underscorify()
  error('pam_service must be a service name, not a path (letters, digits, _, -, + and . only)')
endif

generated_headers = []
build_toolkit = (get_option('toolkit') or build_settings or build_desktop or build_greeter
                 or build_luciole or build_pinentry or build_calculator or build_portal_picker or build_umbriel)
if build_toolkit or build_portal
  wayland_scanner = find_program('wayland-scanner')
  wayland_protocols_dir = dependency('wayland-protocols').get_variable('pkgdatadir')
endif

if build_toolkit
  if get_option('toolkit_libdir') == '' or build_desktop
    subdir('third_party')
  endif
  subdir('toolkit')
  generated_headers += toolkit_protocol_headers
endif

build_desktop_ipc = (build_settings or build_desktop or build_greeter or build_pinentry or build_calculator
                     or build_umbriel)
if build_desktop_ipc or build_portal
  subdir('protocols/ipc')
endif

if build_desktop_ipc
  subdir('protocols/pollen-desktop-ipc')
endif

if build_settings or build_desktop or build_pinentry or build_portal
  subdir('protocols/umbriel-ipc')
endif

if build_desktop or build_umbriel or build_luciole
  subdir('protocols/shell-completion')
endif

if build_umbriel
  if meson.version().version_compare('>=1.3')
    subdir('umbriel')
    generated_headers += umbriel_generated_headers
  else
    error('Building Umbriel requires Meson 1.3 or newer')
  endif
endif

if build_portal
  subdir('portal')
  generated_headers += portal_protocol_headers
endif

if build_calculator
  subdir('calculator')
endif

if build_settings
  subdir('settings')
  generated_headers += settings_protocol_headers
endif

if build_desktop
  subdir('desktop')
  generated_headers += desktop_protocol_headers
  # Desktop launches Settings from the build tree. Both use the current toolkit and source translations.
  alias_target('desktop-runtime', pollen_desktop_exe, build_settings ? [pollen_settings_exe] : [])
endif

if build_greeter
  subdir('greeter')
  generated_headers += greeter_protocol_headers
endif

if build_pinentry
  subdir('pinentry')
endif

if build_luciole
  subdir('luciole')
  generated_headers += luciole_protocol_headers
endif

if get_option('session').allowed()
  subdir('session')
endif

# Generated headers clang-tidy needs before it can parse the sources (`just lint`).
if generated_headers.length() > 0
  alias_target('generated-headers', generated_headers)
endif
