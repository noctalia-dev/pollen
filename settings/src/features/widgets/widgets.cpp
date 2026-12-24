#include "features/widgets/widget_labels.h"
#include "features/widgets/widgets_editor.h"
#include "i18n/i18n.h"
#include "icons/desktop_entry.h"
#include "pollen-desktop-ipc/bar.h"
#include "pollen-desktop-ipc/plugin_id.h"
#include "ui/action_overlay.h"
#include "ui/controls/collapsible.h"
#include "ui/controls/drop_zone.h"
#include "ui/controls/input.h"
#include "ui/controls/list_editor.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select.h"
#include "ui/item_state.h"
#include "ui/picker_field.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <ranges>
#include <set>

namespace pollen {
  using namespace parts;

  WidgetsEditor::WidgetsEditor(WidgetsHost host) : m_host(std::move(host)) {}

  void WidgetsEditor::resetSurfaceState() {
    if (editing()) {
      m_host.clearFocus();
      m_host.model.selectWidget({});
    }
    m_group.reset();
    m_barAction = BarAction::None;
    m_manageBars = false;
  }

  namespace {
    std::unique_ptr<ui::ActionItem>
    barCard(const Model& model, std::size_t index, bool managing, std::function<void()> select) {
      const auto& bar = model.bars()[index];
      const bool chosen = model.selectedBar() == index;
      const auto value = [&](std::string_view id) -> const Value& {
        return chosen ? model.get(id) : bar.base.at(std::string(id));
      };
      const auto& edge = std::get<std::string>(value("bar.position"));
      auto summary = optionLabel(edge);
      if (!std::get<bool>(value("bar.enabled"))) {
        summary += " · " + i18n::tr("settings.options.off");
      }

      const auto* glyph = edge == "Bottom" ? "layout-bottombar"
          : edge == "Left"                 ? "layout-sidebar"
          : edge == "Right"                ? "layout-sidebar-right"
                                           : "layout-navbar";
      auto item = choiceCard(
          glyph, managing ? std::to_string(index + 1) + ". " + bar.name : bar.name, summary, chosen, std::move(select)
      );
      item->setTabFocusKey("bar-select-" + bar.name);
      return item;
    }
  } // namespace

  void WidgetsEditor::addSurfaceManagement(Flex& content, float contentWidth) {
    const auto& profile = m_host.model.surfaceProfile();
    const bool editable = m_host.canEditDesktop();
    auto edit = [this](auto action) {
      return [this, action = std::move(action)] {
        if (m_host.canEditDesktop() && action()) {
          m_host.saveDesktop();
          m_host.requestBody();
        }
      };
    };
    auto manager = column(Style::spaceSm);
    const auto& bars = m_host.model.bars();
    const auto selected = m_host.model.selectedBar();
    if (m_barAction != BarAction::None && profile.name != m_actionBar) {
      m_barAction = BarAction::None;
    }
    const auto begin = [this](BarAction action) {
      return [this, action] {
        m_barAction = action;
        m_actionBar = m_host.model.surfaceProfile().name;
        m_surfaceNameDraft = action == BarAction::Rename ? m_host.model.surfaceProfile().name : "";
        m_host.requestBody();
      };
    };
    auto header = row();
    auto title = sectionTitle(i18n::tr(m_manageBars ? "settings.widgets.bar-order" : "settings.widgets.bars"));
    title->setFlexGrow(1);
    header->addChild(std::move(title));
    header->addChild(button(
        i18n::tr(m_manageBars ? "settings.widgets.done" : "settings.widgets.manage"), "",
        [this] {
          m_manageBars = !m_manageBars;
          m_barAction = BarAction::None;
          m_host.requestBody();
        },
        ButtonVariant::Ghost, Style::controlHeightSm
    ));
    auto add = addButton(i18n::tr("settings.widgets.add-bar"), begin(BarAction::Add));
    add->setEnabled(editable);
    header->addChild(std::move(add));
    manager->addChild(std::move(header));
    if (m_manageBars && bars.size() > 1) {
      manager->addChild(text(
          i18n::tr("settings.widgets.order-hint"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant,
          FontWeight::Normal, 0
      ));
    }
    addChoiceRows(
        *manager, contentWidth, bars.size(),
        [this](std::size_t i) {
          return barCard(m_host.model, i, m_manageBars, [this, i] {
            if (m_host.model.selectedBar() != i) {
              m_host.model.selectBar(i);
              m_barAction = BarAction::None;
              m_host.requestBody();
            }
          });
        },
        m_manageBars
    );
    const bool canRename = editable && !profile.fromFile;
    const bool canRemove = canRename && bars.size() > 1;
    if (m_manageBars && m_barAction == BarAction::None) {
      auto commands = row(Style::spaceXs);
      commands->setWrap(true);
      if (bars.size() > 1) {
        for (int delta : {-1, 1}) {
          auto move = button(
              i18n::tr(delta < 0 ? "settings.collections.move-up" : "settings.collections.move-down"), "",
              edit([this, delta] { return m_host.model.moveBar(delta); }), ButtonVariant::Outline,
              Style::controlHeightSm
          );
          move->setEnabled(editable && (delta < 0 ? selected > 0 : selected + 1 < bars.size()));
          commands->addChild(std::move(move));
        }
      }
      auto rename = button(
          i18n::tr("settings.widgets.rename"), "edit", begin(BarAction::Rename), ButtonVariant::Ghost,
          Style::controlHeightSm
      );
      rename->setEnabled(canRename);
      commands->addChild(std::move(rename));
      auto remove = button(
          i18n::tr("settings.widgets.remove-bar"), "trash", begin(BarAction::Remove), ButtonVariant::Ghost,
          Style::controlHeightSm
      );
      remove->setEnabled(canRemove);
      commands->addChild(std::move(remove));
      manager->addChild(std::move(commands));
    }
    const bool adding = m_barAction == BarAction::Add;
    if ((adding && editable) || (m_barAction == BarAction::Rename && canRename)) {
      auto field = row(Style::spaceSm);
      field->addChild(
          ui::input({
              .value = m_surfaceNameDraft,
              .placeholder = i18n::tr("settings.widgets.bar-name"),
              .controlHeight = Style::controlHeight,
              .flexGrow = 1,
              .onChange = [this](const std::string& v) { m_surfaceNameDraft = v; },
          })
      );
      field->addChild(button(
          i18n::tr(adding ? "settings.widgets.create" : "settings.widgets.rename"), "check", edit([this, adding] {
            if (adding ? m_host.model.addBar(m_surfaceNameDraft) : m_host.model.renameBar(m_surfaceNameDraft)) {
              m_barAction = BarAction::None;
              return true;
            }
            m_host.feedback(i18n::tr("settings.widgets.invalid-name"), Notice::Warning);
            return false;
          }),
          ButtonVariant::Primary, Style::controlHeight
      ));
      field->addChild(button(i18n::tr("common.cancel"), "x", begin(BarAction::None)));
      manager->addChild(std::move(field));
    }
    if (m_barAction == BarAction::Remove && canRemove) {
      auto confirm = column(Style::spaceXs);
      confirm->addChild(text(
          i18n::tr("settings.widgets.confirm-remove", "name", m_host.model.surfaceProfile().name), Style::fontSizeBody,
          ColorRole::Error, FontWeight::Medium, 0
      ));
      auto actions = row(Style::spaceSm);
      actions->addChild(button(
          i18n::tr("settings.widgets.remove-bar"), "trash", edit([this] {
            m_barAction = BarAction::None;
            return m_host.model.deleteBar();
          }),
          ButtonVariant::Destructive, Style::controlHeight
      ));
      actions->addChild(button(i18n::tr("common.cancel"), "x", begin(BarAction::None)));
      confirm->addChild(std::move(actions));
      manager->addChild(std::move(confirm));
    }

    addDisplayScope(*manager, contentWidth, false);
    content.addChild(std::move(manager));
  }

  void WidgetsEditor::addDisplayScope(Flex& content, float contentWidth, bool widget) {
    const auto& profile = m_host.model.surfaceProfile();
    const auto& current = m_host.model.monitorScope();
    if (m_host.model.monitors().size() > 1 || !profile.overrides.empty() || !current.empty()) {
      StringList scopes{""};
      for (const auto& monitor : m_host.model.monitors()) {
        if (m_host.model.canSelectMonitorScope(monitor.name)) {
          scopes.push_back(monitor.name);
        }
      }
      for (const auto& [name, _] : profile.overrides) {
        if (!std::ranges::contains(scopes, name)) {
          scopes.push_back(name);
        }
      }
      if (widget) {
        std::erase_if(scopes, [this](const auto& name) { return !m_host.model.canSelectWidgetScope(name); });
      }
      StringList labels;
      for (const auto& name : scopes) {
        if (name.empty()) {
          labels.push_back(i18n::tr("settings.widgets.shared-settings"));
          continue;
        }
        const bool custom = customizedDisplay(
            profile, name, widget ? std::string_view(m_host.model.selectedWidget()) : std::string_view{}
        );
        labels.push_back(custom ? i18n::tr("settings.widgets.custom-display", "name", name) : name);
      }
      auto scope = contentWidth < 620 ? column() : row(Style::spaceMd);
      scope->addChild(copyBlock(
          i18n::tr("settings.widgets.editing"),
          i18n::tr(current.empty() ? "settings.widgets.shared-hint" : "settings.widgets.display-hint"),
          Style::fontSizeBody
      ));
      auto controls = row();
      controls->addChild(
          ui::select({
              .options = std::move(labels),
              .selectedIndex = static_cast<std::size_t>(std::ranges::find(scopes, current) - scopes.begin()),
              .width = std::min(240.F, contentWidth * .4F),
              .height = Style::controlHeight,
              .onSelectionChanged = [this, scopes = std::move(scopes)](std::size_t i, std::string_view) {
                if (scopes[i] == m_host.model.monitorScope()) {
                  return;
                }
                m_host.closeListPicker();
                m_group.reset();
                m_host.model.selectMonitorScope(scopes[i]);
                m_host.requestBody();
              },
          })
      );
      if (!widget && profile.overrides.contains(current) && !profile.fileMonitors.contains(current)) {
        auto reset = button(
            i18n::tr("settings.widgets.reset-display"), "refresh",
            [this] {
              if (m_host.canEditDesktop()) {
                m_host.model.removeMonitorOverride();
                m_host.saveDesktop();
                m_host.requestBody();
              }
            },
            ButtonVariant::Ghost, Style::controlHeightSm
        );
        reset->setEnabled(m_host.canEditDesktop());
        controls->addChild(std::move(reset));
      }
      scope->addChild(std::move(controls));
      content.addChild(std::move(scope));
    }
  }

  namespace {
    std::string layoutCaption(const Model& model, const std::string& name, std::string caption) {
      const auto* group = model.group(name);
      if (!(group ? group->enabled : model.widgetEnabled(name))) {
        return i18n::tr("settings.widgets.disabled-caption", "name", caption);
      }
      return caption;
    }

    std::vector<ListEditorOption>
    matchingPickerOptions(const Model& model, std::string_view target, std::string_view search) {
      const auto query = StringUtils::normalizeForSearch(search);
      std::vector<ListEditorOption> options;
      if (Model::isHomeColumn(target)) {
        for (const auto& entry : model.homeControls) {
          if (model.canAddHomeControl(entry)) {
            const auto kind = i18n::tr(entry.tile ? "settings.control-center.tile" : "settings.control-center.card");
            options.push_back({entry.id, entry.label + " · " + kind, entry.icon});
          }
        }
      } else {
        options.reserve(model.widgetTypes.size());
        for (const auto& widget : model.widgetTypes) {
          options.push_back({widget.type, widgetLabel(widget), widget.icon});
        }
      }
      std::erase_if(options, [&](const ListEditorOption& option) {
        return !StringUtils::normalizeForSearch(option.label).contains(query)
            && !StringUtils::normalizeForSearch(option.value).contains(query);
      });
      std::ranges::sort(options, {}, &ListEditorOption::label);
      return options;
    }
  } // namespace

  void WidgetsEditor::addWidgetSections(Flex& content, float contentWidth) {
    auto options = widgetOptions(m_host.model);
    auto sections = column(Style::spaceSm);
    sections->addChild(sectionTitle(i18n::tr("settings.navigation.groups.widget-sections")));
    const float marker = 2 * Style::focusRingWidth;
    // Drop markers sit in the card's padding, so the widgets line up with the header on both sides.
    const float lanePad = Style::spaceMd - marker;
    const float sectionW = contentWidth - 2 - 2 * lanePad;
    const float gap = Style::spaceXs;
    const float columns = std::clamp(std::floor(sectionW / (Style::controlHeightLg * 5)), 1.F, 3.F);
    const float chipW = sectionW / columns - 2 * marker;
    for (const auto& slot : barSlots) {
      const std::string key(slot.id);
      const auto& def = setting(key);
      const auto& items = std::get<StringList>(m_host.model.get(def));
      const bool editable = m_host.canEditDesktop() && m_host.model.supported(def);
      auto section = card(Style::spaceMd, Style::spaceMd);
      section->setPadding(Style::spaceMd, lanePad);
      if (key == m_host.navigation.highlight()) {
        m_host.setHighlightNode(section.get());
      }
      auto title = row(Style::spaceSm);
      title->setPadding(0, marker);
      title->addChild(icon(slot.icon, Style::fontSizeTitle));
      title->addChild(text(i18n::tr(slot.titleKey), Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold));
      title->addChild(text(std::to_string(items.size()), Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
      title->addChild(ui::spacer());
      if (std::ranges::count_if(
              items, [](const auto& item) { return !item.starts_with(desktop::ipc::kGroupTokenPrefix); }
          )
          >= 2) {
        auto group = button(
            i18n::tr("settings.widgets.select"), "", [this, key] { chooseMembers(key); }, ButtonVariant::Ghost,
            Style::controlHeightSm
        );
        group->setEnabled(editable && m_host.model.groups().edit != BarEdit::Unsupported);
        title->addChild(std::move(group));
      }
      auto add = addButton(i18n::tr("settings.widgets.add"), [this, key] { openPicker(key); });
      add->inputArea()->setTabFocusKey(key + ".add");
      add->setEnabled(editable);
      title->addChild(std::move(add));
      section->addChild(std::move(title));
      if (auto hint = displayException(m_host.model, def); !hint.empty()) {
        section->addChild(text(hint, Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
      }
      auto itemsFlow = row(0);
      itemsFlow->setWrap(true);
      itemsFlow->setAlign(FlexAlign::Center);
      const ReorderLane lane{m_host.dragController, ReorderKind::Bar, key, editable};
      const float height = Style::controlHeightLg + 2 * gap;
      for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& name = items[i];
        const auto type = m_host.model.widgetType(name);
        const auto* group = m_host.model.group(name);
        auto& option = options[name];
        std::string caption;
        if (group) {
          caption = i18n::tr("settings.widgets.group-size", "count", std::to_string(group->members.size()));
          option = {{}, "layers-subtract"};
          for (const auto& member : group->members) {
            if (!option.label.empty()) {
              option.label += ", ";
            }
            option.label += layoutCaption(m_host.model, member, options.at(member).label);
          }
          if (option.label.empty()) {
            option.label = caption;
          }
        } else {
          caption = option.label;
        }
        std::vector<std::unique_ptr<Button>> actions;
        std::function<void()> configure;
        if (group || !type.empty()) {
          if (group) {
            configure = [this, key, name, i] {
              m_group = GroupPlacement{key, name, i};
              openGroup();
            };
          } else {
            configure = [this, name] { openEditor(name); };
          }
          auto config = button("", "settings", configure, ButtonVariant::Ghost, Style::controlHeightSm);
          config->setTooltip(i18n::tr("settings.widgets.configure", "name", option.label));
          actions.push_back(std::move(config));
        }
        if (!group) {
          auto remove = button(
              "", "x",
              [this, &def, i] {
                if (!m_host.canEditDesktop()) {
                  return;
                }
                auto list = std::get<StringList>(m_host.model.get(def));
                if (i < list.size()) {
                  list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
                  if (m_host.model.set(def, std::move(list))) {
                    m_host.config.commit(def);
                  }
                }
              },
              ButtonVariant::Ghost, Style::controlHeightSm
          );
          remove->setTooltip(i18n::tr("settings.widgets.remove", "name", option.label));
          actions.push_back(std::move(remove));
        }
        itemsFlow->addChild(reorderChip(
            lane, i, chipW + 2 * marker, height, FlexDirection::Horizontal, option.icon,
            layoutCaption(m_host.model, name, std::move(caption)),
            group
                ? option.label
                : option.label + "\n" + i18n::tr(type.empty() ? "settings.controls.reorder" : "settings.widgets.drag"),
            std::move(configure), std::move(actions)
        ));
      }
      if (items.empty()) {
        itemsFlow->setPadding(0, marker);
        auto emptySection = insertionZone(lane, 0, sectionW - 2 * marker, height, gap);
        emptySection->setZoneBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
        emptySection->setPadding(Style::spaceSm, Style::spaceMd);
        emptySection->addChild(
            text(i18n::tr("settings.widgets.drop"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant)
        );
        itemsFlow->addChild(std::move(emptySection));
      } else if (const auto used = items.size() % static_cast<std::size_t>(columns); used != 0) {
        // Dropping in the unused part of the last row appends to this section.
        itemsFlow->addChild(insertionZone(
            lane, items.size(), sectionW - static_cast<float>(used) * (chipW + 2 * marker) - gap, height, gap
        ));
      }
      section->addChild(std::move(itemsFlow));
      sections->addChild(std::move(section));
    }
    content.addChild(std::move(sections));
  }

  void WidgetsEditor::chooseMembers(std::string lane) {
    const auto& model = m_host.model;
    m_host.dialogs.open([this, lane, items = std::make_shared<const StringList>(std::get<StringList>(model.get(lane))),
                         bar = model.surfaceProfile().name, scope = model.monitorScope(),
                         selected = std::make_shared<std::set<std::size_t>>()] {
      const bool adding = m_group.has_value();
      const auto cancel = [this, adding] {
        if (adding) {
          openGroup();
        } else {
          m_host.dialogs.close();
        }
      };
      std::function<void()> apply;
      if (selected->size() >= (adding ? 1U : 2U)) {
        apply = [this, selected, lane, items, scope, bar, adding] {
          auto& current = m_host.model;
          if (!m_host.canEditDesktop()
              || bar != current.surfaceProfile().name
              || scope != current.monitorScope()
              || *items != std::get<StringList>(current.get(lane))
              || !current.groupWidgets(lane, *selected, adding ? m_group->token : std::string_view{})) {
            m_host.feedback(i18n::tr("settings.controls.unavailable"), Notice::Warning);
            return;
          }
          if (adding) {
            m_group->index -= static_cast<std::size_t>(std::ranges::count_if(*selected, [this](auto i) {
              return i < m_group->index;
            }));
            openGroup();
          } else {
            m_host.dialogs.close();
          }
          saveGroup();
        };
      }
      return Dialog{
          .glyph = "layers-subtract",
          .title = i18n::tr(adding ? "settings.widgets.add-existing" : "settings.widgets.select"),
          .content =
              DraftContent{
                  .fill =
                      [this, items, selected, adding, apply, cancel](ScrollView& body, Flex& footer) {
                        addSaveActions(
                            footer, i18n::tr(adding ? "common.add" : "settings.widgets.group"), "", apply, cancel
                        );
                        auto& content = *body.content();
                        const auto options = widgetOptions(m_host.model);
                        if (!adding) {
                          content.addChild(infoBox(i18n::tr("settings.widgets.group-hint")));
                        }
                        for (std::size_t i = 0; i < items->size(); ++i) {
                          const auto& name = (*items)[i];
                          if (name.starts_with(desktop::ipc::kGroupTokenPrefix)) {
                            continue;
                          }
                          const auto it = options.find(name);
                          if (it == options.end()) {
                            continue;
                          }
                          const auto& option = it->second;
                          auto item = choiceCard(
                              option.icon, layoutCaption(m_host.model, name, option.label), "", selected->contains(i),
                              [this, selected, i] {
                                if (!selected->erase(i)) {
                                  selected->insert(i);
                                }
                                m_host.dialogs.rebuild("group-member-" + std::to_string(i));
                              }
                          );
                          item->setTabFocusKey("group-member-" + std::to_string(i));
                          content.addChild(std::move(item));
                        }
                      }
              },
          .submit = apply,
          .cancel = cancel,
          .onClose = [this] { m_group.reset(); },
      };
    });
  }

  void WidgetsEditor::saveGroup() {
    m_host.saveDesktop();
    m_host.requestBody();
  }

  void WidgetsEditor::openGroup() {
    m_host.model.selectWidget({});
    m_host.closeListPicker();
    m_host.dialogs.open([this] {
      return Dialog{
          .glyph = "layers-subtract",
          .title = i18n::tr("settings.widgets.group-editor"),
          .width = kFormWidth,
          .height = kFormHeight,
          .content = FormContent{.fill = [this](ScrollView& body) { buildGroup(*body.content()); }},
          .onClose = [this] { m_group.reset(); },
      };
    });
  }

  void WidgetsEditor::eject(std::optional<std::size_t> member) {
    auto& model = m_host.model;
    const auto& items = std::get<StringList>(model.get(m_group->lane));
    if (m_host.canEditDesktop()
        && m_group->index < items.size()
        && items[m_group->index] == m_group->token
        && model.ungroup(m_group->lane, m_group->index, member)) {
      const auto& next = std::get<StringList>(model.get(m_group->lane));
      if (!member || m_group->index >= next.size() || next[m_group->index] != m_group->token) {
        m_host.dialogs.close();
      }
      saveGroup();
    }
  }

  void WidgetsEditor::buildGroup(Flex& content) {
    const auto& model = m_host.model;
    const auto& items = std::get<StringList>(model.get(m_group->lane));
    const auto* group = model.group(m_group->token);
    if (!group
        || m_group->index >= items.size()
        || items[m_group->index] != m_group->token
        || !m_host.canEditDesktop()
        || !model.supported(setting(m_group->lane))) {
      content.addChild(infoBox(i18n::tr("settings.controls.unavailable")));
      return;
    }
    addGroupStyle(content, *group);
    const auto options = widgetOptions(model);
    auto& members = optionGroup(
        content, i18n::tr("settings.widgets.members"), {},
        button(
            i18n::tr("settings.widgets.ungroup"), "", [this] { eject({}); }, ButtonVariant::Outline,
            Style::controlHeightSm
        )
    );
    for (std::size_t i = 0; i < group->members.size(); ++i) {
      const auto& member = group->members[i];
      const auto type = model.widgetType(member);
      const auto& option = options.at(member);
      auto line = fieldRow(layoutCaption(model, member, option.label));
      auto action = [&](std::string_view glyph, const std::string& hint, auto run, bool enabled = true) {
        auto control = button("", glyph, std::move(run), ButtonVariant::Ghost, Style::controlHeightSm);
        control->setTooltip(hint);
        control->setEnabled(enabled);
        line->addChild(std::move(control));
      };
      for (int delta : {-1, 1}) {
        const bool up = delta < 0;
        action(
            up ? "arrow-up" : "arrow-down",
            i18n::tr(up ? "settings.collections.move-up" : "settings.collections.move-down"),
            [this, i, up] {
              if (m_host.canEditDesktop()) {
                if (auto* target = m_host.model.editGroup(m_group->token)) {
                  auto& list = target->members;
                  if (i < list.size() && (up ? i > 0 : i + 1 < list.size())) {
                    std::swap(list[i], list[up ? i - 1 : i + 1]);
                    saveGroup();
                  }
                }
              }
            },
            up ? i > 0 : i + 1 < group->members.size()
        );
      }
      action(
          "settings", i18n::tr("settings.widgets.configure", "name", option.label),
          [this, member] { openEditor(member); }, !type.empty()
      );
      action("arrow-right", i18n::tr("settings.widgets.eject"), [this, i] { eject(i); });
      members.addChild(std::move(line));
    }
    auto commands = row();
    commands->setWrap(true);
    commands->setPadding(Style::spaceMd);
    commands->addChild(addButton(i18n::tr("settings.widgets.add"), [this] { openPicker(m_group->token); }));
    if (std::ranges::any_of(items, [](const auto& item) {
          return !item.starts_with(desktop::ipc::kGroupTokenPrefix);
        })) {
      commands->addChild(addButton(i18n::tr("settings.widgets.add-existing"), [this] {
        chooseMembers(m_group->lane);
      }));
    }
    members.addChild(std::move(commands));
  }

  void WidgetsEditor::addGroupStyle(Flex& content, const BarGroup& group) {
    auto& style = optionGroup(content, i18n::tr("settings.widgets.group-style"));
    const auto change = [this, token = group.token](auto field, auto next) {
      if (m_host.canEditDesktop()) {
        if (auto* target = m_host.model.editGroup(token)) {
          target->*field = std::move(next);
          saveGroup();
        }
      }
    };
    const auto toggle = [&](const char* key, bool BarGroup::* field) {
      auto line = fieldRow(i18n::tr(key));
      line->addChild(ui::toggle({.checkedImmediate = group.*field, .onChange = [change, field](bool on) {
                                   change(field, on);
                                 }}));
      style.addChild(std::move(line));
    };
    toggle("settings.widgets.group-enabled", &BarGroup::enabled);
    toggle("settings.widgets.accordion", &BarGroup::accordion);
    if (group.accordion) {
      auto direction = fieldRow(i18n::tr("settings.widgets.direction"));
      direction->addChild(
          ui::select({
              .options = StringList{i18n::tr("settings.widgets.start"), i18n::tr("settings.widgets.end")},
              .selectedIndex = group.towardStart ? 0U : 1U,
              .width = 180,
              .height = Style::controlHeight,
              .onSelectionChanged = [change](std::size_t i, std::string_view) {
                change(&BarGroup::towardStart, i == 0);
              },
          })
      );
      style.addChild(std::move(direction));
    }
    const auto stepper = [](int value, int maximum, auto commit, std::string suffix = " px") {
      return ui::stepper({
          .minValue = 0,
          .maxValue = maximum,
          .step = 1,
          .value = value,
          .valueSuffix = std::move(suffix),
          .height = Style::controlHeight,
          .onValueCommitted = std::move(commit),
      });
    };
    const auto optional = [&](const char* key, auto field, int maximum, int initial) {
      auto line = fieldRow(i18n::tr(key));
      const auto value = group.*field;
      line->addChild(
          ui::select({
              .options = StringList{i18n::tr("settings.widgets.inherit"), i18n::tr("settings.widgets.custom")},
              .selectedIndex = value ? 1U : 0U,
              .width = 150,
              .height = Style::controlHeight,
              .onSelectionChanged = [change, field, initial](std::size_t i, std::string_view) {
                if (i == 0) {
                  change(field, std::nullopt);
                } else {
                  change(field, initial);
                }
              },
          })
      );
      if (value) {
        line->addChild(stepper(static_cast<int>(std::round(*value)), maximum, [change, field](int v) {
          change(field, v);
        }));
      }
      style.addChild(std::move(line));
    };
    optional("settings.widgets.spacing", &BarGroup::spacing, 32, std::get<int>(m_host.model.get("bar.widget_spacing")));
    toggle("settings.widgets.group-background", &BarGroup::backgroundEnabled);
    if (!group.backgroundEnabled) {
      return;
    }
    auto color = [&](const char* key, const std::string& value, auto apply) {
      const auto label = i18n::tr(key);
      auto line = fieldRow(label);
      line->addChild(colorField(m_host.picker, label, value, 232, true, std::move(apply)));
      style.addChild(std::move(line));
    };
    color("settings.widgets.fill", group.fill, [change](const std::string& value) {
      change(&BarGroup::fill, value.empty() ? BarGroup{}.fill : value);
    });
    color("settings.widgets.foreground", group.foreground.value_or(""), [change](const std::string& value) {
      change(&BarGroup::foreground, value.empty() ? std::nullopt : std::optional(value));
    });
    color("settings.widgets.border", group.border.value_or(""), [change](const std::string& value) {
      change(&BarGroup::border, value.empty() ? std::nullopt : std::optional(value));
    });
    if (group.border && !group.border->empty()) {
      auto width = fieldRow(i18n::tr("settings.widgets.border-width"));
      StringList choices;
      for (int i = 0; i <= 16; ++i) {
        choices.push_back(std::format("{} px", i / 2.0));
      }
      width->addChild(
          ui::select({
              .options = std::move(choices),
              .selectedIndex = static_cast<std::size_t>(std::round(group.borderWidth * 2)),
              .width = 140,
              .height = Style::controlHeight,
              .onSelectionChanged = [change](std::size_t i, std::string_view) {
                change(&BarGroup::borderWidth, static_cast<double>(i) / 2);
              },
          })
      );
      style.addChild(std::move(width));
    }
    auto opacity = fieldRow(i18n::tr("settings.widgets.opacity"));
    opacity->addChild(stepper(
        static_cast<int>(std::round(group.opacity * 100)), 100,
        [change](int n) { change(&BarGroup::opacity, n / 100.0); }, "%"
    ));
    style.addChild(std::move(opacity));
    auto padding = fieldRow(i18n::tr("settings.widgets.padding"));
    padding->addChild(stepper(static_cast<int>(std::round(group.padding)), 48, [change](int n) {
      change(&BarGroup::padding, n);
    }));
    style.addChild(std::move(padding));
    optional("settings.widgets.radius", &BarGroup::radius, 80, 12);
  }

  void WidgetsEditor::openPicker(std::string target) {
    m_host.dialogs.open([this, target = std::move(target)] { return pickerDialog(target); });
  }

  Dialog WidgetsEditor::pickerDialog(const std::string& target) {
    const bool home = Model::isHomeColumn(target);
    return {
        .glyph = "apps",
        .title = i18n::tr(home ? "settings.control-center.add" : "settings.widgets.add"),
        .content = OptionContent{
            .placeholder = i18n::tr(home ? "settings.control-center.search" : "settings.widgets.search"),
            .empty = i18n::tr(home ? "settings.control-center.no-results" : "settings.widgets.empty"),
            .fill =
                [this, target](Flex& list, std::string_view query, std::size_t /*limit*/) {
                  const auto options = matchingPickerOptions(m_host.model, target, query);
                  for (const auto& option : options) {
                    auto tile = row(Style::spaceSm);
                    tile->setPadding(Style::spaceXs, kOptionInset);
                    tile->setMinHeight(Style::controlHeight);
                    tile->setStyleRadius(Style::radiusMd);
                    auto glyph = icon(option.icon, Style::fontSizeHeader * 1.1F);
                    auto caption = text(option.label, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium, 0);
                    caption->setFlexGrow(1);
                    ActionOverlayOptions actions{
                        .style = {}, .parts = {{glyph.get(), ColorRole::Primary}, {caption.get()}}
                    };
                    tile->addChild(std::move(glyph));
                    tile->addChild(std::move(caption));
                    if (desktop::ipc::isValidPluginEntryId(option.value)) {
                      auto plugin = icon("puzzle", Style::fontSizeTitle, ColorRole::OnSurfaceVariant);
                      actions.parts.push_back({plugin.get(), ColorRole::OnSurfaceVariant});
                      tile->addChild(std::move(plugin));
                    }
                    list.addChild(
                        ui::actionItem(
                            std::move(tile), [this, target, type = option.value] { selectType(target, type); },
                            std::move(actions)
                        )
                    );
                  }
                  return options.size();
                },
            .submit =
                [this, target](std::string_view query) {
                  if (const auto options = matchingPickerOptions(m_host.model, target, query); !options.empty()) {
                    selectType(target, options.front().value);
                  }
                },
            .gap = Style::spaceXs,
        },
        .back = m_group ? std::function<void()>([this] { openGroup(); }) : nullptr,
        .onClose = [this] { m_group.reset(); },
    };
  }

  void WidgetsEditor::selectType(const std::string& target, std::string type) {
    if (!m_host.canEditDesktop()) {
      return;
    }
    if (Model::isHomeColumn(target)) {
      auto& model = m_host.model;
      const auto& left = setting("control_center.home_left");
      const auto& right = setting("control_center.home_right");
      const auto entry = std::ranges::find(model.homeControls, type, &Model::HomeControl::id);
      m_host.dialogs.close();
      if (model.supported(left)
          && model.supported(right)
          && model.isEnabled(left)
          && model.isEnabled(right)
          && entry != model.homeControls.end()
          && model.canAddHomeControl(*entry)) {
        auto l = std::get<StringList>(model.get(left));
        auto r = std::get<StringList>(model.get(right));
        (target == left.id ? l : r).push_back(std::move(type));
        if (model.setHomeLayout(std::move(l), std::move(r))) {
          m_host.config.commit(left);
          return;
        }
      }
      m_host.feedback(i18n::tr("settings.controls.unavailable"), Notice::Warning);
      return;
    }
    if (target.starts_with(desktop::ipc::kGroupTokenPrefix)) {
      if (auto* group = m_host.model.editGroup(target)) {
        group->members.push_back(m_host.model.addWidget(std::move(type)));
        saveGroup();
        openGroup();
      }
      return;
    }
    const auto& field = setting(target);
    auto items = std::get<StringList>(m_host.model.get(field));
    items.push_back(m_host.model.addWidget(std::move(type)));
    if (m_host.model.set(field, std::move(items))) {
      m_host.dialogs.close();
      m_host.config.commit(field);
    }
  }

  void WidgetsEditor::openEditor(std::string name) {
    m_host.model.selectWidget(std::move(name));
    m_expandedSections.clear();
    m_moreMouseActions = false;
    showEditor();
  }

  void WidgetsEditor::showEditor() {
    m_host.dialogs.open([this] {
      auto options = widgetOptions(m_host.model);
      auto option = options.find(m_host.model.selectedWidget());
      if (option == options.end()) {
        return Dialog{
            .glyph = "apps",
            .title = i18n::tr("settings.widgets.unknown"),
            .content =
                FormContent{
                    .fill = [](
                                ScrollView& body
                            ) { body.content()->addChild(infoBox(i18n::tr("settings.controls.unavailable"))); }
                },
            .onClose = [this] { resetSurfaceState(); }
        };
      }
      return Dialog{
          .glyph = std::move(option->second.icon),
          .title = std::move(option->second.label),
          .width = kFormWidth,
          .height = kFormHeight,
          .content = FormContent{.fill = [this](ScrollView& body) { buildEditor(*body.content()); }},
          .back = m_group ? std::function<void()>([this] { openGroup(); }) : nullptr,
          .addActions = [this](Flex& header) { addResetAction(header); },
          .onClose =
              [this] {
                m_host.model.selectWidget({});
                m_host.closeListPicker();
                m_group.reset();
              },
      };
    });
  }

  void WidgetsEditor::addResetAction(Flex& header) {
    auto reset = button(
        i18n::tr("settings.widgets.reset"), "refresh",
        [this] {
          if (!m_host.canEditDesktop()) {
            return;
          }
          m_host.model.resetWidget();
          if (m_host.saveDesktop()) {
            m_host.feedback(i18n::tr("settings.widgets.reset-done"), Notice::Success);
          }
          m_host.requestBody();
        },
        ButtonVariant::Ghost, Style::controlHeight
    );
    reset->setEnabled(m_host.canEditDesktop() && m_host.model.canResetWidget());
    header.addChild(std::move(reset));
  }

  void WidgetsEditor::buildEditor(Flex& content) {
    addDisplayScope(content, kFormWidth, true);
    const auto& model = m_host.model;
    const auto type = model.widgetType(model.selectedWidget());
    const auto widget = std::ranges::find(model.widgetTypes, type, &Model::WidgetType::type);
    const bool actions = widget != model.widgetTypes.end() && widget->actions;
    using Fields = std::vector<const Setting*>;
    Fields header, essentials;
    std::vector<Fields> domain;
    constexpr std::array<std::string_view, 4> order{"behavior", "appearance", "background", "actions"};
    std::array<Fields, order.size()> shared;
    // Rows retain references while the desktop can publish a new catalog.
    m_widgetCatalog = widgetCatalog();
    for (const auto& field : *m_widgetCatalog) {
      if (field.widgetType != type || !model.isVisible(field)) {
        continue;
      }
      if (field.group == "header") {
        header.push_back(&field);
      } else if (field.group == "essential") {
        essentials.push_back(&field);
      } else if (auto it = std::ranges::find(order, field.group); it != order.end()) {
        shared[it - order.begin()].push_back(&field);
      } else {
        auto section =
            std::ranges::find_if(domain, [&](const Fields& fields) { return fields.front()->group == field.group; });
        (section == domain.end() ? domain.emplace_back() : *section).push_back(&field);
      }
    }

    auto& main = optionGroup(content, {});
    m_host.addSettingRows(main, header);
    m_host.addSettingRows(main, essentials);
    if (actions && type == "custom_button") {
      addMouseActions(main, true);
    }

    auto addSection = [this, &content](Fields fields, bool mouse = false) {
      if (fields.empty() && !mouse) {
        return;
      }
      const auto id = mouse ? "actions" : fields.front()->group;
      auto section = std::make_unique<Collapsible>();
      section->setFlushHeader();
      section->setHeader(
          sectionTitle(mouse ? i18n::tr("settings.widgets.mouse-actions") : fields.front()->sectionLabel)
      );
      section->headerInput()->setTabFocusKey("widget-section-" + id);
      auto body = column(Style::spaceSm);
      auto populate = [this, rows = body.get(), fields = std::move(fields), mouse] {
        if (rows->children().empty()) {
          auto& group = optionGroup(*rows, {});
          m_host.addSettingRows(group, fields);
          if (mouse) {
            addMouseActions(group);
          }
        }
      };
      section->setBody(std::move(body));
      if (m_expandedSections.contains(id)) {
        populate();
        section->setExpandedImmediate(true);
      }
      section->setOnToggle([this, id, populate = std::move(populate)](bool open) {
        if (open) {
          m_expandedSections.insert(id);
          populate();
        } else {
          m_expandedSections.erase(id);
          m_host.closeListPicker();
        }
      });
      content.addChild(std::move(section));
    };
    for (auto& fields : domain) {
      addSection(std::move(fields));
    }
    for (std::size_t i = 0; i < shared.size(); ++i) {
      addSection(std::move(shared[i]), actions && order[i] == "actions");
    }
  }

} // namespace pollen
