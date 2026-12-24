#pragma once

#include "core/files/file_chooser.h"
#include "pollen-desktop-ipc/gtk.h"
#include "render/scene/node.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

class Renderer;

namespace pollen {
  struct Setting;
  class PickerDialog;

  namespace parts {
    float selectWidth(Renderer& renderer, const std::vector<std::string>& labels, float maximum, float leading = 0);
    std::unique_ptr<Node> gtkThemeField(
        Renderer& renderer, const desktop::ipc::gtk::Catalog& catalog, const std::string& current, float width,
        bool active, std::function<void(const std::string&)> apply
    );
    std::unique_ptr<Node> colorField(
        PickerDialog& picker, std::string title, const std::string& current, float width, bool active,
        std::function<void(const std::string&)> apply, Renderer* fit = nullptr, bool hexOnly = false
    );
    // A text field for a path or a glyph name, with a button that opens the picker for it.
    std::unique_ptr<Node> pickerField(
        const Setting& field, const std::string& value, float width, bool active,
        std::function<void(const std::string&)> apply, std::function<void()> pick
    );
    // What a file chooser for `field` offers, starting from its current `path`.
    FileChooser::Options pathChooserOptions(const Setting& field, const std::string& path);
  } // namespace parts
} // namespace pollen
