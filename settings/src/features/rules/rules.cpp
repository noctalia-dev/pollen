#include "backends/umbriel/rule_targets.h"
#include "catalog/value_codec.h"
#include "features/rules/rules_editor.h"
#include "i18n/i18n.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <set>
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
      return i18n::tr(
          collectionKind(page) == CollectionKind::LayerRules ? "settings.rules.all-layers"
                                                             : "settings.collections.all-windows"
      );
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

    // The row's icon stands for the label field, so its title is left out.
    std::string summary(const Record& rule, std::string_view page, bool conditions, std::string_view labelKey) {
      StringList parts;
      std::set<std::string_view> shownInPair;
      for (const auto& field : settings()) {
        if (field.page != page
            || field.ruleCondition != conditions
            || !rule.fields.contains(field.id)
            || shownInPair.contains(field.id)) {
          continue;
        }
        if (!field.pairLabelKey.empty() && rule.fields.contains(field.pairedWith)) {
          const auto& second = setting(field.pairedWith);
          parts.push_back(
              i18n::tr(
                  field.pairLabelKey, "x", ruleValue(field, rule.fields.at(field.id)), "y",
                  ruleValue(second, rule.fields.at(second.id))
              )
          );
          shownInPair.insert(second.id);
          continue;
        }
        auto value = ruleValue(field, rule.fields.at(field.id));
        if (field.control == Control::OptionalStepper && !value.empty()) {
          value += field.unit;
        }
        if (field.rulePattern()) {
          if (!value.empty()) {
            parts.push_back(field.id == labelKey ? value : field.title() + " · " + value);
          }
        } else if (field.bareSummary) {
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

  void RulesEditor::discard() {
    m_host.model.ruleDraft.reset();
    m_host.listPicker().clear();
    m_picker.reset();
    m_fields.clear();
    m_patterns.clear();
    m_targets.clear();
    m_manualTarget = false;
    m_replaceField = nullptr;
    m_category.clear();
  }

  void RulesEditor::addList(Flex& content, const std::string& page) {
    auto& rules = m_host.model.collections.at(page);
    auto section = column(Style::spaceSm);
    auto heading = row();
    heading->addChild(sectionTitle(i18n::trp("settings.rules.count", static_cast<long>(rules.entries.size()))));
    if (!rules.entries.empty() && !rules.changed()) {
      heading->addChild(
          text("· " + i18n::tr("settings.controls.inherited"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant)
      );
    }
    heading->addChild(ui::spacer());
    auto add = addButton(i18n::tr("settings.rules.add"), [this, page] { edit(page, {}); });
    add->inputArea()->setTabFocusKey("add-rule");
    heading->addChild(std::move(add));
    section->addChild(std::move(heading));
    auto list = card(Style::spaceXs, 0);
    for (std::size_t i = 0; i < rules.entries.size(); ++i) {
      const auto& rule = rules.entries[i];
      auto line = row(Style::spaceSm);
      line->setPadding(Style::spaceSm);
      line->addChild(icon(
          collectionKind(page) == CollectionKind::LayerRules ? "layers-subtract"
              : rule.fields.contains(rules.labelKey)         ? "apps"
                                                             : "app-window",
          Style::fontSizeTitle
      ));
      line->addChild(copyBlock(
          summary(rule, page, true, rules.labelKey), summary(rule, page, false, rules.labelKey), Style::fontSizeBody
      ));
      auto editButton =
          button("", "edit", [this, page, i] { edit(page, i); }, ButtonVariant::Ghost, Style::controlHeightSm);
      editButton->inputArea()->setTabFocusKey("edit-rule-" + std::to_string(i));
      editButton->setTooltip(i18n::tr("settings.rules.edit"));
      line->addChild(std::move(editButton));
      m_host.addEntryActions(*line, rules, i);
      list->addChild(std::move(line));
    }
    if (rules.entries.empty()) {
      list->setPadding(Style::spaceLg);
      list->addChild(text(
          i18n::tr(
              collectionKind(page) == CollectionKind::LayerRules ? "settings.rules.no-layers"
                                                                 : "settings.rules.no-windows"
          ),
          Style::fontSizeBody, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0
      ));
    }
    section->addChild(std::move(list));
    content.addChild(std::move(section));
    if (const auto& highlight = m_host.navigation.highlight(); !highlight.empty() && !m_host.dialogs.isOpen()) {
      const auto& field = setting(highlight);
      m_host.navigation.clearHighlight();
      edit(page, {}, &field);
    }
  }

  void RulesEditor::edit(const std::string& page, std::optional<std::size_t> index, const Setting* field) {
    m_host.clearFeedback();
    m_host.model.editRule(page, index);
    m_targets = umbriel::ruleTargets(m_host.umbriel.writableSocket(), page);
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
      if (item.alwaysInRule) {
        m_fields.push_back(&item);
        continue;
      }
      if (!rule.fields.contains(item.id)) {
        continue;
      }
      const auto& value = rule.fields.at(item.id);
      if (item.ruleCondition && std::holds_alternative<StringList>(value) && std::get<StringList>(value).empty()) {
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
    m_host.dialogs.open([this] { return dialog(); }, field && field->alwaysInRule ? field->id : std::string{});
    if (!index && (!field || !field->ruleCondition)) {
      returnFromPicker(&setting(m_host.model.collections.at(page).labelKey));
    }
    if (field && field->alwaysInRule) {
      m_host.dialogs.rebuild(field->id);
    } else if (field) {
      returnFromPicker(field);
    }
  }

  Dialog RulesEditor::dialog() {
    if (m_picker) {
      return fieldDialog(*m_picker);
    }
    const auto& draft = *m_host.model.ruleDraft;
    const bool edit = draft.index.has_value();
    return {
        .glyph = "list-details",
        .title = collectionKind(draft.page) == CollectionKind::LayerRules
            ? i18n::tr(edit ? "settings.rules.edit-layer" : "settings.rules.add-layer")
            : i18n::tr(edit ? "settings.rules.edit-window" : "settings.rules.add-window"),
        .width = kFormWidth,
        .height = kFormHeight,
        .content =
            DraftContent{
                .fill =
                    [this](ScrollView& body, Flex& footer) {
                      body.content()->setPadding(Style::spaceSm, 0, Style::spaceMd, 0);
                      body.content()->setGap(18);
                      addSection(body, RuleSection::Conditions);
                      addSection(body, RuleSection::Changes);
                      addSaveActions(
                          footer, i18n::tr("settings.rules.save"), i18n::tr("settings.rules.save-hint"),
                          [this] { save(); }, [this] { m_host.dialogs.close(); }
                      );
                    },
            },
        .submit = [this] { save(); },
        .onClose = [this] { discard(); },
    };
  }

  Dialog RulesEditor::fieldDialog(RuleSection section) {
    return {
        .title = i18n::tr(section == RuleSection::Conditions ? "settings.rules.condition" : "settings.rules.effect"),
        .width = kFormWidth,
        .height = kFormHeight,
        .content =
            OptionContent{
                .placeholder = i18n::tr("settings.window.search"),
                .empty = i18n::tr("settings.search.empty"),
                .fill =
                    [this, section](Flex& list, std::string_view query, std::size_t /*limit*/) {
                      const auto fields = options(section, query, m_category);
                      const bool grouped = !fields.empty() && fields.front()->group != fields.back()->group;
                      std::string_view category;
                      for (const auto* field : fields) {
                        if (grouped && category != field->group) {
                          auto heading = column(0);
                          heading->setPadding(category.empty() ? 0 : 14, 10, 4, 10);
                          heading->addChild(sectionTitle(i18n::tr("settings.navigation.groups." + field->group)));
                          list.addChild(std::move(heading));
                          category = field->group;
                        }
                        list.addChild(optionItem(field->title(), field->description(), [this, field] {
                          returnFromPicker(field);
                        }));
                      }
                      return fields.size();
                    },
                .submit =
                    [this, section](std::string_view query) {
                      const auto fields = options(section, query, m_category);
                      if (fields.empty()) {
                        return;
                      }
                      const auto exact =
                          std::ranges::find(fields, StringUtils::normalizeForSearch(query), [](const Setting* field) {
                            return StringUtils::normalizeForSearch(field->title());
                          });
                      returnFromPicker(exact == fields.end() ? fields.front() : *exact);
                    },
                .addFilter = section == RuleSection::Changes
                    ? std::function<void(Flex&)>([this](Flex& line) { addCategoryFilter(line); })
                    : nullptr,
            },
        .back = [this] { returnFromPicker(); },
        .onClose = [this] { discard(); },
    };
  }

  void RulesEditor::addCategoryFilter(Flex& line) {
    StringList groups{""}, names{i18n::tr("settings.rules.all-groups")};
    for (const auto* field : options(RuleSection::Changes)) {
      if (groups.back() != field->group) {
        groups.push_back(field->group);
        names.push_back(i18n::tr("settings.navigation.groups." + field->group));
      }
    }
    if (groups.size() <= 2) {
      return;
    }
    line.addChild(
        ui::select({
            .options = std::move(names),
            .selectedIndex = static_cast<std::size_t>(std::ranges::find(groups, m_category) - groups.begin()),
            .controlHeight = Style::controlHeight,
            .width = 210,
            .height = Style::controlHeight,
            .onSelectionChanged = [this, groups](std::size_t i, std::string_view) {
              m_category = groups.at(i);
              m_host.dialogs.refreshOptions();
            },
        })
    );
  }

  void RulesEditor::save() {
    m_host.clearFocus();
    for (const auto* field : m_fields) {
      if (field->alwaysInRule) {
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
          || (field->control == Control::Color && !configValue(*field, m_host.model.get(*field)))
          || (field->control == Control::MultiSelect && std::get<StringList>(m_host.model.get(*field)).empty())) {
        m_host.feedback(i18n::tr("settings.rules.incomplete", "field", field->title()), Notice::Warning);
        return;
      }
    }
    if (!m_host.model.applyRule()) {
      m_host.feedback(i18n::tr("settings.rules.missing"), Notice::Warning);
      return;
    }
    m_host.dialogs.close();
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
          || field.ruleCondition != (section == RuleSection::Conditions)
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
    if (m_picker) {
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

  void RulesEditor::openPicker(RuleSection section, const Setting* replace) {
    m_picker = section;
    m_replaceField = replace;
    m_category.clear();
    m_host.dialogs.rebuild(
        replace                                  ? "choose-" + replace->id
            : section == RuleSection::Conditions ? "add-condition"
                                                 : "add-action"
    );
  }

  void RulesEditor::returnFromPicker(const Setting* field) {
    m_picker.reset();
    m_category.clear();
    const auto* replace = std::exchange(m_replaceField, nullptr);
    if (!field) {
      m_host.dialogs.rebuild();
      return;
    }
    // A new rule starts with an empty target. Reuse that row for a title-only or layer-only match.
    if (!replace && field->ruleCondition && !m_host.model.ruleDraft->index) {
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
    } else if (field->control == Control::Choice && field->source != ChoiceSource::Outputs) {
      const auto& first = field->choices.front();
      m_host.model.set(*field, field->choices.at(first == "Inherit" || first == "Any" ? 1 : 0));
    } else if (field->control == Control::Range || field->control == Control::List) {
      m_host.model.set(*field, field->initial);
    } else if (field->control == Control::OptionalStepper) {
      m_host.model.set(*field, std::optional(std::clamp(0, field->minimum, field->maximum)));
    }
    m_host.dialogs.rebuild(field->id);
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
    m_host.dialogs.rebuild(field.ruleCondition ? "add-condition" : "add-action");
  }

  void RulesEditor::addPatternRows(Flex& rows, const Setting& field) {
    const auto& patterns = m_patterns.at(field.id);
    const auto placeholder =
        field.placeholderKey.empty() ? std::string("settings.rules.example-tag") : field.placeholderKey;
    for (std::size_t i = 0; i < patterns.size(); ++i) {
      auto line = row(Style::spaceSm);
      if (i) {
        line->addChild(text(i18n::tr("settings.rules.or"), Style::fontSizeBody, ColorRole::OnSurfaceVariant));
      }
      line->addChild(
          ui::select({
              .options = optionLabels({"Is", "Contains", "Starts with", "Ends with", "Matches regex"}),
              .selectedIndex = static_cast<std::size_t>(patterns[i].mode),
              .fontSize = Style::fontSizeCaption,
              .width = 146,
              .height = Style::controlHeight,
              .onSelectionChanged = [this, &field, i](std::size_t index, std::string_view) {
                m_patterns.at(field.id).at(i).mode = static_cast<RulePattern::Mode>(index);
              },
          })
      );
      auto input = ui::input({
          .value = patterns[i].text,
          .placeholder = i18n::tr(placeholder),
          .font = TextFont{.size = Style::fontSizeBody},
          .controlHeight = Style::controlHeight,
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
              m_host.dialogs.rebuild(field.id);
            },
            ButtonVariant::Ghost, Style::controlHeightSm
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
        .placeholder = i18n::tr(
            collectionKind(field.page) == CollectionKind::LayerRules ? "settings.rules.choose-layer"
                                                                     : "settings.rules.choose-app"
        ),
        .fontSize = Style::fontSizeBody,
        .width = 310,
        .height = Style::controlHeight,
        .onSelectionChanged = [this, &field](std::size_t index, std::string_view) {
          if (index < m_targets.size()) {
            m_patterns.at(field.id).front().text = m_targets[index];
          } else if (index == m_targets.size()) {
            m_manualTarget = true;
            m_host.dialogs.rebuild(field.id);
          } else {
            removeField(field);
          }
        },
    });
  }

  std::unique_ptr<Flex> RulesEditor::fieldRow(const Setting& field, bool canReplace, bool onlyCondition) {
    auto block = column(Style::spaceXs);
    block->setPadding(Style::spaceSm, Style::spaceMd);
    auto line = row(Style::spaceSm);
    if (canReplace) {
      auto choose = button(
          field.title(), "", [this, &field] { openPicker(RuleSection::Conditions, &field); }, ButtonVariant::Ghost,
          Style::controlHeightSm
      );
      choose->addChild(icon("chevron-down", Style::fontSizeBody, ColorRole::OnSurface));
      choose->inputArea()->setTabFocusKey("choose-" + field.id);
      choose->setTooltip(field.description().empty() ? field.title() : field.description());
      line->addChild(std::move(choose));
      line->addChild(ui::spacer());
    } else {
      line->addChild(copyBlock(field.title(), field.alwaysInRule ? field.description() : ""));
    }
    const bool full = field.control == Control::List || field.control == Control::MultiSelect;
    bool manual = false;
    bool removable = !field.alwaysInRule;
    if (field.rulePattern()) {
      if (auto target = targetSelect(field, onlyCondition)) {
        // A single target already offers All windows or All layers in the list.
        removable = !onlyCondition;
        line->addChild(std::move(target));
      } else {
        manual = true;
        line->addChild(addButton(i18n::tr("settings.rules.alternative"), [this, &field] {
          auto& values = m_patterns.at(field.id);
          values.push_back({values.back().mode, {}});
          m_host.dialogs.rebuild(field.id + "-" + std::to_string(values.size() - 1));
        }));
      }
    } else if (!full) {
      line->addChild(m_host.makeControl(field));
    }
    if (removable) {
      auto remove =
          button("", "x", [this, &field] { removeField(field); }, ButtonVariant::Ghost, Style::controlHeightSm);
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
      return field->ruleCondition == conditions;
    });
    const auto* title = conditions ? "settings.rules.conditions" : "settings.rules.settings";
    auto section = column(Style::spaceSm);
    auto heading = row(Style::spaceSm);
    heading->addChild(sectionTitle(i18n::tr(title)));
    heading->addChild(ui::spacer());
    const bool available = !options(kind).empty();
    if (available) {
      auto add = addButton(i18n::tr(conditions ? "settings.rules.condition" : "settings.rules.effect"), [this, kind] {
        openPicker(kind);
      });
      add->inputArea()->setTabFocusKey(conditions ? "add-condition" : "add-action");
      heading->addChild(std::move(add));
    }
    section->addChild(std::move(heading));
    if (conditions && count > 1) {
      section->addChild(text(i18n::tr("settings.rules.all"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
    }
    auto group = card(3, 0);
    if (!count) {
      group->setPadding(Style::spaceLg);
      group->addChild(
          text(allTargets(m_host.model.ruleDraft->page), Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium)
      );
    }
    for (const auto* field : m_fields) {
      if (field->ruleCondition != conditions) {
        continue;
      }
      auto block = fieldRow(*field, conditions && available, conditions && count == 1);
      const auto& focus = m_host.dialogs.focus();
      if (focus == field->id || focus.starts_with(field->id + "-")) {
        body.requestScrollIntoView(block.get());
      }
      group->addChild(std::move(block));
    }
    section->addChild(std::move(group));
    body.content()->addChild(std::move(section));
  }
} // namespace pollen
