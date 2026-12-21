#include "core/input/key_chord.h"
#include "features/widgets/widgets_editor.h"
#include "i18n/i18n.h"
#include "icons/desktop_entry.h"
#include "ui/controls/drag_source.h"
#include "ui/controls/drop_zone.h"
#include "ui/controls/input.h"
#include "ui/controls/keybind_recorder.h"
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
    m_addBar = false;
    m_renameBar = false;
    m_confirmRemoveBar = false;
    m_addMonitor = false;
  }

  void WidgetsEditor::addSurfaceManagement(Flex& content, bool dock, float contentWidth) {
    const auto& profile = m_host.model.surfaceProfile(dock);
    const bool editable = m_host.canEditDesktop();
    auto edit = [this](auto action) {
      return [this, action = std::move(action)] {
        if (m_host.canEditDesktop() && action()) {
          m_host.saveDesktop();
          m_host.requestBody();
        }
      };
    };
    auto manager = card(Style::cardPadding, Style::spaceSm);
    if (!dock) {
      const bool canRename = editable && !profile.fromFile;
      const bool canRemove = canRename && m_host.model.bars().size() > 1;
      auto header = row(Style::spaceSm);
      header->setWrap(true);
      header->addChild(
          text(i18n::tr("settings.widgets.bar"), Style::fontSizeTitle, ColorRole::OnSurface, FontWeight::SemiBold)
      );
      header->addChild(ui::spacer());
      std::vector<std::string> names;
      for (const auto& b : m_host.model.bars()) {
        names.push_back(b.name);
      }
      header->addChild(
          ui::select({
              .options = std::move(names),
              .selectedIndex = m_host.model.selectedBar(),
              .width = std::min(210.F, contentWidth * .29F),
              .height = Style::controlHeight,
              .onSelectionChanged = [this](std::size_t i, std::string_view) {
                m_host.model.selectBar(i);
                m_renameBar = false;
                m_confirmRemoveBar = false;
                m_host.requestBody();
              },
          })
      );
      auto addBar = button(
          i18n::tr("settings.widgets.add-bar"), "plus",
          [this] {
            m_addBar = true;
            m_renameBar = false;
            m_confirmRemoveBar = false;
            m_surfaceNameDraft.clear();
            m_host.requestBody();
          },
          ButtonVariant::Primary, Style::controlHeight
      );
      addBar->setEnabled(editable);
      header->addChild(std::move(addBar));
      auto commands = row(Style::spaceXs);
      commands->setWrap(true);
      auto rename = button(
          "", "edit",
          [this] {
            m_renameBar = true;
            m_addBar = false;
            m_confirmRemoveBar = false;
            m_surfaceNameDraft = m_host.model.surfaceProfile(false).name;
            m_host.requestBody();
          },
          ButtonVariant::Ghost, Style::controlHeightSm
      );
      rename->setTooltip(i18n::tr("settings.widgets.rename-bar"));
      rename->setEnabled(canRename);
      commands->addChild(std::move(rename));
      auto up = button(
          "", "arrow-up", edit([this] { return m_host.model.moveBar(-1); }), ButtonVariant::Ghost,
          Style::controlHeightSm
      );
      up->setTooltip(i18n::tr("settings.widgets.move-up"));
      up->setEnabled(editable && m_host.model.selectedBar() > 0);
      commands->addChild(std::move(up));
      auto down = button(
          "", "arrow-down", edit([this] { return m_host.model.moveBar(1); }), ButtonVariant::Ghost,
          Style::controlHeightSm
      );
      down->setTooltip(i18n::tr("settings.widgets.move-down"));
      down->setEnabled(editable && m_host.model.selectedBar() + 1 < m_host.model.bars().size());
      commands->addChild(std::move(down));
      auto remove = button(
          "", "trash",
          [this] {
            m_addBar = false;
            m_renameBar = false;
            m_confirmRemoveBar = true;
            m_host.requestBody();
          },
          ButtonVariant::Ghost, Style::controlHeightSm
      );
      remove->setTooltip(i18n::tr("settings.widgets.remove-bar"));
      remove->setEnabled(canRemove);
      commands->addChild(std::move(remove));
      header->addChild(std::move(commands));
      manager->addChild(std::move(header));
      if ((m_addBar && editable) || (m_renameBar && canRename)) {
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
            m_addBar ? i18n::tr("settings.widgets.create") : i18n::tr("settings.widgets.rename"), "check", edit([this] {
              if (m_addBar ? m_host.model.addBar(m_surfaceNameDraft) : m_host.model.renameBar(m_surfaceNameDraft)) {
                m_addBar = false;
                m_renameBar = false;
                return true;
              }
              m_host.feedback(i18n::tr("settings.widgets.invalid-name"), Notice::Warning);
              return false;
            }),
            ButtonVariant::Primary, Style::controlHeight
        ));
        field->addChild(button(
            i18n::tr("common.cancel"), "x",
            [this] {
              m_addBar = false;
              m_renameBar = false;
              m_host.requestBody();
            },
            ButtonVariant::Ghost, Style::controlHeight
        ));
        manager->addChild(std::move(field));
      }
      if (m_confirmRemoveBar && canRemove) {
        auto confirm = column(Style::spaceXs);
        confirm->addChild(text(
            i18n::tr("settings.widgets.confirm-remove", "name", m_host.model.surfaceProfile(false).name),
            Style::fontSizeBody, ColorRole::Error, FontWeight::Medium, 0
        ));
        auto actions = row(Style::spaceSm);
        actions->addChild(button(
            i18n::tr("settings.widgets.remove-bar"), "trash", edit([this] {
              m_confirmRemoveBar = false;
              return m_host.model.deleteBar();
            }),
            ButtonVariant::Destructive, Style::controlHeight
        ));
        actions->addChild(button(
            i18n::tr("common.cancel"), "x",
            [this] {
              m_confirmRemoveBar = false;
              m_host.requestBody();
            },
            ButtonVariant::Ghost, Style::controlHeight
        ));
        confirm->addChild(std::move(actions));
        manager->addChild(std::move(confirm));
      }
      manager->addChild(dividerLine(1));
    }
    auto scope = row(Style::spaceSm);
    scope->addChild(text(
        i18n::tr("settings.widgets.monitor-scope"), Style::fontSizeTitle, ColorRole::OnSurface, FontWeight::SemiBold
    ));
    scope->addChild(ui::spacer());
    std::vector<std::string> scopes{i18n::tr("settings.widgets.all-displays")};
    for (const auto& [name, _] : profile.overrides) {
      scopes.push_back(name);
    }
    const auto current = m_host.model.monitorScope(dock);
    auto idx = current.empty() ? 0 : std::distance(scopes.begin(), std::ranges::find(scopes, current));
    scope->addChild(
        ui::select({
            .options = scopes,
            .selectedIndex = static_cast<std::size_t>(idx),
            .width = std::min(260.F, contentWidth * .35F),
            .height = Style::controlHeight,
            .onSelectionChanged = [this, dock, scopes](std::size_t i, std::string_view) {
              m_host.model.selectMonitorScope(dock, i ? scopes[i] : std::string{});
              m_host.requestBody();
            },
        })
    );
    auto addOverride = button(
        i18n::tr("settings.widgets.add-override"), "plus",
        [this] {
          m_addMonitor = true;
          m_host.requestBody();
        },
        ButtonVariant::Outline, Style::controlHeight
    );
    addOverride->setEnabled(editable);
    scope->addChild(std::move(addOverride));
    manager->addChild(std::move(scope));
    if (m_addMonitor && editable) {
      auto add = row(Style::spaceSm);
      for (const auto& monitor : m_host.model.outputNames()) {
        auto b = button(
            monitor, "device-desktop", edit([this, dock, monitor] {
              m_addMonitor = false;
              return m_host.model.addMonitorOverride(dock, monitor);
            }),
            ButtonVariant::Outline, Style::controlHeightSm
        );
        b->setEnabled(!profile.overrides.contains(monitor));
        add->addChild(std::move(b));
      }
      add->addChild(button(
          i18n::tr("common.cancel"), "x",
          [this] {
            m_addMonitor = false;
            m_host.requestBody();
          },
          ButtonVariant::Ghost, Style::controlHeightSm
      ));
      manager->addChild(std::move(add));
    }
    if (!current.empty()) {
      auto inherited = row(Style::spaceSm);
      inherited->addChild(copyBlock(
          i18n::tr("settings.widgets.editing", "name", current), i18n::tr("settings.widgets.inheritance"),
          Style::fontSizeBody
      ));
      auto remove = button(
          i18n::tr("settings.widgets.remove-override"), "trash", edit([this, dock] {
            m_host.model.removeMonitorOverride(dock);
            return true;
          }),
          ButtonVariant::Ghost, Style::controlHeight
      );
      remove->setEnabled(editable && !profile.fileMonitors.contains(current));
      inherited->addChild(std::move(remove));
      manager->addChild(std::move(inherited));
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
          {"taskbar", i18n::tr("settings.widgets.names.taskbar"), "layout-bottombar"},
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
    content.setGap(Style::spaceSm);
    content.setPadding(0, Style::spaceMd, Style::spaceMd, Style::spaceMd);
    content.addChild(text(
        i18n::tr("settings.widgets.hint"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0
    ));
    const float sectionW = contentWidth - 4 * Style::spaceMd - 2 * Style::spaceSm;
    const float marker = 2 * Style::focusRingWidth;
    const float gap = Style::spaceXs;
    const float columns = std::clamp(std::floor(sectionW / (Style::controlHeightLg * 5)), 1.F, 3.F);
    const float chipW = sectionW / columns - 2 * marker;
    for (const auto& slot : barSlots) {
      const std::string key(slot.id);
      const auto& def = setting(key);
      const auto& items = std::get<StringList>(m_host.model.get(def));
      const bool editable = m_host.canEditDesktop() && m_host.model.supported(def);
      auto section = card(Style::spaceMd, Style::spaceMd);
      if (key == m_host.highlight()) {
        m_host.setHighlightNode(section.get());
      }
      auto title = row(Style::spaceSm);
      title->addChild(icon(std::string(slot.icon), Style::fontSizeHeader));
      title->addChild(
          text(i18n::tr(std::string(slot.titleKey)), Style::fontSizeTitle, ColorRole::OnSurface, FontWeight::SemiBold)
      );
      title->addChild(text(std::to_string(items.size()), Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
      title->addChild(ui::spacer());
      auto add = button(
          i18n::tr("settings.widgets.add"), "plus", [this, key] { openPicker(key); }, ButtonVariant::Outline,
          Style::controlHeightSm
      );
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
        auto emptySection = zone(0, sectionW);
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
      content.addChild(std::move(section));
    }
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
      tile->addChild(button(
          i18n::tr("common.add"), "plus", [this, id = opt.value] { selectType(id); }, ButtonVariant::Outline,
          Style::controlHeightSm
      ));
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
    if (s.control == Control::ChordList) {
      for (std::size_t i = 0; i < current.size() + (listPicker == s.id && current.size() < 4 ? 1 : 0); ++i) {
        auto line = parts::row(Style::spaceSm);
        auto record = std::make_unique<KeybindRecorder>();
        record->setModifierPolicy(ModifierPolicy::Optional);
        record->setUnsetPlaceholder(i18n::tr("settings.controls.record"));
        record->setRecordingPlaceholder(i18n::tr("settings.controls.press"));
        record->setSize(220, Style::controlHeight);
        if (i < current.size()) {
          record->setChord(parseKeyChordSpec(current[i], false));
        }
        record->setOnCommit([this, &s, i](KeyChord chord) {
          auto values = std::get<StringList>(m_host.model.get(s));
          std::string key = keyChordToString(chord);
          if (i >= values.size()) {
            values.push_back(std::move(key));
          } else {
            values[i] = std::move(key);
          }
          if (m_host.model.set(s, std::move(values))) {
            m_host.commitSetting(s);
          }
          m_host.listPicker().clear();
          m_host.requestBody();
        });
        line->addChild(std::move(record));
        auto remove = button(
            "", "x",
            [this, &s, i] {
              auto values = std::get<StringList>(m_host.model.get(s));
              if (i < values.size()) {
                values.erase(values.begin() + static_cast<std::ptrdiff_t>(i));
              }
              if (m_host.model.set(s, std::move(values))) {
                m_host.commitSetting(s);
              }
              m_host.listPicker().clear();
              m_host.requestBody();
            },
            ButtonVariant::Ghost, Style::controlHeightSm
        );
        remove->setTooltip(i18n::tr("settings.controls.remove-key"));
        line->addChild(std::move(remove));
        content.addChild(std::move(line));
      }
      auto add = button(
          i18n::tr("settings.controls.add-key"), "plus",
          [this, id = s.id] {
            m_host.listPicker() = id;
            m_host.requestBody();
          },
          ButtonVariant::Outline, Style::controlHeight
      );
      add->setEnabled(current.size() < 4 && listPicker != s.id);
      content.addChild(std::move(add));
      return;
    }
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
