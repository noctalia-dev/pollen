#pragma once

#include "core/files/file_chooser.h"
#include "render/scene/node.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

class Renderer;

namespace pollen {
  struct Setting;
  class PickerDialog;

  namespace parts {
    float selectWidth(Renderer& renderer, const std::vector<std::string>& labels, float maximum, float leading = 0);
    // Installed themes by label, with the system default first. `custom` adds an entry for a theme that isn't listed.
    std::unique_ptr<Node> themeField(
        Renderer& renderer, const std::map<std::string, std::string>& themes, const std::string& current,
        bool inherited, float width, bool active, std::function<void(const std::string&)> apply,
        std::function<void()> custom = {}
    );
    std::unique_ptr<Node> colorField(
        PickerDialog& picker, std::string title, const std::string& current, float width, bool active,
        std::function<void(const std::string&)> apply, Renderer* fit = nullptr, bool hexOnly = false,
        bool allowCustom = true, std::string emptyLabel = {}
    );
    // A text field for a path or a glyph name, with a button that opens the picker for it.
    std::unique_ptr<Node> pickerField(
        const Setting& field, const std::string& value, float width, bool active,
        std::function<void(const std::string&)> apply, std::function<void()> pick
    );
    FileChooser::Options imageChooserOptions(std::string title, std::filesystem::path start);
    FileChooser::Options folderChooserOptions(std::string title, const std::string& path);
    // What a file chooser for `field` offers, starting from its current `path`.
    FileChooser::Options pathChooserOptions(const Setting& field, const std::string& path);
  } // namespace parts
} // namespace pollen
