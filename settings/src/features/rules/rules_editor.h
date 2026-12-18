#pragma once

#include "app/notice.h"
#include "backends/umbriel/store.h"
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
    umbriel::Store& umbriel;
    std::function<void()> stashTabFocus;
    std::function<void()> clearFocus;
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void()> clearFeedback;
    std::function<void()> closePicker;
    std::function<void()> requestBody;
    std::function<void()> requestLayout;
    std::function<bool()> saveUmbriel;
    std::function<bool()> pickerOpen;
    std::function<bool()> hasRulePicker;
    std::function<void()> openRuleModal;
    std::function<void(RuleSection)> openRulePickerModal;
    std::function<std::string&()> pickerFocus;
    std::function<std::string&()> pickerQuery;
    std::function<void()> rebuildPicker;
    std::function<std::string&()> listPicker;
    std::function<std::string&()> highlight;
    std::function<void(Flex&, Collection&, std::size_t)> addEntryActions;
    std::function<std::unique_ptr<Node>(const Setting&)> makeControl;
    std::function<void(Flex&, const Setting&)> addListEditor;
  };

  class RulesEditor {
  public:
    explicit RulesEditor(RulesHost host);

    void addList(Flex& content, const std::string& page);
    void edit(const std::string& page, std::optional<std::size_t> index, const Setting* field = nullptr);
    void save();
    void addSection(ScrollView& body, RuleSection kind);
    void openPicker(RuleSection section, const Setting* replace = nullptr);
    void returnFromPicker(const Setting* field = nullptr);
    void refresh(std::string focus = {});
    std::vector<const Setting*>
    options(RuleSection section, std::string_view query = {}, std::string_view category = {}) const;

    void clear();

    bool hasFields() const { return !m_fields.empty(); }

    float scroll() const { return m_scroll; }

    void setScroll(float offset) { m_scroll = offset; }

    const std::string& category() const { return m_category; }

    void setCategory(std::string category) { m_category = std::move(category); }

  private:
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
    float m_scroll = 0;
  };
} // namespace pollen
