# Vendored libraries, one copy for the repository. -Dsystem_libraries=true uses the
# system copies instead; a library without a pkg-config file is found by its header.
if get_option('system_libraries')
  if not cc.has_header('wuffs-v0.4.c')
    error('system_libraries is set but wuffs-v0.4.c was not found')
  endif
  wuffs_dep = declare_dependency()
else
  wuffs_dep = declare_dependency(include_directories: include_directories('wuffs', is_system: true))
endif
