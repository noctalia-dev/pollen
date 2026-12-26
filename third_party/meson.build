# Vendored libraries, one copy for the repository. -Dsystem_libraries=true uses the
# system copies instead; a library without a pkg-config file is found by its header.
if get_option('toolkit_libdir') == ''
  if get_option('system_libraries')
    if not cpp.has_header('wuffs-v0.4.c')
      error('system_libraries is set but wuffs-v0.4.c was not found')
    endif
    # Up to alpha.9, JPEGs decode with red and blue swapped at the right edge.
    _wuffs_version = cpp.get_define('WUFFS_VERSION_STRING', prefix: '#include "wuffs-v0.4.c"').strip('"').split('+')[0]
    if _wuffs_version.startswith('0.4.0-alpha.') and _wuffs_version.version_compare('<0.4.0-alpha.10')
      error('system_libraries needs Wuffs 0.4.0-alpha.10 or newer')
    endif
    wuffs_dep = declare_dependency()
  else
    wuffs_dep = declare_dependency(include_directories: include_directories('wuffs', is_system: true))
  endif
endif

if build_desktop
  _luau_sources = files(
    'luau/Common/src/BytecodeWire.cpp',
    'luau/Common/src/StringUtils.cpp',
    'luau/Common/src/TimeTrace.cpp',
    'luau/Ast/src/Allocator.cpp',
    'luau/Ast/src/Ast.cpp',
    'luau/Ast/src/Confusables.cpp',
    'luau/Ast/src/Cst.cpp',
    'luau/Ast/src/Lexer.cpp',
    'luau/Ast/src/Location.cpp',
    'luau/Ast/src/Parser.cpp',
    'luau/Ast/src/PrettyPrinter.cpp',
    'luau/Bytecode/src/BytecodeBuilder.cpp',
    'luau/Bytecode/src/BytecodeGraph.cpp',
    'luau/Compiler/src/BuiltinFolding.cpp',
    'luau/Compiler/src/Builtins.cpp',
    'luau/Compiler/src/Compiler.cpp',
    'luau/Compiler/src/ConstantFolding.cpp',
    'luau/Compiler/src/CostModel.cpp',
    'luau/Compiler/src/lcode.cpp',
    'luau/Compiler/src/TableShape.cpp',
    'luau/Compiler/src/Types.cpp',
    'luau/Compiler/src/ValueTracking.cpp',
    'luau/VM/src/lapi.cpp',
    'luau/VM/src/laux.cpp',
    'luau/VM/src/lbaselib.cpp',
    'luau/VM/src/lbitlib.cpp',
    'luau/VM/src/lbuffer.cpp',
    'luau/VM/src/lbuflib.cpp',
    'luau/VM/src/lbuiltins.cpp',
    'luau/VM/src/lcorolib.cpp',
    'luau/VM/src/ldblib.cpp',
    'luau/VM/src/ldebug.cpp',
    'luau/VM/src/ldo.cpp',
    'luau/VM/src/lfunc.cpp',
    'luau/VM/src/lgc.cpp',
    'luau/VM/src/lgcdebug.cpp',
    'luau/VM/src/linit.cpp',
    'luau/VM/src/lintlib.cpp',
    'luau/VM/src/lclass.cpp',
    'luau/VM/src/lclasslib.cpp',
    'luau/VM/src/lmathlib.cpp',
    'luau/VM/src/lmem.cpp',
    'luau/VM/src/lnumprint.cpp',
    'luau/VM/src/lobject.cpp',
    'luau/VM/src/loslib.cpp',
    'luau/VM/src/lperf.cpp',
    'luau/VM/src/lstate.cpp',
    'luau/VM/src/lstring.cpp',
    'luau/VM/src/lstrlib.cpp',
    'luau/VM/src/ltable.cpp',
    'luau/VM/src/ltablib.cpp',
    'luau/VM/src/ltm.cpp',
    'luau/VM/src/ludata.cpp',
    'luau/VM/src/lutf8lib.cpp',
    'luau/VM/src/lvector.cpp',
    'luau/VM/src/lveclib.cpp',
    'luau/VM/src/lvmexecute.cpp',
    'luau/VM/src/lvmload.cpp',
    'luau/VM/src/lvmutils.cpp',
  )
  _luau_includes = include_directories(
    'luau/Ast/include',
    'luau/Bytecode/include',
    'luau/Common/include',
    'luau/Compiler/include',
    'luau/VM/include',
    is_system: true,
  )
  _luau_lib = static_library('luau', _luau_sources,
    include_directories: _luau_includes,
    cpp_args: ['-w', '-O2'],
  )
  luau_dep = declare_dependency(
    include_directories: _luau_includes,
    link_with: _luau_lib,
  )
endif
