#include "backends/umbriel/values.h"
#include "features/rules/rules_editor.h"
#include "i18n/i18n.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <utility>

namespace pollen {
  using namespace parts;

  namespace {
    void sortRuleFields(std::vector<const Setting*>& fields) {
      std::ranges::stable_sort(fields, {}, [](const Setting* field) {
        return StringUtils::normalizeForSearch(field->title());
      });
    }

    std::string allTargets(std::string_view page) {
      return i18n::tr(page == "layers" ? "settings.rules.all-layers" : "settings.collections.all-windows");
    }

    std::string ruleValue(const Setting& field, const Value& value) {
      if (field.rulePattern()) {
        StringList names;
        if (const auto* items = std::get_if<StringList>(&value)) {
          names = *items;
        } else {
          names.push_back(std::get<std::string>(value));
        }
        for (auto& name : names) {
          if (auto pattern = RulePattern::parse(name); pattern.mode == RulePattern::Mode::Is) {
            name = std::move(pattern.text);
          }
        }
        return StringUtils::join(names, " " + i18n::tr("settings.rules.or") + " ");
      }
      if (const auto* label = std::get_if<std::string>(&value)) {
        return field.control == Control::Choice ? optionLabel(*label) : *label;
      }
      if (const auto* items = std::get_if<StringList>(&value)) {
        return StringUtils::join(field.choices.empty() ? *items : optionLabels(*items), ", ");
      }
      if (const auto* percent = std::get_if<int>(&value)) {
        if (field.unit == " × 0.01 px") {
          return StringUtils::formatFixedDotDecimal(*percent / 100., 2) + " px";
        }
        return std::to_string(*percent) + field.unit;
      }
      const auto* number = std::get_if<std::optional<int>>(&value);
      return number && *number ? std::to_string(**number) : std::string{};
    }

    std::string summary(const Record& rule, std::string_view page, bool conditions) {
      StringList parts;
      constexpr auto x = "window_rule[].default_position.x";
      constexpr auto y = "window_rule[].default_position.y";
      constexpr auto width = "window_rule[].default_floating_size_px.width";
      constexpr auto height = "window_rule[].default_floating_size_px.height";
      for (const auto& field : settings()) {
        if (field.page != page || field.ruleCondition() != conditions || !rule.fields.contains(field.id)) {
          continue;
        }
        const bool position = field.id == x || field.id == y;
        const auto* first = position ? x : width;
        const auto* second = position ? y : height;
        if ((field.id == first || field.id == second) && rule.fields.contains(first) && rule.fields.contains(second)) {
          if (field.id == first) {
            parts.push_back(
                i18n::tr(
                    position ? "settings.rules.offset" : "settings.rules.size", "x",
                    ruleValue(field, rule.fields.at(first)), "y", ruleValue(field, rule.fields.at(second))
                )
            );
          }
          continue;
        }
        const auto value = ruleValue(field, rule.fields.at(field.id));
        if (field.rulePattern()) {
          if (!value.empty()) {
            parts.push_back(field.title() + " · " + value);
          }
        } else if (field.id == "window_rule[].default_position.anchor") {
          parts.push_back(value);
        } else if (field.control == Control::Choice && rule.fields.at(field.id) == Value{"Yes"}) {
          parts.push_back(field.title());
        } else {
          parts.push_back(i18n::tr("settings.rules.value", "field", field.title(), "value", value));
        }
      }
      if (parts.empty()) {
        return conditions ? allTargets(page) : i18n::tr("settings.rules.empty");
      }
      return StringUtils::join(parts, "  ·  ");
    }
  } // namespace

  RulesEditor::RulesEditor(RulesHost host) : m_host(std::move(host)) {}

  void RulesEditor::clear() {
    m_fields.clear();
    m_patterns.clear();
    m_targets.clear();
    m_manualTarget = false;
    m_replaceField = nullptr;
    m_category.clear();
  }

  void RulesEditor::addList(Flex& content, const std::string& page) {
    auto& rules = m_host.model.collections.at(page);
    auto section = column(10);
    auto heading = row();
    heading->addChild(text(
        i18n::trp("settings.rules.count", static_cast<long>(rules.entries.size())), 16, ColorRole::OnSurface,
        FontWeight::SemiBold
    ));
    heading->addChild(ui::spacer());
    auto add =
        button(i18n::tr("settings.rules.add"), "plus", [this, page] { edit(page, {}); }, ButtonVariant::Primary, 38);
    add->inputArea()->setTabFocusKey("add-rule");
    heading->addChild(std::move(add));
    section->addChild(std::move(heading));
    auto list = card(5, 0);
    for (std::size_t i = 0; i < rules.entries.size(); ++i) {
      const auto& rule = rules.entries[i];
      if (i) {
        list->addChild(dividerLine(1));
      }
      auto line = row(9);
      line->setPadding(11, 10);
      line->addChild(icon(
          page == "layers"                           ? "layers-subtract"
              : rule.fields.contains(rules.labelKey) ? "apps"
                                                     : "app-window",
          20
      ));
      line->addChild(copyBlock(summary(rule, page, true), summary(rule, page, false)));
      if (!rules.changed()) {
        line->addChild(
            text(i18n::tr("settings.controls.inherited"), 12, ColorRole::OnSurfaceVariant, FontWeight::Medium)
        );
      }
      auto editButton = button("", "edit", [this, page, i] { edit(page, i); }, ButtonVariant::Ghost, 34);
      editButton->inputArea()->setTabFocusKey("edit-rule-" + std::to_string(i));
      editButton->setTooltip(i18n::tr("settings.rules.edit"));
      line->addChild(std::move(editButton));
      m_host.addEntryActions(*line, rules, i);
      list->addChild(std::move(line));
    }
    if (rules.entries.empty()) {
      list->setPadding(16);
      list->addChild(text(
          i18n::tr(page == "layers" ? "settings.rules.no-layers" : "settings.rules.no-windows"), 14,
          ColorRole::OnSurfaceVariant, FontWeight::Normal, 0
      ));
    }
    section->addChild(std::move(list));
    content.addChild(std::move(section));
    auto& highlight = m_host.highlight();
    if (!highlight.empty() && !m_host.pickerOpen()) {
      const auto& field = setting(highlight);
      highlight.clear();
      edit(page, {}, &field);
    }
  }

  void RulesEditor::edit(const std::string& page, std::optional<std::size_t> index, const Setting* field) {
    m_host.stashTabFocus();
    m_host.clearFocus();
    m_host.clearFeedback();
    m_host.openRuleModal();
    m_host.model.editRule(page, index);
    m_targets = m_host.umbriel.ruleTargets(page);
    std::ranges::sort(m_targets, {}, StringUtils::normalizeForSearch);
    m_manualTarget = false;
    const auto& rule = m_host.model.ruleDraft->entry;
    m_fields.clear();
    m_patterns.clear();
    m_replaceField = nullptr;
    m_category.clear();
    for (const auto& item : settings()) {
      if (item.page != page) {
        continue;
      }
      if (item.commonRuleSetting()) {
        m_fields.push_back(&item);
        continue;
      }
      if (!rule.fields.contains(item.id)) {
        continue;
      }
      const auto& value = rule.fields.at(item.id);
      if (item.ruleCondition() && std::holds_alternative<StringList>(value) && std::get<StringList>(value).empty()) {
        continue;
      }
      m_fields.push_back(&item);
      if (item.rulePattern()) {
        auto& patterns = m_patterns[item.id];
        if (const auto* values = std::get_if<StringList>(&value)) {
          for (const auto& pattern : *values) {
            patterns.push_back(RulePattern::parse(pattern));
          }
        } else {
          patterns.push_back(RulePattern::parse(std::get<std::string>(value)));
        }
      }
    }
    sortRuleFields(m_fields);
    m_scroll = 0;
    if (!index && (!field || !field->ruleCondition())) {
      returnFromPicker(&setting(m_host.model.collections.at(page).labelKey));
    }
    if (field && field->commonRuleSetting()) {
      refresh(field->id);
    } else if (field) {
      returnFromPicker(field);
    } else if (index) {
      refresh();
    }
  }

  void RulesEditor::save() {
    m_host.clearFocus();
    for (const auto* field : m_fields) {
      if (field->commonRuleSetting()) {
        continue;
      }
      if (auto it = m_patterns.find(field->id); it != m_patterns.end()) {
        StringList values;
        for (const auto& pattern : it->second) {
          if (!pattern.valid()) {
            m_host.feedback(
                i18n::tr(
                    pattern.text.empty() ? "settings.rules.incomplete" : "settings.rules.invalid-regex", "field",
                    field->title()
                ),
                Notice::Warning
            );
            return;
          }
          values.push_back(pattern.expression());
        }
        if (!values.empty()) {
          const bool single = values.size() == 1 && !std::holds_alternative<StringList>(m_host.model.get(*field));
          m_host.model.set(*field, single ? Value{values.front()} : Value{values});
        }
      }
      if (!m_host.model.ruleDraft->entry.fields.contains(field->id)
          || (field->control == Control::Color && !umbriel::configValue(*field, m_host.model.get(*field)))
          || (field->control == Control::MultiSelect && std::get<StringList>(m_host.model.get(*field)).empty())) {
        m_host.feedback(i18n::tr("settings.rules.incomplete", "field", field->title()), Notice::Warning);
        return;
      }
    }
    if (!m_host.model.applyRule()) {
      m_host.feedback(i18n::tr("settings.rules.missing"), Notice::Warning);
      return;
    }
    m_host.closePicker();
    m_host.requestBody();
    if (m_host.saveUmbriel()) {
      m_host.feedback(i18n::tr("settings.rules.saved"), Notice::Success);
    }
  }

  std::vector<const Setting*>
  RulesEditor::options(RuleSection section, std::string_view query, std::string_view category) const {
    std::vector<const Setting*> result;
    const auto normalized = StringUtils::normalizeForSearch(query);
    const auto terms = StringUtils::splitWhitespace(normalized);
    for (const auto& field : settings()) {
      if (!m_host.model.editingRule(field)
          || field.ruleCondition() != (section == RuleSection::Conditions)
          || (!category.empty() && field.group != category)
          || std::ranges::contains(m_fields, &field)) {
        continue;
      }
      if (terms.empty()) {
        result.push_back(&field);
        continue;
      }
      const auto words = StringUtils::normalizeForSearch(
          field.title()
          + " "
          + field.description()
          + " "
          + i18n::tr("settings.navigation.groups." + field.group)
          + " "
          + field.id.substr(field.id.find("].") + 2)
      );
      if (std::ranges::all_of(terms, [&](const auto& term) { return words.contains(term); })) {
        result.push_back(&field);
      }
    }
    if (m_host.hasRulePicker()) {
      sortRuleFields(result);
      if (section == RuleSection::Changes && category.empty()) {
        std::ranges::stable_sort(result, {}, [](const Setting* field) {
          const auto name = i18n::tr("settings.navigation.groups." + field->group);
          return std::pair{StringUtils::normalizeForSearch(name), std::string_view(field->group)};
        });
      }
    }
    return result;
  }

  void RulesEditor::refresh(std::string focus) {
    m_host.pickerFocus() = std::move(focus);
    m_host.rebuildPicker();
  }

  void RulesEditor::openPicker(RuleSection section, const Setting* replace) {
    m_host.openRulePickerModal(section);
    m_replaceField = replace;
    m_host.pickerQuery().clear();
    m_category.clear();
    refresh(replace ? "choose-" + replace->id : section == RuleSection::Conditions ? "add-condition" : "add-action");
  }

  void RulesEditor::returnFromPicker(const Setting* field) {
    m_host.openRuleModal();
    m_category.clear();
    const auto* replace = std::exchange(m_replaceField, nullptr);
    if (!field) {
      refresh(m_host.pickerFocus());
      return;
    }
    // A new rule starts with an empty target. Reuse that row for a title-only or layer-only match.
    if (!replace && field->ruleCondition() && !m_host.model.ruleDraft->index) {
      const auto& key = m_host.model.collections.at(field->page).labelKey;
      const auto target = m_patterns.find(key);
      if (target != m_patterns.end() && target->second.size() == 1 && target->second.front().text.empty()) {
        replace = &setting(key);
      }
    }
    if (replace) {
      m_host.listPicker().clear();
      m_host.model.ruleDraft->entry.resetField(replace->id);
      m_patterns.erase(replace->id);
      std::ranges::replace(m_fields, replace, field);
    } else {
      m_fields.push_back(field);
    }
    sortRuleFields(m_fields);
    if (field->rulePattern()) {
      if (field->id == m_host.model.collections.at(field->page).labelKey) {
        m_manualTarget = false;
      }
      m_patterns[field->id].emplace_back();
    } else if (field->control == Control::Choice && !field->outputSelector()) {
      const auto& first = field->choices.front();
      m_host.model.set(*field, field->choices.at(first == "Inherit" || first == "Any" ? 1 : 0));
    } else if (field->control == Control::Range || field->control == Control::List) {
      m_host.model.set(*field, field->initial);
    } else if (field->control == Control::OptionalStepper) {
      m_host.model.set(*field, std::optional(std::clamp(0, field->minimum, field->maximum)));
    }
    refresh(field->id);
  }

  void RulesEditor::removeField(const Setting& field) {
    auto& listPicker = m_host.listPicker();
    if (listPicker == field.id) {
      listPicker.clear();
    }
    auto& entry = m_host.model.ruleDraft->entry;
    entry.resetField(field.id);
    if (!entry.fields.contains(field.id)) {
      std::erase(m_fields, &field);
      m_patterns.erase(field.id);
    }
    refresh(field.ruleCondition() ? "add-condition" : "add-action");
  }

  void RulesEditor::addPatternRows(Flex& rows, const Setting& field) {
    const auto& patterns = m_patterns.at(field.id);
    const auto* placeholder = field.id.ends_with("app_id") ? "settings.rules.example-app"
        : field.id.ends_with("namespace")                  ? "settings.rules.example-layer"
        : field.id.ends_with("title")                      ? "settings.rules.example-title"
        : field.id.ends_with("output")                     ? "settings.rules.example-output"
                                                           : "settings.rules.example-tag";
    for (std::size_t i = 0; i < patterns.size(); ++i) {
      auto line = row(8);
      if (i) {
        line->addChild(text(i18n::tr("settings.rules.or"), 14, ColorRole::OnSurfaceVariant));
      }
      line->addChild(
          ui::select({
              .options = optionLabels({"Is", "Contains", "Starts with", "Ends with", "Matches regex"}),
              .selectedIndex = static_cast<std::size_t>(patterns[i].mode),
              .fontSize = 13,
              .width = 146,
              .height = 38,
              .onSelectionChanged = [this, &field, i](std::size_t index, std::string_view) {
                m_patterns.at(field.id).at(i).mode = static_cast<RulePattern::Mode>(index);
              },
          })
      );
      auto input = ui::input({
          .value = patterns[i].text,
          .placeholder = i18n::tr(placeholder),
          .fontSize = 14,
          .controlHeight = 38,
          .flexGrow = 1,
          .onChange = [this, &field, i](const auto& value) { m_patterns.at(field.id).at(i).text = value; },
      });
      input->inputArea()->setTabFocusKey(i ? field.id + "-" + std::to_string(i) : field.id);
      line->addChild(std::move(input));
      if (patterns.size() > 1) {
        auto remove = button(
            "", "x",
            [this, &field, i] {
              auto& values = m_patterns.at(field.id);
              values.erase(values.begin() + static_cast<std::ptrdiff_t>(i));
              refresh(field.id);
            },
            ButtonVariant::Ghost, 30
        );
        remove->setTooltip(i18n::tr("settings.rules.remove-alternative"));
        line->addChild(std::move(remove));
      }
      rows.addChild(std::move(line));
    }
  }

  std::unique_ptr<Select> RulesEditor::targetSelect(const Setting& field, bool onlyCondition) {
    if (m_manualTarget || m_targets.empty() || field.id != m_host.model.collections.at(field.page).labelKey) {
      return nullptr;
    }
    const auto& patterns = m_patterns.at(field.id);
    if (patterns.size() != 1 || patterns.front().mode != RulePattern::Mode::Is) {
      return nullptr;
    }
    const auto& value = patterns.front().text;
    const auto match = std::ranges::find(m_targets, value);
    if (!value.empty() && match == m_targets.end()) {
      return nullptr;
    }
    auto options = m_targets;
    options.push_back(i18n::tr("settings.rules.manual"));
    if (onlyCondition) {
      options.push_back(allTargets(field.page));
    }
    return ui::select({
        .options = std::move(options),
        .selectedIndex = static_cast<std::size_t>(match - m_targets.begin()),
        .clearSelection = value.empty(),
        .placeholder = i18n::tr(field.page == "layers" ? "settings.rules.choose-layer" : "settings.rules.choose-app"),
        .fontSize = 14,
        .width = 310,
        .height = 38,
        .onSelectionChanged = [this, &field](std::size_t index, std::string_view) {
          if (index < m_targets.size()) {
            m_patterns.at(field.id).front().text = m_targets[index];
          } else if (index == m_targets.size()) {
            m_manualTarget = true;
            refresh(field.id);
          } else {
            removeField(field);
          }
        },
    });
  }

  std::unique_ptr<Flex> RulesEditor::fieldRow(const Setting& field, bool canReplace, bool onlyCondition) {
    auto block = column(6);
    block->setPadding(8, 12);
    auto line = row(8);
    if (canReplace) {
      auto choose = button(
          field.title(), "", [this, &field] { openPicker(RuleSection::Conditions, &field); }, ButtonVariant::Ghost, 34
      );
      choose->addChild(icon("chevron-down", 14, ColorRole::OnSurface));
      choose->inputArea()->setTabFocusKey("choose-" + field.id);
      choose->setTooltip(field.description().empty() ? field.title() : field.description());
      line->addChild(std::move(choose));
      line->addChild(ui::spacer());
    } else {
      line->addChild(copyBlock(field.title(), field.commonRuleSetting() ? field.description() : ""));
    }
    const bool full = field.control == Control::List || field.control == Control::MultiSelect;
    bool manual = false;
    bool removable = !field.commonRuleSetting();
    if (field.rulePattern()) {
      if (auto target = targetSelect(field, onlyCondition)) {
        // A single target already offers All windows or All layers in the list.
        removable = !onlyCondition;
        line->addChild(std::move(target));
      } else {
        manual = true;
        line->addChild(button(
            i18n::tr("settings.rules.alternative"), "plus",
            [this, &field] {
              auto& values = m_patterns.at(field.id);
              values.push_back({values.back().mode, {}});
              refresh(field.id + "-" + std::to_string(values.size() - 1));
            },
            ButtonVariant::Ghost, 32
        ));
      }
    } else if (!full) {
      line->addChild(m_host.makeControl(field));
    }
    if (removable) {
      auto remove = button("", "x", [this, &field] { removeField(field); }, ButtonVariant::Ghost, 30);
      remove->inputArea()->setTabFocusKey("remove-" + field.id);
      remove->setTooltip(i18n::tr("settings.rules.remove-field", "field", field.title()));
      line->addChild(std::move(remove));
    }
    block->addChild(std::move(line));
    if (manual) {
      addPatternRows(*block, field);
    } else if (field.control == Control::List) {
      m_host.addListEditor(*block, field);
    } else if (full) {
      block->addChild(m_host.makeControl(field));
    }
    return block;
  }

  void RulesEditor::addSection(ScrollView& body, RuleSection kind) {
    const bool conditions = kind == RuleSection::Conditions;
    const auto count = std::ranges::count_if(m_fields, [conditions](const Setting* field) {
      return field->ruleCondition() == conditions;
    });
    const auto* title = conditions ? "settings.rules.conditions" : "settings.rules.settings";
    auto section = column(6);
    auto heading = row(9);
    heading->addChild(text(i18n::tr(title), 15, ColorRole::Primary, FontWeight::SemiBold));
    heading->addChild(ui::spacer());
    const bool available = !options(kind).empty();
    if (available) {
      auto add = button(
          i18n::tr(conditions ? "settings.rules.condition" : "settings.rules.effect"), "plus",
          [this, kind] { openPicker(kind); }, ButtonVariant::Ghost, 32
      );
      add->inputArea()->setTabFocusKey(conditions ? "add-condition" : "add-action");
      heading->addChild(std::move(add));
    }
    section->addChild(std::move(heading));
    if (conditions && count > 1) {
      section->addChild(text(i18n::tr("settings.rules.all"), 13, ColorRole::OnSurfaceVariant));
    }
    auto group = card(3, 0);
    if (!count) {
      group->setPadding(16);
      group->addChild(text(allTargets(m_host.model.ruleDraft->page), 14, ColorRole::OnSurface, FontWeight::Medium));
    }
    bool first = true;
    for (const auto* field : m_fields) {
      if (field->ruleCondition() != conditions) {
        continue;
      }
      if (!first) {
        group->addChild(dividerLine(1));
      }
      first = false;
      auto block = fieldRow(*field, conditions && available, conditions && count == 1);
      const auto& focus = m_host.pickerFocus();
      if (focus == field->id || focus.starts_with(field->id + "-")) {
        body.requestScrollIntoView(block.get());
      }
      group->addChild(std::move(block));
    }
    section->addChild(std::move(group));
    body.content()->addChild(std::move(section));
  }
} // namespace pollen
