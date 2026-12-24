#pragma once

class Bar;
class WaylandConnection;
class ConfigService;
class IpcService;

// Binds the bar-* commands and dock-cycle. Every reference must outlive `ipc`'s handlers.
void registerBarIpc(IpcService& ipc, Bar& bar, const ConfigService& config, const WaylandConnection& wayland);
