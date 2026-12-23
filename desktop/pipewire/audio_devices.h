#pragma once

#include "pollen-desktop-ipc/audio.h"

#include <span>

struct AudioNode;
struct AudioState;

std::vector<pollen::desktop::ipc::audio::Device>
audioDevices(std::span<const AudioNode> nodes, std::uint32_t defaultId);
bool matchesAudioDevice(const AudioState& state, const pollen::desktop::ipc::audio::Request& request);
