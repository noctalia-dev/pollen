#pragma once

#include "core/files/file_chooser.h"
#include "render/scene/node.h"

#include <functional>
#include <memory>
#include <string>

namespace pollen {
  struct Setting;

  namespace parts {
    // A text field for a path or a glyph name, with a button that opens the picker for it.
    std::unique_ptr<Node> pickerField(
        const Setting& field, const std::string& value, float width, bool active,
        std::function<void(const std::string&)> apply, std::function<void()> pick
    );
    // What a file chooser for `field` offers, starting from its current `path`.
    FileChooser::Options pathChooserOptions(const Setting& field, const std::string& path);
  } // namespace parts
} // namespace pollen
