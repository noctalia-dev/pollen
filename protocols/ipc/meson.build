_ipc_transport = static_library('ipc-transport', 'exchange.cpp', cpp_args: pollen_cpp_args)
ipc_transport_dep = declare_dependency(
  include_directories: include_directories('..'),
  link_with: _ipc_transport,
)
