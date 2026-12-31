#pragma once

#include "app/config_sync.h"
#include "app/navigation.h"
#include "app/notice.h"
#include "dialogs/dialogs.h"
#include "model/model.h"

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

class Box;
class DragDropController;
class Flex;
class Node;

namespace pollen {
  class PickerDialog;
  struct WidgetsHost {
    Model& model;
    Navigation& navigation;
    ConfigSync& config;
    Dialogs& dialogs;
    PickerDialog& picker;
    DragDropController& dragController;
    std::function<bool()> canEditDesktop;
    std::function<bool()> saveDesktop;
    std::function<void()> clearFocus;
    std::function<void()> requestBody;
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void()> closeListPicker;
    std::function<void(Node*)> setHighlightNode;
    std::function<void(Flex&, const std::vector<const Setting*>&)> addSettingRows;
  };

  class WidgetsEditor {
  public:
    explicit WidgetsEditor(WidgetsHost host);

    void addSurfaceManagement(Flex& content, float contentWidth);
    void addWidgetSections(Flex& content, float contentWidth);
    // The mouse actions of the selected widget, or of the bar around its widgets.
    void addMouseActions(Flex& content, ActionTarget target, bool primaryOnly = false);
    void openPicker(std::string target);
    void openEditor(std::string name);

    void resetSurfaceState();

    bool editing() const { return m_group.has_value() || !m_host.model.selectedWidget().empty(); }

  private:
    Dialog pickerDialog(const std::string& target);
    void selectType(const std::string& target, std::string type, std::string choice);
    void showEditor();
    void addDisplayScope(Flex& content, float contentWidth, bool widget);
    void addResetAction(Flex& header, const std::string& name);
    void buildEditor(Flex& content);
    void chooseMembers(const std::string& lane);
    void openGroup();
    void buildGroup(Flex& content);
    void saveGroup();
    void eject(std::optional<std::size_t> member);
    void addGroupStyle(Flex& content, const BarGroup& group);

    struct GroupPlacement {
      std::string lane, token;
      std::size_t index;
    };
    std::optional<GroupPlacement> m_group;

    WidgetsHost m_host;
    std::shared_ptr<const std::vector<Setting>> m_widgetCatalog;
    std::set<std::string> m_expandedSections;
    bool m_moreMouseActions = false;
    std::string m_surfaceNameDraft;
    enum class BarAction { None, Add, Rename, Remove };
    BarAction m_barAction = BarAction::None;
    std::string m_actionBar;
    bool m_manageBars = false;
  };
} // namespace pollen
