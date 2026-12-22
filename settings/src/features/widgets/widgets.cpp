#include "features/widgets/widgets_editor.h"
#include "i18n/i18n.h"
#include "icons/desktop_entry.h"
#include "ui/action_overlay.h"
#include "ui/controls/drag_source.h"
#include "ui/controls/drop_zone.h"
#include "ui/controls/input.h"
#include "ui/controls/list_editor.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select.h"
#include "ui/item_state.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <array>
#include <cmath>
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
      if (std::ranges::any_of(barSlots, [&](const BarSlot& slot) {
            return std::ranges::any_of(std::get<StringList>(value(slot.id)), [&](const auto& name) {
              return model.widgetType(name) == "dock";
            });
          })) {
        summary += " · " + i18n::tr("settings.widgets.names.dock");
      }
      if (!std::get<bool>(value("bar.enabled"))) {
        summary += " · " + i18n::tr("settings.options.off");
      }

      auto tile = row(Style::spaceMd);
      tile->setFlexGrow(1);
      tile->setPadding(Style::spaceSm, Style::spaceMd);
      tile->setStyleRadius(Style::radiusMd);
      auto glyph = icon(
          edge == "Bottom"      ? "layout-bottombar"
              : edge == "Left"  ? "layout-sidebar"
              : edge == "Right" ? "layout-sidebar-right"
                                : "layout-navbar"
      );
      auto title = text(
          managing ? std::to_string(index + 1) + ". " + bar.name : bar.name, Style::fontSizeBody, ColorRole::OnSurface,
          FontWeight::SemiBold
      );
      title->setEllipsize(TextEllipsize::End);
      auto detail = text(summary, Style::fontSizeCaption, ColorRole::OnSurfaceVariant);
      detail->setEllipsize(TextEllipsize::End);
      ActionOverlayOptions options{
          .chosen = chosen,
          .style = kCardStyle,
          .parts = {
              {glyph.get(), ColorRole::OnSurfaceVariant}, {title.get()}, {detail.get(), ColorRole::OnSurfaceVariant}
          }
      };
      auto copy = column(Style::spaceXs);
      copy->setFlexGrow(1);
      copy->addChild(std::move(title));
      copy->addChild(std::move(detail));
      tile->addChild(std::move(glyph));
      tile->addChild(std::move(copy));
      if (chosen) {
        auto check = icon("check", Style::fontSizeTitle);
        options.parts.push_back({check.get()});
        tile->addChild(std::move(check));
      }
      auto item = ui::actionItem(std::move(tile), std::move(select), std::move(options));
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
    const auto columns =
        m_manageBars ? 1U : static_cast<std::size_t>(std::clamp(contentWidth / (Style::fontSizeBody * 15), 1.F, 3.F));
    for (std::size_t start = 0; start < bars.size(); start += columns) {
      auto band = row();
      for (auto i = start; i < std::min(start + columns, bars.size()); ++i) {
        band->addChild(barCard(m_host.model, i, m_manageBars, [this, i] {
          if (m_host.model.selectedBar() != i) {
            m_host.model.selectBar(i);
            m_barAction = BarAction::None;
            m_host.requestBody();
          }
        }));
      }
      manager->addChild(std::move(band));
    }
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
      StringList labels{i18n::tr("settings.widgets.all-displays")};
      for (std::size_t i = 1; i < scopes.size(); ++i) {
        const auto it = profile.overrides.find(scopes[i]);
        labels.push_back(
            it != profile.overrides.end() && !it->second.empty()
                ? i18n::tr("settings.widgets.custom-display", "name", scopes[i])
                : scopes[i]
        );
      }
      auto scope = contentWidth < 620 ? column() : row(Style::spaceMd);
      scope->addChild(copyBlock(
          i18n::tr("settings.widgets.edit-for"),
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
                m_host.model.selectMonitorScope(scopes[i]);
                m_host.requestBody();
              },
          })
      );
      if (profile.overrides.contains(current) && !profile.fileMonitors.contains(current)) {
        auto reset = button(
            i18n::tr("settings.widgets.reset-display"), "refresh", edit([this] {
              m_host.model.removeMonitorOverride();
              return true;
            }),
            ButtonVariant::Ghost, Style::controlHeightSm
        );
        reset->setEnabled(editable);
        controls->addChild(std::move(reset));
      }
      scope->addChild(std::move(controls));
      manager->addChild(std::move(scope));
    }
    content.addChild(std::move(manager));
  }

  namespace {
    std::vector<ListEditorOption> barWidgetTypes() {
      return {
          {"launcher", i18n::tr("settings.widgets.names.launcher"), "apps"},
          {"wallpaper", i18n::tr("settings.widgets.names.wallpaper"), "photo"},
          {"workspaces", i18n::tr("settings.widgets.names.workspaces"), "layers-subtract"},
          {"clock", i18n::tr("settings.widgets.names.clock"), "clock"},
          {"media", i18n::tr("settings.widgets.names.media"), "music"},
          {"tray", i18n::tr("settings.widgets.names.tray"), "dots"},
          {"notifications", i18n::tr("settings.widgets.names.notifications"), "bell"},
          {"clipboard", i18n::tr("settings.widgets.names.clipboard"), "clipboard"},
          {"network", i18n::tr("settings.widgets.names.network"), "wifi"},
          {"bluetooth", i18n::tr("settings.widgets.names.bluetooth"), "bluetooth"},
          {"volume", i18n::tr("settings.widgets.names.volume"), "volume"},
          {"brightness", i18n::tr("settings.widgets.names.brightness"), "sun"},
          {"battery", i18n::tr("settings.widgets.names.battery"), "battery"},
          {"control-center", i18n::tr("settings.widgets.names.control-center"), "adjustments-horizontal"},
          {"session", i18n::tr("settings.widgets.names.session"), "power"},
          {"active_window", i18n::tr("settings.widgets.names.active-window"), "app-window"},
          {"dock", i18n::tr("settings.widgets.names.dock"), "layout-bottombar"},
          {"keyboard_layout", i18n::tr("settings.widgets.names.keyboard-layout"), "keyboard"},
          {"lock_keys", i18n::tr("settings.widgets.names.lock-keys"), "lock"},
          {"nightlight", i18n::tr("settings.widgets.names.nightlight"), "moon"},
          {"power_profile", i18n::tr("settings.widgets.names.power-profile"), "bolt"},
          {"privacy", i18n::tr("settings.widgets.names.privacy"), "shield-lock"},
          {"screenshot", i18n::tr("settings.widgets.names.screenshot"), "camera"},
          {"settings", i18n::tr("settings.window.title"), "settings"},
          {"spacer", i18n::tr("settings.widgets.names.spacer"), "space"},
          {"sysmon", i18n::tr("settings.widgets.names.sysmon"), "chart-line"},
          {"text", i18n::tr("settings.widgets.names.text"), "typography"},
          {"theme_mode", i18n::tr("settings.widgets.names.theme-mode"), "sun-moon"},
          {"weather", i18n::tr("settings.widgets.names.weather"), "cloud"},
          {"caffeine", i18n::tr("settings.widgets.names.caffeine"), "coffee"},
          {"custom_button", i18n::tr("settings.widgets.names.custom-button"), "click"},
          {"audio_visualizer", i18n::tr("settings.widgets.names.audio-visualizer"), "wave-sine"},
          {"color_picker", i18n::tr("settings.widgets.names.color-picker"), "color-picker"}
      };
    }

    ListEditorOption
    widgetOption(const std::vector<ListEditorOption>& types, const std::string& type, const std::string& name) {
      const auto it = std::ranges::find(types, type, &ListEditorOption::value);
      if (it == types.end()) {
        return {name, name, "apps"};
      }
      return {name, name == type ? it->label : it->label + " · " + name, it->icon};
    }

    std::vector<ListEditorOption> matchingWidgetTypes(std::string_view search) {
      const auto query = StringUtils::normalizeForSearch(search);
      auto options = barWidgetTypes();
      std::erase_if(options, [&](const ListEditorOption& option) {
        return !StringUtils::normalizeForSearch(option.label).contains(query)
            && !StringUtils::normalizeForSearch(option.value).contains(query);
      });
      std::ranges::sort(options, {}, &ListEditorOption::label);
      return options;
    }
  } // namespace

  void WidgetsEditor::addWidgetSections(Flex& content, float contentWidth) {
    const auto types = barWidgetTypes();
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
      if (key == m_host.highlight()) {
        m_host.setHighlightNode(section.get());
      }
      auto title = row(Style::spaceSm);
      title->setPadding(0, marker);
      title->addChild(icon(slot.icon, Style::fontSizeTitle));
      title->addChild(text(i18n::tr(slot.titleKey), Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold));
      title->addChild(text(std::to_string(items.size()), Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
      title->addChild(ui::spacer());
      auto add = addButton(i18n::tr("settings.widgets.add"), [this, key] { openPicker(key); });
      add->setEnabled(editable);
      title->addChild(std::move(add));
      section->addChild(std::move(title));
      auto itemsFlow = row(0);
      itemsFlow->setWrap(true);
      itemsFlow->setAlign(FlexAlign::Center);
      auto zone = [&](std::size_t i, float w) {
        auto z = std::make_unique<DropZone>(&m_host.dragController);
        z->setValue(key + "|" + std::to_string(i));
        z->setAccepts({"bar-widget"});
        z->setOnDrop("move-widget");
        z->setEnabled(editable);
        z->setSize(w, Style::controlHeightLg + 2 * gap);
        // Hit testing stays inside the parent chunk. Each half targets its nearest edge, even after wrapping.
        z->setHitSlop(chipW / 2 + gap);
        z->setZoneRadius(Style::radiusSm);
        return z;
      };
      for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& name = items[i];
        const auto type = m_host.model.widgetType(name);
        const auto option = widgetOption(types, type, name);
        auto chunk = row(0);
        chunk->setAlign(FlexAlign::Center);
        chunk->addChild(zone(i, marker));
        auto drag = std::make_unique<DragSource>(&m_host.dragController);
        drag->setPadding(Style::spaceXs, Style::spaceSm);
        drag->setSize(chipW, Style::controlHeightLg);
        drag->setDirection(FlexDirection::Horizontal);
        drag->setAlign(FlexAlign::Center);
        drag->setGap(Style::spaceXs);
        drag->setStyleRadius(Style::radiusLg);
        drag->setDragType("bar-widget");
        drag->setPayload(key + "|" + std::to_string(i));
        drag->setEnabled(editable);
        if (!type.empty()) {
          drag->setTooltip(i18n::tr("settings.widgets.drag"));
          drag->setOnClick([this, name] { m_host.openEditor(name); });
        } else {
          drag->setTooltip(i18n::tr("settings.controls.reorder"));
        }
        auto grip = icon("grip-vertical", Style::fontSizeBody, ColorRole::OnSurfaceVariant);
        auto mark = icon(option.icon, Style::fontSizeTitle);
        auto label = text(option.label, Style::fontSizeCaption, ColorRole::OnSurface, FontWeight::Medium, 0);
        label->setFlexGrow(1);
        const auto paint = [source = drag.get(), grip = grip.get(), mark = mark.get(), label = label.get(),
                            editable](bool hover) {
          const ItemPart parts[] = {{grip, ColorRole::OnSurfaceVariant}, {mark, ColorRole::Primary}, {label}};
          applyItemState<Flex>(
              *source, {.hovered = hover, .enabled = editable}, parts,
              {.restFill = colorSpecFromRole(ColorRole::SurfaceContainer)}
          );
        };
        paint(false);
        drag->inputArea()->setOnEnter([paint](const auto&) { paint(true); });
        drag->inputArea()->setOnLeave([paint] { paint(false); });
        const auto addAction = [&](std::unique_ptr<Button> action) {
          action->setZIndex(2);
          action->setSize(Style::controlHeightSm, Style::controlHeightSm);
          action->setEnabled(editable);
          action->setOnEnter([paint] { paint(true); });
          action->setOnLeave([paint] { paint(false); });
          drag->addChild(std::move(action));
        };
        drag->addChild(std::move(grip));
        drag->addChild(std::move(mark));
        drag->addChild(std::move(label));
        if (!type.empty()) {
          auto config = button(
              "", "settings", [this, name] { m_host.openEditor(name); }, ButtonVariant::Ghost, Style::controlHeightSm
          );
          config->setTooltip(i18n::tr("settings.widgets.configure", "name", option.label));
          addAction(std::move(config));
        }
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
                  m_host.commitSetting(def);
                }
              }
            },
            ButtonVariant::Ghost, Style::controlHeightSm
        );
        remove->setTooltip(i18n::tr("settings.widgets.remove", "name", option.label));
        addAction(std::move(remove));
        chunk->addChild(std::move(drag));
        chunk->addChild(zone(i + 1, marker));
        itemsFlow->addChild(std::move(chunk));
      }
      if (items.empty()) {
        itemsFlow->setPadding(0, marker);
        auto emptySection = zone(0, sectionW - 2 * marker);
        emptySection->setZoneBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
        emptySection->setPadding(Style::spaceSm, Style::spaceMd);
        emptySection->addChild(
            text(i18n::tr("settings.widgets.drop"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant)
        );
        itemsFlow->addChild(std::move(emptySection));
      } else if (const auto used = items.size() % static_cast<std::size_t>(columns); used != 0) {
        // Dropping in the unused part of the last row appends to this section.
        itemsFlow->addChild(zone(items.size(), sectionW - static_cast<float>(used) * (chipW + 2 * marker) - gap));
      }
      section->addChild(std::move(itemsFlow));
      sections->addChild(std::move(section));
    }
    content.addChild(std::move(sections));
  }

  void WidgetsEditor::openPicker(std::string target) {
    m_host.pickerQuery().clear();
    m_host.openPickerModal(std::move(target));
  }

  void WidgetsEditor::selectType(std::string type) {
    const auto target = m_host.activePickerTarget();
    if (target.empty() || !m_host.canEditDesktop()) {
      return;
    }
    const auto& field = setting(target);
    auto items = std::get<StringList>(m_host.model.get(field));
    items.push_back(m_host.model.addWidget(std::move(type)));
    if (m_host.model.set(field, std::move(items))) {
      m_host.closePicker();
      m_host.commitSetting(field);
    }
  }

  void WidgetsEditor::addPicker(Box& dialog) {
    const auto dw = dialog.width(), dh = dialog.height();
    auto search = ui::input({
        .value = m_host.pickerQuery(),
        .placeholder = i18n::tr("settings.widgets.search"),
        .clearButtonEnabled = true,
        .width = dw - 32,
        .height = Style::controlHeight,
        .onChange =
            [this](const std::string& value) {
              m_host.pickerQuery() = value;
              m_host.setPickerResultsDirty(true);
              m_host.requestLayout();
            },
        .onSubmit =
            [this](const std::string&) {
              const auto options = matchingWidgetTypes(m_host.pickerQuery());
              if (!options.empty()) {
                selectType(options.front().value);
              }
            },
        .configure = [](Input& field) { field.setSubmitOnEnter(true); },
    });
    m_host.setPickerSearch(place(dialog, std::move(search), 16, 65));
    auto results = ui::scrollView({
        .scrollbarVisible = true,
        .width = dw - 30,
        .height = dh - 122,
        .configure = [](ScrollView& view) {
          view.content()->setAlign(FlexAlign::Stretch);
          view.content()->setGap(Style::spaceXs);
          view.content()->setPadding(2);
        },
    });
    m_host.setPickerResults(place(dialog, std::move(results), 15, 114));
    refreshPickerResults();
  }

  void WidgetsEditor::refreshPickerResults() {
    m_host.setPickerResultsDirty(false);
    auto* results = m_host.pickerResults();
    if (!results) {
      return;
    }
    auto& content = *results->content();
    while (!content.children().empty()) {
      content.removeChild(content.children().back().get());
    }
    for (const auto& opt : matchingWidgetTypes(m_host.pickerQuery())) {
      auto tile = row(Style::spaceSm);
      tile->setPadding(Style::spaceXs, Style::spaceSm);
      tile->addChild(icon(opt.icon, Style::fontSizeHeader * 1.1F));
      auto caption = text(opt.label, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium, 0);
      caption->setFlexGrow(1);
      tile->addChild(std::move(caption));
      tile->addChild(addButton(i18n::tr("common.add"), [this, id = opt.value] { selectType(id); }));
      content.addChild(std::move(tile));
    }
    if (content.children().empty()) {
      content.addChild(text(i18n::tr("settings.widgets.empty"), Style::fontSizeBody, ColorRole::OnSurfaceVariant));
    }
    results->requestScrollToOffset(0);
  }

  void WidgetsEditor::addListEditor(Flex& content, const Setting& s) {
    auto current = std::get<StringList>(m_host.model.get(s));
    auto& listPicker = m_host.listPicker();
    std::vector<ListEditorOption> options;
    if (s.source == ChoiceSource::Applications) {
      for (const auto& app : desktopEntries()) {
        if (!app.hidden && !app.noDisplay && !app.id.empty()) {
          options.push_back({app.id, app.name, "apps"});
        }
      }
      std::ranges::sort(options, {}, &ListEditorOption::label);
    }
    for (const auto& option : s.choices) {
      options.push_back({option, optionLabel(option), ""});
    }
    const auto refresh = [this, &s] {
      if (m_host.model.editingRule(s)) {
        m_host.refreshRule(s.id);
      } else {
        m_host.requestBody();
      }
    };
    auto editor = std::make_unique<ListEditor>();
    editor->setAddLabel(
        s.source == ChoiceSource::Applications ? i18n::tr("settings.controls.add-app")
                                               : i18n::tr("settings.controls.add-item")
    );
    editor->setAddPlaceholder(i18n::tr("settings.controls.add-item"));
    if (!s.choices.empty()) {
      editor->setMaxItems(s.choices.size());
    }
    editor->setSuggestedOptions(options);
    editor->setDragTooltip(i18n::tr("settings.controls.reorder"));
    wireListEditor(*editor, current, [this, &s, refresh](const auto& values) {
      if (m_host.model.set(s, values)) {
        m_host.commitSetting(s);
      } else {
        m_host.feedback(i18n::tr("settings.controls.unavailable"), Notice::Warning);
      }
      refresh();
    });
    editor->setOnAddPickerRequested([this, refresh, id = s.id] {
      m_host.listPicker() = id;
      m_host.newListItem().clear();
      refresh();
    });
    content.addChild(std::move(editor));
    if (listPicker == s.id && !options.empty()) {
      auto picker = row(Style::spaceSm);
      std::vector<std::string> names, ids;
      for (const auto& opt : options) {
        if (!std::ranges::contains(current, opt.value)) {
          names.push_back(opt.label);
          ids.push_back(opt.value);
        }
      }
      if (ids.empty()) {
        return;
      }
      auto& newListItem = m_host.newListItem();
      if (!std::ranges::contains(ids, newListItem)) {
        newListItem = ids.front();
      }
      picker->addChild(
          ui::select({
              .options = std::move(names),
              .selectedIndex =
                  static_cast<std::size_t>(std::distance(ids.begin(), std::ranges::find(ids, newListItem))),
              .width = 280,
              .height = Style::controlHeight,
              .flexGrow = 1,
              .onSelectionChanged = [this, ids](std::size_t i, std::string_view) { m_host.newListItem() = ids.at(i); },
          })
      );
      picker->addChild(button(
          i18n::tr("common.add"), "plus",
          [this, &s, refresh] {
            auto values = std::get<StringList>(m_host.model.get(s));
            values.push_back(m_host.newListItem());
            if (m_host.model.set(s, values)) {
              m_host.commitSetting(s);
            } else {
              m_host.feedback(i18n::tr("settings.controls.unavailable"), Notice::Warning);
            }
            m_host.listPicker().clear();
            refresh();
          },
          ButtonVariant::Primary, Style::controlHeight
      ));
      picker->addChild(button(
          i18n::tr("common.cancel"), "x",
          [this, refresh] {
            m_host.listPicker().clear();
            refresh();
          },
          ButtonVariant::Ghost, Style::controlHeight
      ));
      content.addChild(std::move(picker));
    }
  }

  std::string WidgetsEditor::editorTitle() const {
    const auto& name = m_host.model.selectedWidget();
    const auto option = widgetOption(barWidgetTypes(), m_host.model.widgetType(name), name);
    return i18n::tr("settings.widgets.configure", "name", option.label);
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
    reset->setEnabled(m_host.canEditDesktop());
    header.addChild(std::move(reset));
  }

  void WidgetsEditor::buildEditor(Flex& content) {
    if (!m_host.model.monitorScope().empty()) {
      content.addChild(text(
          i18n::tr("settings.widgets.shared-widget-hint"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant,
          FontWeight::Normal, 0
      ));
    }
    const auto type = m_host.model.widgetType(m_host.model.selectedWidget());
    std::vector<const Setting*> defs;
    std::set<std::string_view> keys;
    for (const auto& s : widgetSettings()) {
      if (s.widgetType == type) {
        defs.push_back(&s);
        keys.insert(s.widgetKey);
      }
    }
    // Shared settings fill in what the type does not define itself.
    for (const auto& s : widgetSettings()) {
      if (s.widgetType == "common" && !keys.contains(s.widgetKey)) {
        defs.push_back(&s);
      }
    }
    m_host.addSections(content, defs);
  }

} // namespace pollen
