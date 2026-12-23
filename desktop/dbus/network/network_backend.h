#pragma once

#include <memory>

class INetworkService;
class SystemBus;

// Picks the network backend for this system; null when none can be created.
std::unique_ptr<INetworkService> createNetworkService(SystemBus& bus);
