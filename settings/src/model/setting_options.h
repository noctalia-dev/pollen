#pragma once

#include "catalog/catalog.h"
#include "pollen-desktop-ipc/client.h"

namespace pollen {
  class Model;

  // What a choice offers right now, with the label of each value.
  struct SettingOptions {
    StringList values, labels;
    std::size_t selected = 0;
  };
  // The current value is always among them, even when it is no longer available.
  SettingOptions settingOptions(const Model& model, const Setting& s, const desktop::ipc::RecordingInputs& inputs);
} // namespace pollen
