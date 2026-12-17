#include "controls/ui_parts.h"
#include "core/input/key_chord.h"
#include "i18n/i18n.h"
#include "ui/controls/drag_source.h"
#include "ui/controls/drop_zone.h"
#include "ui/controls/input.h"
#include "ui/controls/keybind_recorder.h"
#include "ui/controls/list_editor.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select.h"
#include "util/string_utils.h"
#include "window/settings_window.h"

#include <algorithm>
#include <array>
#include <ranges>
#include <set>

namespace pollen {
  using namespace parts;
  void SettingsWindow::addSurfaceManagement(Flex& content, bool dock) {
    auto manager = card(14, 10);
    if (!dock) {
      auto header = row(7);
      header->setWrap(true);
      header->addChild(text(i18n::tr("settings.widgets.bar"), 15, ColorRole::OnSurface, FontWeight::SemiBold));
      header->addChild(ui::spacer());
      std::vector<std::string> names;
      for (const auto& b : m_model.bars()) {
        names.push_back(b.name);
      }
      auto chooser = std::make_unique<Select>();
      chooser->setOptions(names);
      chooser->setSelectedIndexSilently(m_model.selectedBar());
      chooser->setSize(std::min(210.F, m_contentWidth * .29F), 36);
      chooser->setOnSelectionChanged([this](std::size_t i, std::string_view) {
        m_model.selectBar(i);
        m_renameBar = false;
        m_confirmRemoveBar = false;
        requestBody(true);
      });
      header->addChild(std::move(chooser));
      header->addChild(button(
          i18n::tr("settings.widgets.add-bar"), "plus",
          [this] {
            m_addBar = true;
            m_renameBar = false;
            m_surfaceNameDraft.clear();
            requestBody(true);
          },
          ButtonVariant::Primary, 36
      ));
      auto commands = row(4);
      commands->setWrap(true);
      auto rename = button(
          "", "edit",
          [this] {
            m_renameBar = true;
            m_addBar = false;
            m_surfaceNameDraft = m_model.surfaceProfile(false).name;
            requestBody(true);
          },
          ButtonVariant::Ghost, 32
      );
      rename->setTooltip(i18n::tr("settings.widgets.rename-bar"));
      commands->addChild(std::move(rename));
      auto up = button(
          "", "arrow-up",
          [this] {
            m_model.moveBar(-1);
            requestBody(true);
          },
          ButtonVariant::Ghost, 32
      );
      up->setTooltip(i18n::tr("settings.widgets.move-up"));
      up->setEnabled(m_model.selectedBar() > 0);
      commands->addChild(std::move(up));
      auto down = button(
          "", "arrow-down",
          [this] {
            m_model.moveBar(1);
            requestBody(true);
          },
          ButtonVariant::Ghost, 32
      );
      down->setTooltip(i18n::tr("settings.widgets.move-down"));
      down->setEnabled(m_model.selectedBar() + 1 < m_model.bars().size());
      commands->addChild(std::move(down));
      auto remove = button(
          "", "trash",
          [this] {
            m_confirmRemoveBar = true;
            requestBody(true);
          },
          ButtonVariant::Ghost, 32
      );
      remove->setTooltip(i18n::tr("settings.widgets.remove-bar"));
      remove->setEnabled(m_model.bars().size() > 1);
      commands->addChild(std::move(remove));
      header->addChild(std::move(commands));
      manager->addChild(std::move(header));
      if (m_addBar || m_renameBar) {
        auto field = row(10);
        auto input = std::make_unique<Input>();
        input->setValue(m_surfaceNameDraft);
        input->setPlaceholder(i18n::tr("settings.widgets.bar-name"));
        input->setFlexGrow(1);
        input->setControlHeight(36);
        input->setOnChange([this](const std::string& v) { m_surfaceNameDraft = v; });
        field->addChild(std::move(input));
        field->addChild(button(
            m_addBar ? i18n::tr("settings.widgets.create") : i18n::tr("settings.widgets.rename"), "check",
            [this] {
              if (m_addBar ? m_model.addBar(m_surfaceNameDraft) : m_model.renameBar(m_surfaceNameDraft)) {
                m_addBar = false;
                m_renameBar = false;
                requestBody(true);
              } else {
                feedback(i18n::tr("settings.widgets.invalid-name"), Notice::Warning);
              }
            },
            ButtonVariant::Primary, 36
        ));
        field->addChild(button(
            i18n::tr("common.cancel"), "x",
            [this] {
              m_addBar = false;
              m_renameBar = false;
              requestBody(true);
            },
            ButtonVariant::Ghost, 36
        ));
        manager->addChild(std::move(field));
      }
      if (m_confirmRemoveBar) {
        auto confirm = column(6);
        confirm->addChild(text(
            i18n::tr("settings.widgets.confirm-remove", "name", m_model.surfaceProfile(false).name), 14,
            ColorRole::Error, FontWeight::Medium, 0
        ));
        auto actions = row(8);
        actions->addChild(button(
            i18n::tr("settings.widgets.remove-bar"), "trash",
            [this] {
              m_model.deleteBar();
              m_confirmRemoveBar = false;
              requestBody(true);
            },
            ButtonVariant::Destructive, 36
        ));
        actions->addChild(button(
            i18n::tr("common.cancel"), "x",
            [this] {
              m_confirmRemoveBar = false;
              requestBody(true);
            },
            ButtonVariant::Ghost, 36
        ));
        confirm->addChild(std::move(actions));
        manager->addChild(std::move(confirm));
      }
      manager->addChild(dividerLine(1));
    }
    auto scope = row(10);
    scope->addChild(text(i18n::tr("settings.widgets.monitor-scope"), 15, ColorRole::OnSurface, FontWeight::SemiBold));
    scope->addChild(ui::spacer());
    std::vector<std::string> scopes{i18n::tr("settings.widgets.all-displays")};
    for (const auto& [name, _] : m_model.surfaceProfile(dock).overrides) {
      scopes.push_back(name);
    }
    auto select = std::make_unique<Select>();
    select->setOptions(scopes);
    const auto current = m_model.monitorScope(dock);
    auto idx = current.empty() ? 0 : std::distance(scopes.begin(), std::ranges::find(scopes, current));
    select->setSelectedIndexSilently(static_cast<std::size_t>(idx));
    select->setSize(std::min(260.F, m_contentWidth * .35F), 36);
    select->setOnSelectionChanged([this, dock, scopes](std::size_t i, std::string_view) {
      m_model.selectMonitorScope(dock, i ? scopes[i] : std::string{});
      requestBody(true);
    });
    scope->addChild(std::move(select));
    scope->addChild(button(
        i18n::tr("settings.widgets.add-override"), "plus",
        [this] {
          m_addMonitor = true;
          requestBody(true);
        },
        ButtonVariant::Outline, 36
    ));
    manager->addChild(std::move(scope));
    if (m_addMonitor) {
      auto add = row(8);
      for (std::string monitor : {"DP-1", "eDP-1"}) {
        auto b = button(
            monitor, "device-desktop",
            [this, dock, monitor] {
              m_model.addMonitorOverride(dock, monitor);
              m_addMonitor = false;
              requestBody(true);
            },
            ButtonVariant::Outline, 34
        );
        b->setEnabled(!m_model.surfaceProfile(dock).overrides.contains(monitor));
        add->addChild(std::move(b));
      }
      add->addChild(button(
          i18n::tr("common.cancel"), "x",
          [this] {
            m_addMonitor = false;
            requestBody(true);
          },
          ButtonVariant::Ghost, 34
      ));
      manager->addChild(std::move(add));
    }
    if (!current.empty()) {
      auto inherited = row(10);
      inherited->addChild(
          copyBlock(i18n::tr("settings.widgets.editing", "name", current), i18n::tr("settings.widgets.inheritance"), 14)
      );
      inherited->addChild(button(
          i18n::tr("settings.widgets.remove-override"), "trash",
          [this, dock] {
            m_model.removeMonitorOverride(dock);
            requestBody(true);
          },
          ButtonVariant::Ghost, 36
      ));
      manager->addChild(std::move(inherited));
    }
    content.addChild(std::move(manager));
  }

  void SettingsWindow::addSurfaceGroups(Flex& content, const Page& p) {
    std::vector<std::string> groups;
    for (const auto& s : settings()) {
      if (s.page == p.id && !std::ranges::contains(groups, s.group)) {
        groups.push_back(s.group);
      }
    }
    auto& selectedGroup = m_activeGroups[p.id];
    if (!std::ranges::contains(groups, selectedGroup)) {
      selectedGroup = groups.front();
    }
    auto nav = row(7);
    nav->setWrap(true);
    const std::map<std::string, std::string> glyphs{
        {"behavior", "adjustments-horizontal"},
        {"layout-spacing", "ruler"},
        {"shape", "shape"},
        {"effects", "sparkles"},
        {"widget-defaults", "typography"},
        {"widget-sections", "apps"},
        {"launcher", "apps"},
        {"icon-focus-styling", "focus"},
        {"pinned-applications", "pin"}
    };
    for (const auto& group : groups) {
      auto b = button(
          i18n::tr("settings.navigation.groups." + group),
          glyphs.contains(group) ? glyphs.at(group) : "adjustments-horizontal",
          [this, id = p.id, group] {
            m_activeGroups[id] = group;
            m_highlight.clear();
            m_listPicker.clear();
            requestBody(true);
          },
          ButtonVariant::Outline, 36
      );
      b->setSelected(group == selectedGroup);
      b->setFontSize(13);
      nav->addChild(std::move(b));
    }
    content.addChild(std::move(nav));
    std::vector<const Setting*> base;
    for (const auto& s : settings()) {
      if (s.page == p.id && s.group == selectedGroup) {
        base.push_back(&s);
      }
    }
    if (p.id == "panels" && selectedGroup == "widget-sections") {
      addWidgetSections(content);
      return;
    }
    if (!base.empty()) {
      addSection(content, base, selectedGroup);
    }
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

  void SettingsWindow::addWidgetSections(Flex& content) {
    const auto types = barWidgetTypes();
    auto headline = column(7);
    headline->addChild(text(i18n::tr("settings.widgets.arrange"), 18, ColorRole::OnSurface, FontWeight::SemiBold));
    headline->addChild(text(i18n::tr("settings.widgets.hint"), 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0));
    content.addChild(std::move(headline));
    const float sectionW = m_contentWidth - 2;
    const float chipW = std::clamp((sectionW - 48) / 3, 166.F, 238.F);
    for (std::string key : {"bar.start", "bar.center", "bar.end"}) {
      const auto& def = setting(key);
      const auto items = std::get<StringList>(m_model.get(def));
      auto section = card(12, 12);
      section->setSize(sectionW, 0);
      if (key == m_highlight) {
        m_highlightNode = section.get();
      }
      auto title = row(9);
      title->addChild(icon(
          key == "bar.start"        ? "layout-align-left"
              : key == "bar.center" ? "layout-align-center"
                                    : "layout-align-right",
          20
      ));
      title->addChild(text(
          key == "bar.start"        ? i18n::tr("settings.widgets.start")
              : key == "bar.center" ? i18n::tr("settings.widgets.center")
                                    : i18n::tr("settings.widgets.end"),
          16, ColorRole::OnSurface, FontWeight::SemiBold
      ));
      title->addChild(text(std::to_string(items.size()), 13, ColorRole::OnSurfaceVariant));
      title->addChild(ui::spacer());
      title->addChild(button(
          i18n::tr("settings.widgets.add"), "plus", [this, key] { openWidgetPicker(key); }, ButtonVariant::Outline, 34
      ));
      section->addChild(std::move(title));
      auto itemsFlow = row(4);
      itemsFlow->setWrap(true);
      itemsFlow->setAlign(FlexAlign::Center);
      auto zone = [&](std::size_t i, float w, float h) {
        auto z = std::make_unique<DropZone>(&m_widgetDrag);
        z->setValue(key + "|" + std::to_string(i));
        z->setAccepts({"bar-widget"});
        z->setOnDrop("move-widget");
        z->setSize(w, h);
        z->setHitSlop(7);
        z->setZoneRadius(4);
        return z;
      };
      for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& name = items[i];
        const auto type = m_model.widgetType(name);
        const auto it = std::ranges::find(types, type, &ListEditorOption::value);
        auto widgetTitle = it == types.end() ? name : it->label;
        if (name != type) {
          widgetTitle += " · " + name;
        }
        const auto glyph = it == types.end() ? "apps" : it->icon;
        auto chunk = row(2);
        chunk->addChild(zone(i, 6, 38));
        auto cell = row(3);
        cell->setPadding(3, 5);
        cell->setRadius(8);
        cell->setFill(colorSpecFromRole(ColorRole::SurfaceContainer));
        cell->setSize(chipW, 42);
        auto drag = std::make_unique<DragSource>(&m_widgetDrag);
        drag->setDirection(FlexDirection::Horizontal);
        drag->setAlign(FlexAlign::Center);
        drag->setGap(5);
        drag->setFlexGrow(1);
        drag->setDragType("bar-widget");
        drag->setPayload(key + "|" + std::to_string(i));
        drag->setPreviewAncestor(1);
        drag->setTooltip(i18n::tr("settings.widgets.drag"));
        drag->setOnClick([this, name] { beginWidgetEditor(name); });
        drag->addChild(icon("grip-vertical", 15, ColorRole::OnSurfaceVariant));
        drag->addChild(icon(glyph, 17, ColorRole::Primary));
        auto label = text(widgetTitle, 13, ColorRole::OnSurface, FontWeight::Medium, 0);
        label->setFlexGrow(1);
        drag->addChild(std::move(label));
        cell->addChild(std::move(drag));
        auto config = button("", "settings", [this, name] { beginWidgetEditor(name); }, ButtonVariant::Ghost, 30);
        config->setSize(27, 30);
        config->setTooltip(i18n::tr("settings.widgets.configure", "name", name));
        cell->addChild(std::move(config));
        auto remove = button(
            "", "x",
            [this, key, i] {
              auto list = std::get<StringList>(m_model.get(key));
              if (i < list.size()) {
                list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
                m_model.set(setting(key), std::move(list));
                requestBody(true);
              }
            },
            ButtonVariant::Ghost, 30
        );
        remove->setSize(27, 30);
        remove->setTooltip(i18n::tr("settings.widgets.remove", "name", name));
        cell->addChild(std::move(remove));
        chunk->addChild(std::move(cell));
        itemsFlow->addChild(std::move(chunk));
      }
      if (items.empty()) {
        auto emptySection = zone(0, sectionW - 24, 40);
        emptySection->setZoneBorder(colorSpecFromRole(ColorRole::OutlineVariant), 1);
        emptySection->setPadding(10, 12);
        emptySection->addChild(text(i18n::tr("settings.widgets.drop"), 13, ColorRole::OnSurfaceVariant));
        itemsFlow->addChild(std::move(emptySection));
      } else {
        itemsFlow->addChild(zone(items.size(), 25, 38));
      }
      section->addChild(std::move(itemsFlow));
      content.addChild(std::move(section));
    }
  }

  void SettingsWindow::openWidgetPicker(std::string target) {
    m_pickerTarget = std::move(target);
    m_pickerQuery.clear();
    m_pickerDirty = true;
    m_dropdown.closeSelectDropdown();
    m_dispatcher.setFocus(nullptr);
    m_surface.requestLayout();
  }
  void SettingsWindow::selectWidgetType(std::string type) {
    auto items = std::get<StringList>(m_model.get(m_pickerTarget));
    items.push_back(m_model.addWidget(std::move(type)));
    m_model.set(setting(m_pickerTarget), std::move(items));
    closePicker();
    requestBody(true);
  }
  void SettingsWindow::addWidgetPicker(Box& dialog) {
    const auto dw = dialog.width(), dh = dialog.height();
    auto search = std::make_unique<Input>();
    search->setSize(dw - 32, 40);
    search->setValue(m_pickerQuery);
    search->setPlaceholder(i18n::tr("settings.widgets.search"));
    search->setClearButtonEnabled(true);
    search->setOnChange([this](const std::string& value) {
      m_pickerQuery = value;
      m_pickerResultsDirty = true;
      m_surface.requestLayout();
    });
    search->setSubmitOnEnter(true);
    search->setOnSubmit([this](const std::string&) {
      const auto options = matchingWidgetTypes(m_pickerQuery);
      if (!options.empty()) {
        selectWidgetType(options.front().value);
      }
    });
    m_pickerSearch = place(dialog, std::move(search), 16, 65);
    auto results = std::make_unique<ScrollView>();
    results->setSize(dw - 30, dh - 122);
    results->setScrollbarVisible(true);
    results->content()->setAlign(FlexAlign::Stretch);
    results->content()->setGap(5);
    results->content()->setPadding(2);
    m_pickerResults = place(dialog, std::move(results), 15, 114);
    refreshWidgetPickerResults();
  }
  void SettingsWindow::refreshWidgetPickerResults() {
    m_pickerResultsDirty = false;
    if (!m_pickerResults) {
      return;
    }
    auto& content = *m_pickerResults->content();
    while (!content.children().empty()) {
      content.removeChild(content.children().back().get());
    }
    for (const auto& opt : matchingWidgetTypes(m_pickerQuery)) {
      auto tile = row(10);
      tile->setPadding(4, 8);
      tile->addChild(icon(opt.icon, 22));
      auto caption = text(opt.label, 15, ColorRole::OnSurface, FontWeight::Medium, 0);
      caption->setFlexGrow(1);
      tile->addChild(std::move(caption));
      tile->addChild(button(
          i18n::tr("common.add"), "plus", [this, id = opt.value] { selectWidgetType(id); }, ButtonVariant::Outline, 32
      ));
      content.addChild(std::move(tile));
    }
    if (content.children().empty()) {
      content.addChild(text(i18n::tr("settings.widgets.empty"), 14, ColorRole::OnSurfaceVariant));
    }
    m_pickerResults->requestScrollToOffset(0);
  }

  void SettingsWindow::addListEditor(Flex& content, const Setting& s) {
    auto current = std::get<StringList>(m_model.get(s));
    if (s.page == "navigation-keys") {
      for (std::size_t i = 0; i < current.size() + (m_listPicker == s.id && current.size() < 4 ? 1 : 0); ++i) {
        auto row = parts::row(8);
        auto record = std::make_unique<KeybindRecorder>();
        record->setModifierPolicy(ModifierPolicy::Optional);
        record->setUnsetPlaceholder(i18n::tr("settings.controls.record"));
        record->setRecordingPlaceholder(i18n::tr("settings.controls.press"));
        record->setSize(220, 38);
        if (i < current.size()) {
          record->setChord(parseKeyChordSpec(current[i], false));
        }
        record->setOnCommit([this, &s, i](KeyChord chord) {
          auto values = std::get<StringList>(m_model.get(s));
          std::string key = keyChordToString(chord);
          if (i >= values.size()) {
            values.push_back(std::move(key));
          } else {
            values[i] = std::move(key);
          }
          m_model.set(s, std::move(values));
          m_listPicker.clear();
          requestBody(true);
        });
        row->addChild(std::move(record));
        auto remove = button(
            "", "x",
            [this, &s, i] {
              auto values = std::get<StringList>(m_model.get(s));
              if (i < values.size()) {
                values.erase(values.begin() + static_cast<std::ptrdiff_t>(i));
              }
              m_model.set(s, std::move(values));
              m_listPicker.clear();
              requestBody(true);
            },
            ButtonVariant::Ghost, 32
        );
        remove->setTooltip(i18n::tr("settings.controls.remove-key"));
        row->addChild(std::move(remove));
        content.addChild(std::move(row));
      }
      auto add = button(
          i18n::tr("settings.controls.add-key"), "plus",
          [this, id = s.id] {
            m_listPicker = id;
            requestBody(true);
          },
          ButtonVariant::Outline, 36
      );
      add->setEnabled(current.size() < 4 && m_listPicker != s.id);
      content.addChild(std::move(add));
      return;
    }
    std::vector<ListEditorOption> options;
    if (s.id == "dock.pinned") {
      for (const auto& app : applications()) {
        options.push_back({app.id, app.name, app.icon});
      }
    }
    for (const auto& option : s.choices) {
      options.push_back({option, optionLabel(option), ""});
    }
    const auto refresh = [this, &s] {
      if (s.page == "rules" && m_model.ruleDraft) {
        refreshRule(s.id);
      } else {
        requestBody(true);
      }
    };
    auto editor = std::make_unique<ListEditor>();
    editor->setAddLabel(
        s.id == "dock.pinned" ? i18n::tr("settings.controls.add-app") : i18n::tr("settings.controls.add-item")
    );
    editor->setAddPlaceholder(i18n::tr("settings.controls.add-item"));
    if (!s.choices.empty()) {
      editor->setMaxItems(s.choices.size());
    }
    editor->setSuggestedOptions(options);
    editor->setDragTooltip(i18n::tr("settings.controls.reorder"));
    wireListEditor(*editor, current, [this, &s, refresh](const auto& values) {
      if (m_model.set(s, values)) {
        commitSetting(s);
      } else {
        feedback(i18n::tr("settings.controls.unavailable"), Notice::Warning);
      }
      refresh();
    });
    editor->setOnAddPickerRequested([this, refresh, id = s.id] {
      m_listPicker = id;
      m_newListItem.clear();
      refresh();
    });
    content.addChild(std::move(editor));
    if (m_listPicker == s.id && !options.empty()) {
      auto picker = row(8);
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
      auto select = std::make_unique<Select>();
      select->setOptions(names);
      select->setFlexGrow(1);
      select->setSize(280, 38);
      if (!std::ranges::contains(ids, m_newListItem)) {
        m_newListItem = ids.front();
      }
      select->setSelectedIndexSilently(
          static_cast<std::size_t>(std::distance(ids.begin(), std::ranges::find(ids, m_newListItem)))
      );
      select->setOnSelectionChanged([this, ids](std::size_t i, std::string_view) { m_newListItem = ids.at(i); });
      picker->addChild(std::move(select));
      picker->addChild(button(
          i18n::tr("common.add"), "plus",
          [this, &s, refresh] {
            auto values = std::get<StringList>(m_model.get(s));
            values.push_back(m_newListItem);
            if (m_model.set(s, values)) {
              commitSetting(s);
            } else {
              feedback(i18n::tr("settings.controls.unavailable"), Notice::Warning);
            }
            m_listPicker.clear();
            refresh();
          },
          ButtonVariant::Primary, 38
      ));
      picker->addChild(button(
          i18n::tr("common.cancel"), "x",
          [this, refresh] {
            m_listPicker.clear();
            refresh();
          },
          ButtonVariant::Ghost, 38
      ));
      content.addChild(std::move(picker));
    }
  }

  void SettingsWindow::beginWidgetEditor(std::string name) {
    m_widgetEditor = std::move(name);
    m_model.selectWidget(m_widgetEditor);
    m_widgetSection.clear();
    m_chromeDirty = true;
    requestBody();
  }
  void SettingsWindow::closeWidgetEditor() {
    m_widgetEditor.clear();
    m_model.selectWidget({});
    m_chromeDirty = true;
    requestBody();
  }
  void SettingsWindow::widgetEditor(Flex& content) {
    const auto type = m_model.widgetType(m_widgetEditor);
    addTitle(
        content, i18n::tr("settings.widgets.title"), m_widgetEditor, i18n::tr("settings.widgets.instance", "type", type)
    );
    auto actions = row(8);
    actions->addChild(button(
        i18n::tr("settings.widgets.back"), "chevron-left", [this] { closeWidgetEditor(); }, ButtonVariant::Outline, 38
    ));
    actions->addChild(ui::spacer());
    actions->addChild(button(
        i18n::tr("settings.widgets.reset"), "refresh",
        [this] {
          m_model.resetWidget();
          requestBody(true);
          feedback(i18n::tr("settings.widgets.reset-done"), Notice::Success);
        },
        ButtonVariant::Ghost, 38
    ));
    content.addChild(std::move(actions));
    const auto prefix = "widget." + type + ".";
    std::vector<const Setting*> defs;
    std::set<std::string> keys;
    for (const auto& s : widgetSettings()) {
      if (s.id.starts_with(prefix)) {
        defs.push_back(&s);
        keys.insert(s.id.substr(prefix.size()));
      }
    }
    for (const auto& s : widgetSettings()) {
      if (s.id.starts_with("widget.common.") && !keys.contains(s.id.substr(14))) {
        defs.push_back(&s);
      }
    }
    std::vector<std::string> groups;
    for (const auto* s : defs) {
      if (!std::ranges::contains(groups, s->group)) {
        groups.push_back(s->group);
      }
    }
    if (!std::ranges::contains(groups, m_widgetSection)) {
      m_widgetSection = groups.front();
    }
    auto tabs = row(8);
    tabs->setWrap(true);
    for (const auto& group : groups) {
      auto b = button(
          i18n::tr("settings.navigation.groups." + group), "adjustments-horizontal",
          [this, group] {
            m_widgetSection = group;
            requestBody(true);
          },
          group == m_widgetSection ? ButtonVariant::Primary : ButtonVariant::Outline, 36
      );
      tabs->addChild(std::move(b));
    }
    content.addChild(std::move(tabs));
    std::erase_if(defs, [this](const Setting* s) { return s->group != m_widgetSection; });
    if (!defs.empty()) {
      addSection(content, defs, m_widgetSection);
    }
  }

} // namespace pollen
