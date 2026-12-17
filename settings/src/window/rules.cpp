#include "controls/ui_parts.h"
#include "i18n/i18n.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select.h"
#include "umbriel/values.h"
#include "util/string_utils.h"
#include "window/settings_window.h"

#include <algorithm>

namespace pollen {
  using namespace parts;
  namespace {
    bool basicMatch(const Setting& field) {
      return field.id == "window_rule[].match.app_id" || field.id == "window_rule[].match.title";
    }

    bool condition(const Setting& field) { return field.id.contains("[].match."); }

    std::string ruleValue(const Setting& field, const Value& value) {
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

    std::string summary(const Record& rule, bool conditions) {
      StringList parts;
      constexpr auto x = "window_rule[].default_position.x";
      constexpr auto y = "window_rule[].default_position.y";
      constexpr auto width = "window_rule[].default_floating_size_px.width";
      constexpr auto height = "window_rule[].default_floating_size_px.height";
      for (const auto& field : settings()) {
        if (field.page != "rules" || condition(field) != conditions || !rule.fields.contains(field.id)) {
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
        if (basicMatch(field)) {
          parts.push_back(field.title() + " · " + value);
        } else if (field.id == "window_rule[].default_position.anchor") {
          parts.push_back(value);
        } else if (field.control == Control::Choice && rule.fields.at(field.id) == Value{"Yes"}) {
          parts.push_back(field.title());
        } else {
          parts.push_back(i18n::tr("settings.rules.value", "field", field.title(), "value", value));
        }
      }
      if (parts.empty()) {
        return i18n::tr(conditions ? "settings.collections.all-windows" : "settings.rules.empty");
      }
      return StringUtils::join(parts, "  ·  ");
    }
  } // namespace

  void SettingsWindow::addWindowRules(Flex& content) {
    auto& rules = m_model.collections.at("rules");
    auto section = column(10);
    auto heading = row();
    heading->addChild(text(
        i18n::trp("settings.rules.count", static_cast<long>(rules.entries.size())), 16, ColorRole::OnSurface,
        FontWeight::SemiBold
    ));
    heading->addChild(ui::spacer());
    auto add =
        button(i18n::tr("settings.rules.add"), "plus", [this] { editWindowRule({}); }, ButtonVariant::Primary, 38);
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
      line->addChild(icon(rule.fields.contains("window_rule[].match.app_id") ? "apps" : "app-window", 20));
      line->addChild(copyBlock(summary(rule, true), summary(rule, false)));
      if (rule.defaults) {
        line->addChild(text(
            i18n::tr(rule.changed() ? "settings.rules.modified" : "settings.bindings.default"), 12,
            rule.changed() ? ColorRole::Primary : ColorRole::OnSurfaceVariant, FontWeight::Medium
        ));
      }
      auto edit = button("", "edit", [this, i] { editWindowRule(i); }, ButtonVariant::Ghost, 34);
      edit->inputArea()->setTabFocusKey("edit-rule-" + std::to_string(i));
      edit->setTooltip(i18n::tr("settings.rules.edit"));
      line->addChild(std::move(edit));
      addEntryActions(*line, rules, i);
      list->addChild(std::move(line));
    }
    section->addChild(std::move(list));
    content.addChild(std::move(section));
    if (!m_highlight.empty() && !pickerOpen()) {
      const auto& field = setting(m_highlight);
      m_highlight.clear();
      editWindowRule({}, &field);
    }
  }

  void SettingsWindow::editWindowRule(std::optional<std::size_t> index, const Setting* field) {
    m_dispatcher.stashTabFocus();
    m_dispatcher.setFocus(nullptr);
    clearFeedback();
    m_model.editRule(index);
    const auto& rule = m_model.ruleDraft->entry;
    m_ruleFields.clear();
    m_rulePatterns.clear();
    m_replaceRuleField = nullptr;
    m_ruleCategory.clear();
    for (const auto& item : settings()) {
      if (item.page != "rules" || !rule.fields.contains(item.id)) {
        continue;
      }
      const auto& value = rule.fields.at(item.id);
      if (condition(item) && std::holds_alternative<StringList>(value) && std::get<StringList>(value).empty()) {
        continue;
      }
      m_ruleFields.push_back(&item);
      if (item.windowPattern() && !rule.defaults) {
        auto& patterns = m_rulePatterns[item.id];
        if (const auto* values = std::get_if<StringList>(&value)) {
          for (const auto& pattern : *values) {
            patterns.push_back(RulePattern::parse(pattern));
          }
        } else {
          patterns.push_back(RulePattern::parse(std::get<std::string>(value)));
        }
      }
    }
    m_ruleScroll = 0;
    if (!index && (!field || !condition(*field))) {
      returnToRule(&setting("window_rule[].match.app_id"));
    }
    if (field) {
      returnToRule(field);
    } else if (index) {
      refreshRule();
    }
  }

  void SettingsWindow::saveWindowRule() {
    m_dispatcher.setFocus(nullptr);
    for (const auto* field : m_ruleFields) {
      if (auto it = m_rulePatterns.find(field->id); it != m_rulePatterns.end()) {
        StringList values;
        for (const auto& pattern : it->second) {
          if (!pattern.valid()) {
            feedback(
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
          const bool single = values.size() == 1 && !std::holds_alternative<StringList>(m_model.get(*field));
          m_model.set(*field, single ? Value{values.front()} : Value{values});
        }
      }
      if (!m_model.ruleDraft->entry.fields.contains(field->id)
          || (field->control == Control::Color && !umbriel::configValue(*field, m_model.get(*field)))
          || (field->control == Control::MultiSelect && std::get<StringList>(m_model.get(*field)).empty())) {
        feedback(i18n::tr("settings.rules.incomplete", "field", field->title()), Notice::Warning);
        return;
      }
    }
    if (!m_model.applyRule()) {
      feedback(i18n::tr("settings.rules.missing"), Notice::Warning);
      return;
    }
    closePicker();
    requestBody(true);
    if (syncUmbriel(UmbrielOperation::Save)) {
      feedback(i18n::tr("settings.rules.saved"), Notice::Success);
    }
  }

  std::vector<const Setting*> SettingsWindow::ruleOptions(RuleSection section, std::string_view query) const {
    std::vector<const Setting*> options;
    const auto normalized = StringUtils::normalizeForSearch(query);
    const auto terms = StringUtils::splitWhitespace(normalized);
    for (const auto& field : settings()) {
      if (field.page != "rules"
          || condition(field) != (section == RuleSection::Conditions)
          || (m_rulePicker && !m_ruleCategory.empty() && field.group != m_ruleCategory)
          || std::ranges::contains(m_ruleFields, &field)) {
        continue;
      }
      if (terms.empty()) {
        options.push_back(&field);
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
        options.push_back(&field);
      }
    }
    std::ranges::sort(options, {}, &Setting::title);
    if (!terms.empty()) {
      std::ranges::stable_partition(options, [&](const Setting* field) {
        return StringUtils::normalizeForSearch(field->title()) == normalized;
      });
    }
    return options;
  }

  void SettingsWindow::refreshRule(std::string focus) {
    m_pickerFocus = std::move(focus);
    m_pickerDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::openRulePicker(RuleSection section, const Setting* replace) {
    m_rulePicker = section;
    m_replaceRuleField = replace;
    m_pickerQuery.clear();
    m_ruleCategory.clear();
    refreshRule(
        replace                                  ? "choose-" + replace->id
            : section == RuleSection::Conditions ? "add-condition"
                                                 : "add-action"
    );
  }

  void SettingsWindow::returnToRule(const Setting* field) {
    m_rulePicker.reset();
    m_ruleCategory.clear();
    const auto* replace = std::exchange(m_replaceRuleField, nullptr);
    if (!field) {
      refreshRule(m_pickerFocus);
      return;
    }
    if (replace) {
      m_listPicker.clear();
      m_model.ruleDraft->entry.resetField(replace->id);
      m_rulePatterns.erase(replace->id);
      std::ranges::replace(m_ruleFields, replace, field);
    } else {
      m_ruleFields.push_back(field);
    }
    if (field->windowPattern()) {
      m_rulePatterns[field->id].emplace_back();
    } else if (field->control == Control::Choice && !field->outputSelector()) {
      const auto& first = field->choices.front();
      m_model.set(*field, field->choices.at(first == "Inherit" || first == "Any" ? 1 : 0));
    } else if (field->control == Control::Range || field->control == Control::List) {
      m_model.set(*field, field->initial);
    } else if (field->control == Control::OptionalStepper) {
      m_model.set(*field, std::optional(std::clamp(0, field->minimum, field->maximum)));
    }
    refreshRule(field->id);
  }

  void SettingsWindow::removeRuleField(const Setting& field) {
    if (m_listPicker == field.id) {
      m_listPicker.clear();
    }
    auto& entry = m_model.ruleDraft->entry;
    entry.resetField(field.id);
    if (!entry.fields.contains(field.id)) {
      std::erase(m_ruleFields, &field);
      m_rulePatterns.erase(field.id);
    }
    refreshRule(condition(field) ? "add-condition" : "add-action");
  }

  std::unique_ptr<Button> SettingsWindow::ruleFieldButton(const Setting& field) {
    const auto section = condition(field) ? RuleSection::Conditions : RuleSection::Changes;
    auto choose = button(
        field.title(), "", [this, &field, section] { openRulePicker(section, &field); }, ButtonVariant::Outline, 38
    );
    choose->setSize(condition(field) ? 196 : 242, 38);
    choose->setContentAlign(ButtonContentAlign::Start);
    choose->label()->setFlexGrow(1);
    choose->addChild(icon("chevron-down", 14, ColorRole::OnSurface));
    choose->inputArea()->setTabFocusKey("choose-" + field.id);
    choose->setTooltip(field.description().empty() ? field.title() : field.description());
    return choose;
  }

  void SettingsWindow::addPatternRows(Flex& rows, const Setting& field) {
    const auto& patterns = m_rulePatterns.at(field.id);
    const auto* placeholder = field.id.ends_with("app_id") ? "settings.rules.example-app"
        : field.id.ends_with("title")                      ? "settings.rules.example-title"
        : field.id.ends_with("output")                     ? "settings.rules.example-output"
                                                           : "settings.rules.example-tag";
    for (std::size_t i = 0; i < patterns.size(); ++i) {
      auto line = row(8);
      if (i == 0) {
        line->addChild(ruleFieldButton(field));
      } else {
        auto join = text(i18n::tr("settings.rules.or"), 14, ColorRole::OnSurfaceVariant);
        join->setMinWidth(196);
        join->setTextAlign(TextAlign::End);
        line->addChild(std::move(join));
      }
      line->addChild(
          ui::select({
              .options = optionLabels({"Is", "Contains", "Starts with", "Ends with", "Matches regex"}),
              .selectedIndex = static_cast<std::size_t>(patterns[i].mode),
              .fontSize = 13,
              .width = 146,
              .height = 38,
              .onSelectionChanged = [this, &field, i](std::size_t index, std::string_view) {
                m_rulePatterns.at(field.id).at(i).mode = static_cast<RulePattern::Mode>(index);
              },
          })
      );
      auto input = ui::input({
          .value = patterns[i].text,
          .placeholder = i18n::tr(placeholder),
          .fontSize = 14,
          .controlHeight = 38,
          .flexGrow = 1,
          .onChange = [this, &field, i](const auto& value) { m_rulePatterns.at(field.id).at(i).text = value; },
      });
      input->inputArea()->setTabFocusKey(i ? field.id + "-" + std::to_string(i) : field.id);
      line->addChild(std::move(input));
      auto add = button(
          i18n::tr("settings.rules.or"), "plus",
          [this, &field] {
            auto& values = m_rulePatterns.at(field.id);
            values.push_back({values.back().mode, {}});
            refreshRule(field.id + "-" + std::to_string(values.size() - 1));
          },
          ButtonVariant::Ghost, 30
      );
      add->setTooltip(i18n::tr("settings.rules.alternative", "field", field.title()));
      line->addChild(std::move(add));
      auto remove = button(
          "", "x",
          [this, &field, i] {
            auto& values = m_rulePatterns.at(field.id);
            if (values.size() == 1) {
              removeRuleField(field);
            } else {
              values.erase(values.begin() + static_cast<std::ptrdiff_t>(i));
              refreshRule(field.id);
            }
          },
          ButtonVariant::Ghost, 30
      );
      remove->setTooltip(i18n::tr("settings.rules.remove-field", "field", field.title()));
      line->addChild(std::move(remove));
      rows.addChild(std::move(line));
    }
  }

  void SettingsWindow::addRuleSection(ScrollView& body, RuleSection kind) {
    const auto& rule = m_model.ruleDraft->entry;
    const bool conditions = kind == RuleSection::Conditions;
    const bool fixed = conditions && rule.defaults;
    const auto count = std::ranges::count_if(m_ruleFields, [conditions](const Setting* field) {
      return condition(*field) == conditions;
    });
    auto section = column(10);
    auto heading = row(9);
    heading->addChild(icon(conditions ? "filter" : "adjustments-horizontal", 19));
    heading->addChild(text(
        i18n::tr(conditions ? "settings.rules.when" : "settings.rules.then"), 17, ColorRole::OnSurface,
        FontWeight::SemiBold
    ));
    if (conditions && count > 1) {
      heading->addChild(text(i18n::tr("settings.rules.all"), 13, ColorRole::OnSurfaceVariant));
    }
    heading->addChild(ui::spacer());
    const bool available = !fixed && std::ranges::any_of(settings(), [&](const Setting& field) {
      return field.page == "rules" && condition(field) == conditions && !std::ranges::contains(m_ruleFields, &field);
    });
    if (available && (conditions || count)) {
      auto add = button(
          i18n::tr(conditions ? "settings.rules.condition" : "settings.rules.effect"), "plus",
          [this, kind] { openRulePicker(kind); }, ButtonVariant::Ghost, 32
      );
      add->inputArea()->setTabFocusKey(conditions ? "add-condition" : "add-action");
      heading->addChild(std::move(add));
    }
    section->addChild(std::move(heading));
    if (fixed || (conditions && !count)) {
      auto match = card(13);
      match->addChild(text(summary(rule, true), 14, ColorRole::OnSurface, FontWeight::Medium, 0));
      if (fixed) {
        match->addChild(text(i18n::tr("settings.rules.fixed"), 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0));
      }
      section->addChild(std::move(match));
    } else if (!count) {
      auto add = button(
          i18n::tr("settings.rules.choose-action"), "plus", [this, kind] { openRulePicker(kind); },
          ButtonVariant::Outline, 44
      );
      add->inputArea()->setTabFocusKey("add-action");
      section->addChild(std::move(add));
    } else {
      for (const auto* field : m_ruleFields) {
        if (condition(*field) != conditions) {
          continue;
        }
        auto block = column(8);
        if (field->windowPattern()) {
          addPatternRows(*block, *field);
        } else {
          auto line = row(8);
          const bool inherited = rule.defaults && rule.defaults->contains(field->id);
          const bool full = field->control == Control::List || field->control == Control::MultiSelect;
          if (inherited || !available) {
            line->addChild(text(field->title(), 14, ColorRole::OnSurface, FontWeight::Medium, 0));
          } else {
            line->addChild(ruleFieldButton(*field));
          }
          line->addChild(ui::spacer());
          if (!full) {
            line->addChild(control(*field, nullptr));
          }
          auto remove = button(
              "", inherited ? "arrow-back-up" : "x", [this, field] { removeRuleField(*field); }, ButtonVariant::Ghost,
              30
          );
          remove->setTooltip(
              i18n::tr(
                  inherited ? "settings.rules.reset-field" : "settings.rules.remove-field", "field", field->title()
              )
          );
          line->addChild(std::move(remove));
          block->addChild(std::move(line));
          if (field->control == Control::List) {
            addListEditor(*block, *field);
          } else if (full) {
            block->addChild(control(*field, nullptr));
          }
        }
        if (m_pickerFocus == field->id || m_pickerFocus.starts_with(field->id + "-")) {
          body.requestScrollIntoView(block.get());
        }
        section->addChild(std::move(block));
      }
    }
    body.content()->addChild(std::move(section));
  }
} // namespace pollen
