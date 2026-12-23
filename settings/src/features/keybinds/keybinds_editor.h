#pragma once

#include "app/notice.h"
#include "dialogs/dialogs.h"
#include "features/keybinds/keybinds.h"
#include "model/model.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>

class Flex;
class InputArea;
class Node;
class ScrollView;

namespace pollen {

  struct KeybindsHost {
    Model& model;
    Dialogs& dialogs;
    std::function<void(std::size_t)> removeKeybind;
    std::function<std::unique_ptr<Node>(const std::string&, float, bool, std::function<void(const std::string&)>)>
        scratchpadSelect;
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

    void addList(Flex& content, float contentWidth);
    void edit(std::optional<std::size_t> index);

    void setFilter(std::string filter) {
      m_filter = std::move(filter);
      m_group = "All";
    }

  private:
    enum class View { Recorder, Text, PressActions, ReleaseActions };

    Dialog dialog();
    Dialog actionDialog();
    void save();
    void returnFromPicker(const ActionInfo* action = nullptr);
    void addEditor(ScrollView& body, float width);
    void addFields(ScrollView& body, float width);
    void addSubmapChoice(Flex& line, SubmapField field, std::string& value, float width);

    KeybindsHost m_host;
    std::string m_group = "All";
    std::string m_filter;
    std::optional<std::size_t> m_index;
    Keybind m_draft;
    View m_view = View::Recorder;
    bool m_showAdvanced = false;
    std::string m_actionCategory;
  };
} // namespace pollen
