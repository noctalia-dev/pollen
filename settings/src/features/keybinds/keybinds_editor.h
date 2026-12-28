#pragma once

#include "app/notice.h"
#include "dialogs/dialogs.h"
#include "features/keybinds/keybinds.h"
#include "model/model.h"

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>

class Flex;
class InputArea;
class Node;
class ScrollView;

namespace pollen {

  struct PageHost;
  struct ShortcutGroup;
  class SettingControls;

  struct KeybindsHost {
    Model& model;
    Dialogs& dialogs;
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void()> clearFeedback;
    std::function<void()> requestBody;
    std::function<void()> requestLayout;
    std::function<void(InputArea*)> setFocus;
    std::function<bool()> saveUmbriel;
  };

  class KeybindsEditor {
  public:
    enum class SubmapField { Active, After, Action };

    explicit KeybindsEditor(KeybindsHost host);

    void addList(Flex& content, const PageHost& page, SettingControls& controls);
    void edit(std::optional<std::size_t> index);

    bool desktop = false;

    void setFilter(std::string filter, std::string_view settingId) {
      desktop = settingId.starts_with("keybinds.");
      if (desktop) {
        m_desktopFilter.clear();
      } else {
        m_filter = std::move(filter);
      }
    }

  private:
    enum class View { Editor, PressActions, ReleaseActions };

    void addGlobalShortcuts(
        Flex& content, float contentWidth, const ShortcutGroup& group, std::span<const std::size_t> indices
    );
    Dialog dialog();
    Dialog actionDialog();
    void remove(std::size_t index, std::string_view target = {});
    void save();
    void returnFromPicker(const ActionInfo* action = nullptr);
    void addEditor(ScrollView& body, float width);
    void addFields(ScrollView& body, float width);
    void addTriggerInput(Flex& line, float width);
    void addTriggerRecorder(Flex& line, float width);
    void addActionField(ScrollView& body, Flex& group, bool release, float width);
    void addSubmapChoice(Flex& line, SubmapField field, std::string& value, float width);

    KeybindsHost m_host;
    std::set<std::string> m_expanded;
    std::string m_desktopFilter;
    std::string m_filter;
    std::optional<std::size_t> m_index;
    Keybind m_draft;
    View m_view = View::Editor;
    bool m_typeTrigger = false;
    bool m_typeCommands = false;
    bool m_showAdvanced = false;
    std::string m_actionCategory;
  };
} // namespace pollen
