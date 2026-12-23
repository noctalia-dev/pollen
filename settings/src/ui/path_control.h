#pragma once

#include "core/files/file_chooser.h"
#include "render/scene/node.h"

#include <functional>
#include <memory>
#include <string>

namespace pollen {
  struct Setting;

  namespace parts {
    std::unique_ptr<Node> pathControl(
        const Setting& field, const std::string& path, float width, bool active,
        std::function<void(const std::string&)> apply, std::function<void()> browse
    );
    // What a file chooser for `field` offers, starting from its current `path`.
    FileChooser::Options pathChooserOptions(const Setting& field, const std::string& path);
  } // namespace parts
} // namespace pollen
