#pragma once

#include "app/page_host.h"
#include "dialogs/picker_dialog.h"
#include "features/apps/associations.h"
#include "features/apps/startup.h"
#include "features/palettes/palette_picker.h"
#include "features/templates/template_picker.h"
#include "model/model.h"
#include "render/scene/node.h"

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class FileChooser;
class Flex;

namespace pollen {
  struct SettingControlsHost {
    PickerDialog& pickerDialog;
    FileChooser& fileChooser;
    // Closes an open menu and drops focus before another window takes over.
    std::function<void()> releaseInput;
    std::function<void(Flex&)> addBarSections;
    std::function<void(Flex&)> addEmptySpaceActions;
    std::function<void(Flex&, const Setting&)> addHomeLayout;
    std::function<std::unique_ptr<Node>(const apps::Application&, float size)> appIcon;
    std::function<void(std::string key, std::string title, Association target)> chooseApp;
    // A setting that illustrations depict changed.
    std::function<void()> previewChanged;
  };

  // Shows settings as rows of controls and stores what the user picks.
  class SettingControls {
  public:
    SettingControls(PageHost page, SettingControlsHost host);

    // `nested` adds the groups to the card `content` sits on instead of giving each its own.
    void addSections(
        Flex& content, const std::vector<const Setting*>& all, bool nested = false,
        std::unique_ptr<Node> reset = nullptr
    );
    void addSettingRows(Flex& rows, const std::vector<const Setting*>& fields);
    std::unique_ptr<Node> settingRow(const Setting& s);
    std::unique_ptr<Node> control(const Setting& s);
    void addListEditor(Flex& content, const Setting& s);
    // Marks the row a search result opened.
    void markHighlight(Flex& line, const Setting& s);

    bool controlEnabled(const Setting& s) const;
    void change(const Setting& s, const Value& value);
    void openFilePicker(const Setting& field, std::function<void(const std::string&)> choose = {});

    // Forgets the entry being added to the list `field`, or to any list.
    void closeListPicker(std::string_view field = {});

  private:
    std::unique_ptr<Node> toggleRow(std::span<const Setting* const> fields);
    // The title and description of a setting, with a reset button when its own value can be dropped.
    std::unique_ptr<Flex> settingCopy(const Setting& s);
    // An installed theme, with the system default first.
    std::unique_ptr<Node> themeControl(const Setting& s, float width, bool active);
    std::unique_ptr<Node> choiceControl(const Setting& s, float rowWidth, float width, bool active);
    // All displays, the active one or a selection, stored in two settings.
    std::unique_ptr<Node> displayTargetControl(const Setting& s, float width, bool active);
    // Rebuilds the row or rule field that shows `field`.
    void refreshControl(const Setting& field);
    void setColor(const Setting& field, const std::string& value);
    void saveStartupCommand(const Setting& field, startup::Command command);
    void openGlyphPicker(const Setting& field);
    // Stores a path or glyph name, typed or picked.
    void applyPicked(const Setting& field, const std::string& value);

    PageHost m_page;
    SettingControlsHost m_host;
    PalettePicker m_palettes;
    TemplatePicker m_templates;
    std::string m_listPicker, m_newListItem; // The list being added to, and the entry chosen for it.
  };
} // namespace pollen
