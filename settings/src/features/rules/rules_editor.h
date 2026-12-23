#pragma once

#include "app/navigation.h"
#include "app/notice.h"
#include "backends/umbriel/store.h"
#include "dialogs/dialogs.h"
#include "model/model.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class Flex;
class Node;
class ScrollView;
class Select;

namespace pollen {
  enum class RuleSection { Conditions, Changes };

  struct RulesHost {
    Model& model;
    Navigation& navigation;
    Dialogs& dialogs;
    umbriel::Store& umbriel;
    std::function<void()> clearFocus;
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void()> clearFeedback;
    std::function<void()> requestBody;
    std::function<bool()> saveUmbriel;
    std::function<void(std::string_view field)> closeListPicker;
    std::function<void(Flex&, Collection&, std::size_t)> addEntryActions;
    std::function<std::unique_ptr<Node>(const Setting&)> makeControl;
    std::function<void(Flex&, const Setting&)> addListEditor;
  };

  class RulesEditor {
  public:
    explicit RulesEditor(RulesHost host);

    void addList(Flex& content, const std::string& page);
    void edit(const std::string& page, std::optional<std::size_t> index, const Setting* field = nullptr);

  private:
    Dialog dialog();
    Dialog fieldDialog(RuleSection section);
    void save();
    void discard();
    void addCategoryFilter(Flex& line);
    void addSection(ScrollView& body, RuleSection kind);
    void openPicker(RuleSection section, const Setting* replace = nullptr);
    void returnFromPicker(const Setting* field = nullptr);
    std::vector<const Setting*>
    options(RuleSection section, std::string_view query = {}, std::string_view category = {}) const;
    void removeField(const Setting& field);
    void addPatternRows(Flex& rows, const Setting& field);
    std::unique_ptr<Select> targetSelect(const Setting& field, bool onlyCondition);
    std::unique_ptr<Flex> fieldRow(const Setting& field, bool canReplace, bool onlyCondition);

    RulesHost m_host;
    std::vector<const Setting*> m_fields;
    const Setting* m_replaceField = nullptr;
    std::map<std::string, std::vector<RulePattern>> m_patterns;
    StringList m_targets;
    bool m_manualTarget = false;
    std::string m_category;
    std::optional<RuleSection> m_picker; // The kind of field being chosen.
  };
} // namespace pollen
