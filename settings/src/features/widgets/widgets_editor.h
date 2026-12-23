#pragma once

#include "app/navigation.h"
#include "app/notice.h"
#include "dialogs/dialogs.h"
#include "model/model.h"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

class Box;
class DragDropController;
class Flex;
class Node;

namespace pollen {
  struct WidgetsHost {
    Model& model;
    Navigation& navigation;
    Dialogs& dialogs;
    DragDropController& dragController;
    std::function<bool()> canEditDesktop;
    std::function<bool()> saveDesktop;
    std::function<void()> clearFocus;
    std::function<void()> requestBody;
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void(const Setting&)> commitSetting;
    std::function<std::string&()> listPicker;
    std::function<std::string&()> newListItem;
    std::function<void(Node*)> setHighlightNode;
    std::function<void(Flex&, const std::vector<const Setting*>&)> addSections;
  };

  class WidgetsEditor {
  public:
    explicit WidgetsEditor(WidgetsHost host);

    void addSurfaceManagement(Flex& content, float contentWidth);
    void addWidgetSections(Flex& content, float contentWidth);
    void openPicker(std::string target);
    void addListEditor(Flex& content, const Setting& setting);

    void resetSurfaceState();

    bool editing() const { return !m_host.model.selectedWidget().empty(); }

  private:
    Dialog pickerDialog(const std::string& target);
    void selectType(const std::string& target, std::string type);
    void openEditor(std::string name);
    std::string editorTitle() const;
    void addResetAction(Flex& header);
    void buildEditor(Flex& content);

    WidgetsHost m_host;
    std::string m_surfaceNameDraft;
    enum class BarAction { None, Add, Rename, Remove };
    BarAction m_barAction = BarAction::None;
    std::string m_actionBar;
    bool m_manageBars = false;
  };
} // namespace pollen
