#pragma once

#include "app/notice.h"
#include "features/shortcuts/shortcuts.h"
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
  struct Location;

  struct BindingsHost {
    Model& model;
    std::function<void(Location)> navigate;
    std::function<void(std::size_t)> removeShortcut;
    std::function<std::unique_ptr<Node>(const std::string&, float, bool, std::function<void(const std::string&)>)>
        scratchpadSelect;
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void()> clearFeedback;
    std::function<void()> requestBody;
    std::function<void()> requestLayout;
    std::function<void(InputArea*)> setFocus;
    std::function<void()> stashTabFocus;
    std::function<void()> clearFocus;
    std::function<void()> closePicker;
    std::function<bool()> saveUmbriel;
    std::function<void(std::string focusKey)> openShortcutModal;
    std::function<void(bool manual)> setEditorMode;
    std::function<void(bool release)> openActionPicker;
    std::function<bool()> manualMode;
    std::function<bool()> releasePicker;
    std::function<std::string&()> pickerFocus;
    std::function<void()> rebuildPicker;
  };

  class BindingsEditor {
  public:
    enum class SubmapField { Active, After, Action };

    explicit BindingsEditor(BindingsHost host);

    void addList(Flex& content, float contentWidth);
    void edit(std::optional<std::size_t> index);
    void addEditor(ScrollView& body, float width);
    void save();
    void returnFromPicker(const ActionInfo* action = nullptr);

    void setFilter(std::string filter) {
      m_filter = std::move(filter);
      m_group = "All";
    }

    std::optional<std::size_t> index() const { return m_index; }

    const std::string& actionCategory() const { return m_actionCategory; }

    void setActionCategory(std::string category) { m_actionCategory = std::move(category); }

  private:
    void addFields(ScrollView& body, float width);
    void addSubmapChoice(Flex& line, SubmapField field, std::string& value);

    BindingsHost m_host;
    std::string m_group = "All";
    std::string m_filter;
    std::optional<std::size_t> m_index;
    Binding m_draft;
    bool m_showAdvanced = false;
    std::string m_actionCategory;
  };
} // namespace pollen
