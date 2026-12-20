#pragma once

#include "app/notice.h"
#include "model/model.h"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

class Box;
class DragDropController;
class Flex;
class Input;
class Node;
class ScrollView;

namespace pollen {
  struct WidgetsHost {
    Model& model;
    DragDropController& dragController;
    std::function<bool()> canEditDesktop;
    std::function<bool()> saveDesktop;
    std::function<void()> clearFocus;
    std::function<void()> requestBody;
    std::function<void()> markChromeDirty;
    std::function<void()> requestLayout;
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void(const Setting&)> commitSetting;
    std::function<void(const std::string&)> refreshRule;
    std::function<void(std::string target)> openPickerModal;
    std::function<void()> closePicker;
    std::function<std::string()> activePickerTarget;
    std::function<std::string&()> pickerQuery;
    std::function<void(Input*)> setPickerSearch;
    std::function<ScrollView*()> pickerResults;
    std::function<void(ScrollView*)> setPickerResults;
    std::function<void(bool)> setPickerResultsDirty;
    std::function<std::string&()> listPicker;
    std::function<std::string&()> newListItem;
    std::function<std::string&()> highlight;
    std::function<void(Node*)> setHighlightNode;
    std::function<void(Flex&, std::string_view, std::string_view, std::string_view)> addTitle;
    std::function<void(Flex&, const std::vector<const Setting*>&)> addSections;
  };

  class WidgetsEditor {
  public:
    explicit WidgetsEditor(WidgetsHost host);

    void addSurfaceManagement(Flex& content, bool dock, float contentWidth);
    void addWidgetSections(Flex& content, float contentWidth);
    void openPicker(std::string target);
    void addPicker(Box& dialog);
    void refreshPickerResults();
    void addListEditor(Flex& content, const Setting& setting);
    void beginEditor(std::string name);
    void closeEditor();
    void buildEditor(Flex& content);

    void resetSurfaceState();

    bool editing() const { return !m_host.model.selectedWidget().empty(); }

  private:
    void selectType(std::string type);

    WidgetsHost m_host;
    std::string m_surfaceNameDraft;
    bool m_addBar = false;
    bool m_renameBar = false;
    bool m_confirmRemoveBar = false;
    bool m_addMonitor = false;
  };
} // namespace pollen
