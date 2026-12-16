#include "core/input/key_chord.h"
#include "preview.h"
#include "settings_window.h"
#include "ui/controls/drag_source.h"
#include "ui/controls/drop_zone.h"
#include "ui/controls/input.h"
#include "ui/controls/keybind_recorder.h"
#include "ui/controls/list_editor.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select.h"
#include "ui/controls/stepper.h"
#include "ui/controls/toggle.h"
#include "ui_parts.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <ranges>
#include <set>

namespace pollen {
  using namespace parts;
  void SettingsWindow::addSurfaceManagement(Flex& content, bool dock) {
    auto manager = card(14, 10);
    if (!dock) {
      auto header = row(7);
      header->setWrap(true);
      header->addChild(text("Bar", 15, ColorRole::OnSurface, FontWeight::SemiBold));
      spacer(*header);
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
          "Add bar", "plus",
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
      rename->setSize(32, 32);
      rename->setTooltip("Rename bar");
      commands->addChild(std::move(rename));
      auto up = button(
          "", "arrow-up",
          [this] {
            m_model.moveBar(-1);
            requestBody(true);
          },
          ButtonVariant::Ghost, 32
      );
      up->setSize(32, 32);
      up->setTooltip("Move bar up");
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
      down->setSize(32, 32);
      down->setTooltip("Move bar down");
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
      remove->setSize(32, 32);
      remove->setTooltip("Remove bar");
      remove->setEnabled(m_model.bars().size() > 1);
      commands->addChild(std::move(remove));
      header->addChild(std::move(commands));
      manager->addChild(std::move(header));
      if (m_addBar || m_renameBar) {
        auto field = row(10);
        auto input = std::make_unique<Input>();
        input->setValue(m_surfaceNameDraft);
        input->setPlaceholder("Bar name");
        input->setFlexGrow(1);
        input->setControlHeight(36);
        input->setOnChange([this](const std::string& v) { m_surfaceNameDraft = v; });
        field->addChild(std::move(input));
        field->addChild(button(
            m_addBar ? "Create" : "Rename", "check",
            [this] {
              if (m_addBar ? m_model.addBar(m_surfaceNameDraft) : m_model.renameBar(m_surfaceNameDraft)) {
                m_addBar = false;
                m_renameBar = false;
                requestBody(true);
              } else {
                feedback("Choose a unique bar name using letters, numbers, hyphens or underscores.");
              }
            },
            ButtonVariant::Primary, 36
        ));
        field->addChild(button(
            "Cancel", "x",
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
            "Remove " + m_model.surfaceProfile(false).name + " and its monitor overrides?", 14, ColorRole::Error,
            FontWeight::Medium, 0
        ));
        auto actions = row(8);
        actions->addChild(button(
            "Remove bar", "trash",
            [this] {
              m_model.deleteBar();
              m_confirmRemoveBar = false;
              requestBody(true);
            },
            ButtonVariant::Destructive, 36
        ));
        actions->addChild(button(
            "Cancel", "x",
            [this] {
              m_confirmRemoveBar = false;
              requestBody(true);
            },
            ButtonVariant::Ghost, 36
        ));
        confirm->addChild(std::move(actions));
        manager->addChild(std::move(confirm));
      }
      divider(*manager);
    }
    auto scope = row(10);
    scope->addChild(text("Monitor scope", 15, ColorRole::OnSurface, FontWeight::SemiBold));
    spacer(*scope);
    std::vector<std::string> scopes{"All displays"};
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
        "Add override", "plus",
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
          "Cancel", "x",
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
      inherited->addChild(copyBlock(
          "Editing " + current, "Unchanged settings inherit from All displays. Override only what you need.", 14
      ));
      inherited->addChild(button(
          "Remove override", "trash",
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
      if (s.page == p.id && (!s.advanced || m_showAdvanced) && !std::ranges::contains(groups, s.group)) {
        groups.push_back(s.group);
      }
    }
    auto& selectedGroup = m_surfaceGroups[p.id];
    if (!std::ranges::contains(groups, selectedGroup)) {
      selectedGroup = groups.front();
    }
    auto nav = row(7);
    nav->setWrap(true);
    const std::map<std::string, std::string> glyphs{
        {"Behavior", "adjustments-horizontal"},
        {"Layout & spacing", "ruler"},
        {"Shape", "shape"},
        {"Effects", "sparkles"},
        {"Widget defaults", "typography"},
        {"Widget sections", "apps"},
        {"Empty bar space", "mouse"},
        {"Launcher", "apps"},
        {"Icon focus styling", "focus"},
        {"Pinned applications", "pin"}
    };
    for (std::size_t i = 0; i < groups.size(); ++i) {
      auto b = button(
          groups[i], glyphs.contains(groups[i]) ? glyphs.at(groups[i]) : "adjustments-horizontal",
          [this, id = p.id, g = groups[i]] {
            m_surfaceGroups[id] = g;
            m_highlight.clear();
            m_listPicker.clear();
            requestBody(true);
          },
          groups[i] == selectedGroup ? ButtonVariant::Primary : ButtonVariant::Outline, 36
      );
      b->setFontSize(13);
      nav->addChild(std::move(b));
    }
    content.addChild(std::move(nav));
    std::vector<const Setting*> base;
    for (const auto& s : settings()) {
      if (s.page == p.id && s.group == selectedGroup && (!s.advanced || m_showAdvanced)) {
        base.push_back(&s);
      }
    }
    if (p.id == "panels" && selectedGroup == "Widget sections") {
      addWidgetSections(content);
      return;
    }
    if (!base.empty()) {
      addSection(content, base, selectedGroup);
    }
  }

  namespace {
    const std::vector<ListEditorOption>& barWidgetTypes() {
      static const std::vector<ListEditorOption> types{
          {"launcher", "Launcher", "apps"},
          {"wallpaper", "Wallpaper", "photo"},
          {"workspaces", "Workspaces", "layers-subtract"},
          {"clock", "Clock", "clock"},
          {"media", "Media", "music"},
          {"tray", "System tray", "dots"},
          {"notifications", "Notifications", "bell"},
          {"clipboard", "Clipboard", "clipboard"},
          {"network", "Network", "wifi"},
          {"bluetooth", "Bluetooth", "bluetooth"},
          {"volume", "Volume", "volume"},
          {"brightness", "Brightness", "sun"},
          {"battery", "Battery", "battery"},
          {"control-center", "Control center", "adjustments-horizontal"},
          {"session", "Session", "power"},
          {"active_window", "Active window", "app-window"},
          {"taskbar", "Taskbar", "layout-bottombar"},
          {"keyboard_layout", "Keyboard layout", "keyboard"},
          {"lock_keys", "Lock keys", "lock"},
          {"nightlight", "Night light", "moon"},
          {"power_profile", "Power profile", "bolt"},
          {"privacy", "Privacy", "shield-lock"},
          {"screenshot", "Screenshot", "camera"},
          {"settings", "Settings", "settings"},
          {"spacer", "Spacer", "space"},
          {"sysmon", "System monitor", "chart-line"},
          {"text", "Text", "typography"},
          {"theme_mode", "Theme mode", "sun-moon"},
          {"weather", "Weather", "cloud"},
          {"caffeine", "Caffeine", "coffee"},
          {"custom_button", "Custom button", "click"},
          {"audio_visualizer", "Audio visualizer", "wave-sine"},
          {"color_picker", "Color picker", "color-picker"}
      };
      return types;
    }
    const std::vector<ListEditorOption>& desktopWidgetTypes() {
      static const std::vector<ListEditorOption> types{
          {"audio_visualizer", "Audio visualizer", "wave-sine"},
          {"button", "Button", "click"},
          {"calendar", "Calendar", "calendar"},
          {"clock", "Clock", "clock"},
          {"fancy_audio_visualizer", "Fancy audio visualizer", "wave-sine"},
          {"label", "Label", "typography"},
          {"media_player", "Media player", "music"},
          {"sticker", "Sticker", "photo"},
          {"sysmon", "System monitor", "chart-line"},
          {"volume", "Volume", "volume"},
          {"weather", "Weather", "cloud"}
      };
      return types;
    }
  } // namespace

  void SettingsWindow::addWidgetSections(Flex& content) {
    const auto& types = barWidgetTypes();
    auto headline = column(7);
    headline->addChild(text("Arrange widgets", 18, ColorRole::OnSurface, FontWeight::SemiBold));
    headline->addChild(text(
        "Drag widgets to reorder or move them between Start, Center and End. Click a widget to configure it.", 13,
        ColorRole::OnSurfaceVariant, FontWeight::Normal, 0
    ));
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
          key == "bar.start"        ? "Start"
              : key == "bar.center" ? "Center"
                                    : "End",
          16, ColorRole::OnSurface, FontWeight::SemiBold
      ));
      title->addChild(text(std::to_string(items.size()), 13, ColorRole::OnSurfaceVariant));
      spacer(*title);
      title->addChild(button("Add widget", "plus", [this, key] { openWidgetPicker(key); }, ButtonVariant::Outline, 34));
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
        const auto title = it == types.end() ? name : it->label;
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
        drag->setTooltip("Drag to another section or configure");
        drag->setOnClick([this, name] { beginWidgetEditor(name); });
        drag->addChild(icon("grip-vertical", 15, ColorRole::OnSurfaceVariant));
        drag->addChild(icon(glyph, 17, ColorRole::Primary));
        auto label = text(title + (name == type ? "" : " · " + name), 13, ColorRole::OnSurface, FontWeight::Medium, 0);
        label->setFlexGrow(1);
        drag->addChild(std::move(label));
        cell->addChild(std::move(drag));
        auto config = button("", "settings", [this, name] { beginWidgetEditor(name); }, ButtonVariant::Ghost, 30);
        config->setSize(27, 30);
        config->setTooltip("Configure " + name);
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
        remove->setTooltip("Remove " + name);
        cell->addChild(std::move(remove));
        chunk->addChild(std::move(cell));
        itemsFlow->addChild(std::move(chunk));
      }
      if (items.empty()) {
        auto emptySection = zone(0, sectionW - 24, 40);
        emptySection->setZoneBorder(colorSpecFromRole(ColorRole::OutlineVariant, .4F), 1);
        emptySection->setPadding(10, 12);
        emptySection->addChild(text("Drop widgets here", 13, ColorRole::OnSurfaceVariant));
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
  void SettingsWindow::closeWidgetPicker() {
    m_pickerTarget.clear();
    m_pickerDirty = true;
    m_surface.requestLayout();
  }
  void SettingsWindow::selectWidgetType(std::string type) {
    if (m_pickerTarget == "desktop") {
      m_model.addDesktopWidget(std::move(type));
      m_desktopWidgetIndex = m_model.desktopWidgets.size() - 1;
    } else {
      auto items = std::get<StringList>(m_model.get(m_pickerTarget));
      items.push_back(m_model.addWidget(std::move(type)));
      m_model.set(setting(m_pickerTarget), std::move(items));
    }
    closeWidgetPicker();
    requestBody(true);
  }
  void SettingsWindow::buildWidgetPicker() {
    if (m_pickerOverlay) {
      m_dispatcher.setFocus(nullptr);
      m_root->removeChild(m_pickerOverlay);
    }
    m_pickerOverlay = nullptr;
    m_pickerSearch = nullptr;
    m_pickerResults = nullptr;
    m_pickerDirty = false;
    if (m_pickerTarget.empty()) {
      return;
    }
    const auto w = static_cast<float>(m_width), h = static_cast<float>(m_height);
    auto overlay = box(rgba(0, 0, 0, .48F), w, h);
    overlay->setZIndex(100);
    auto scrim = std::make_unique<InputArea>();
    scrim->setSize(w, h);
    scrim->setOnClick([this](const auto&) { closeWidgetPicker(); });
    overlay->addChild(std::move(scrim));
    const float dw = std::min(w - 48, 620.F), dh = std::min(h - 48, 540.F);
    auto dialog = box(palette.surfaceContainerLow, dw, dh, 16);
    dialog->setBorder(palette.outlineVariant, 1);
    auto shield = std::make_unique<InputArea>();
    shield->setSize(dw, dh);
    shield->setOnClick([](const auto&) {});
    dialog->addChild(std::move(shield));
    auto header = row(9);
    header->setSize(dw - 32, 42);
    header->addChild(icon("apps", 23));
    header->addChild(text("Add widget", 21, ColorRole::OnSurface, FontWeight::SemiBold));
    spacer(*header);
    auto close = button("", "x", [this] { closeWidgetPicker(); }, ButtonVariant::Ghost, 36);
    close->setSize(36, 36);
    close->setTooltip("Close");
    header->addChild(std::move(close));
    place(*dialog, std::move(header), 16, 12);
    auto search = std::make_unique<Input>();
    search->setSize(dw - 32, 40);
    search->setValue(m_pickerQuery);
    search->setPlaceholder("Search widgets");
    search->setClearButtonEnabled(true);
    search->setOnChange([this](const std::string& value) {
      m_pickerQuery = value;
      m_pickerResultsDirty = true;
      m_surface.requestLayout();
    });
    search->setSubmitOnEnter(true);
    search->setOnSubmit([this](const std::string&) {
      const auto& options = m_pickerTarget == "desktop" ? desktopWidgetTypes() : barWidgetTypes();
      auto lower = [](std::string s) {
        std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
      };
      auto query = lower(m_pickerQuery);
      for (const auto& opt : options) {
        if (lower(opt.label).contains(query) || lower(opt.value).contains(query)) {
          selectWidgetType(opt.value);
          break;
        }
      }
    });
    m_pickerSearch = place(*dialog, std::move(search), 16, 65);
    auto results = std::make_unique<ScrollView>();
    results->setSize(dw - 30, dh - 122);
    results->setScrollbarVisible(true);
    results->content()->setAlign(FlexAlign::Stretch);
    results->content()->setGap(5);
    results->content()->setPadding(2);
    m_pickerResults = place(*dialog, std::move(results), 15, 114);
    place(*overlay, std::move(dialog), (w - dw) * .5F, (h - dh) * .5F);
    m_pickerOverlay = place(*m_root, std::move(overlay), 0, 0);
    refreshWidgetPickerResults();
    m_dispatcher.setFocus(m_pickerSearch->inputArea());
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
    auto lower = [](std::string s) {
      std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      return s;
    };
    const auto query = lower(m_pickerQuery);
    auto opts = m_pickerTarget == "desktop" ? desktopWidgetTypes() : barWidgetTypes();
    std::ranges::sort(opts, {}, &ListEditorOption::label);
    for (const auto& opt : opts) {
      if (lower(opt.label).contains(query) || lower(opt.value).contains(query)) {
        auto tile = row(10);
        tile->setPadding(4, 8);
        tile->addChild(icon(opt.icon, 22));
        auto caption = text(opt.label, 15, ColorRole::OnSurface, FontWeight::Medium, 0);
        caption->setFlexGrow(1);
        tile->addChild(std::move(caption));
        tile->addChild(
            button("Add", "plus", [this, id = opt.value] { selectWidgetType(id); }, ButtonVariant::Outline, 32)
        );
        content.addChild(std::move(tile));
      }
    }
    if (content.children().empty()) {
      content.addChild(text("No widgets match.", 14, ColorRole::OnSurfaceVariant));
    }
    m_pickerResults->requestScrollToOffset(0);
  }

  void SettingsWindow::addDesktopWidgetEditor(Flex& content) {
    auto panel = card(14, 12);
    auto title = row(10);
    title->addChild(copyBlock("Desktop widget editor", "Add a widget, then adjust its placement and appearance.", 16));
    title->addChild(button("Add widget", "plus", [this] { openWidgetPicker("desktop"); }, ButtonVariant::Primary, 38));
    panel->addChild(std::move(title));
    auto scene = desktopPreview(m_model, "wallpaper", std::min(710.F, m_contentWidth - 32), 200);
    const float sw = scene->width();
    if (m_model.desktopWidgets.empty()) {
      auto label = text("No desktop widgets yet", 17, ColorRole::OnSurface, FontWeight::SemiBold);
      place(*scene, std::move(label), 20, 22);
      place(
          *scene,
          text(
              "Add a clock, calendar, media player, or another widget.", 13, ColorRole::OnSurfaceVariant,
              FontWeight::Normal, 0
          ),
          20, 50
      );
    } else {
      for (std::size_t i = 0; i < m_model.desktopWidgets.size(); ++i) {
        const auto& widget = m_model.desktopWidgets[i];
        if (!widget.enabled) {
          continue;
        }
        const float ww = std::max(60.F, static_cast<float>(widget.width) / 1280 * sw),
                    wh = std::max(28.F, static_cast<float>(widget.height) / 720 * 200);
        auto preview = box(palette.surfaceContainer, ww, wh, 7);
        preview->setBorder(i == m_desktopWidgetIndex ? palette.primary : palette.outlineVariant, 1);
        auto name =
            text(widget.type == "clock" ? "13:30" : widget.type, 12, ColorRole::OnSurface, FontWeight::Medium, 0);
        name->setMaxWidth(ww - 10);
        place(*preview, std::move(name), 5, 5);
        auto area = std::make_unique<InputArea>();
        area->setSize(ww, wh);
        area->setCursorShape(4);
        area->setOnClick([this, i](const auto&) {
          m_desktopWidgetIndex = i;
          requestBody(true);
        });
        preview->addChild(std::move(area));
        place(
            *scene, std::move(preview),
            std::clamp(static_cast<float>(widget.x) / 1280 * sw - ww / 2, 0.F, std::max(0.F, sw - ww)),
            std::clamp(static_cast<float>(widget.y) / 720 * 200 - wh / 2, 0.F, std::max(0.F, 200 - wh))
        );
      }
    }
    panel->addChild(std::move(scene));
    for (std::size_t i = 0; i < m_model.desktopWidgets.size(); ++i) {
      const auto& widget = m_model.desktopWidgets[i];
      auto line = row(7);
      auto select = button(
          widget.id, "apps",
          [this, i] {
            m_desktopWidgetIndex = i;
            requestBody(true);
          },
          ButtonVariant::Ghost, 35
      );
      select->setSelected(i == m_desktopWidgetIndex);
      select->setFlexGrow(1);
      select->setContentAlign(ButtonContentAlign::Start);
      line->addChild(std::move(select));
      line->addChild(button(
          "", "trash",
          [this, i] {
            m_model.desktopWidgets.erase(m_model.desktopWidgets.begin() + static_cast<std::ptrdiff_t>(i));
            m_desktopWidgetIndex = 0;
            requestBody(true);
          },
          ButtonVariant::Ghost, 32
      ));
      panel->addChild(std::move(line));
    }
    content.addChild(std::move(panel));
    if (m_model.desktopWidgets.empty()) {
      return;
    }
    m_desktopWidgetIndex = std::min(m_desktopWidgetIndex, m_model.desktopWidgets.size() - 1);
    auto& widget = m_model.desktopWidgets[m_desktopWidgetIndex];
    auto properties = card(14, 10);
    properties->addChild(text("Configure " + widget.id, 16, ColorRole::OnSurface, FontWeight::SemiBold, 0));
    auto output = row(10);
    output->addChild(text("Monitor", 14));
    spacer(*output);
    auto select = std::make_unique<Select>();
    select->setOptions({"DP-1", "eDP-1"});
    select->setSize(210, 38);
    select->setSelectedIndexSilently(widget.output == "DP-1" ? 0 : 1);
    select->setOnSelectionChanged([this](std::size_t i, std::string_view) {
      m_model.desktopWidgets[m_desktopWidgetIndex].output = i ? "eDP-1" : "DP-1";
      requestBody(true);
    });
    output->addChild(std::move(select));
    properties->addChild(std::move(output));
    auto step = [this, &properties](
                    std::string_view title, int DesktopWidget::* member, int min, int max, std::string suffix
                ) {
      auto r = row(8);
      r->addChild(text(title, 14));
      spacer(*r);
      auto control = std::make_unique<Stepper>();
      control->setRange(min, max);
      control->setStep(1);
      control->setValue(m_model.desktopWidgets[m_desktopWidgetIndex].*member);
      control->setValueSuffix(std::move(suffix));
      control->setSize(186, 38);
      control->setOnValueChanged([this, member](int n) { m_model.desktopWidgets[m_desktopWidgetIndex].*member = n; });
      control->setOnValueCommitted([this](int) { requestBody(true); });
      r->addChild(std::move(control));
      properties->addChild(std::move(r));
    };
    step("Horizontal position", &DesktopWidget::x, 0, 1280, "px");
    step("Vertical position", &DesktopWidget::y, 0, 720, "px");
    step("Width", &DesktopWidget::width, 40, 1280, "px");
    step("Height", &DesktopWidget::height, 20, 720, "px");
    step("Rotation", &DesktopWidget::rotation, -180, 180, "°");
    auto toggle = [this, &properties](std::string_view title, bool DesktopWidget::* member) {
      auto r = row(8);
      r->addChild(text(title, 14));
      spacer(*r);
      auto control = std::make_unique<Toggle>();
      control->setCheckedImmediate(m_model.desktopWidgets[m_desktopWidgetIndex].*member);
      control->setOnChange([this, member](bool v) {
        m_model.desktopWidgets[m_desktopWidgetIndex].*member = v;
        requestBody(true);
      });
      r->addChild(std::move(control));
      properties->addChild(std::move(r));
    };
    toggle("Enabled", &DesktopWidget::enabled);
    toggle("Flip horizontally", &DesktopWidget::flipX);
    toggle("Flip vertically", &DesktopWidget::flipY);
    content.addChild(std::move(properties));
    m_model.selectDesktopWidget(m_desktopWidgetIndex);
    std::vector<std::string> groups;
    const auto prefix = "desktop_widget." + widget.type + ".";
    for (const auto& def : desktopWidgetSettings()) {
      if (def.id.starts_with(prefix) && !std::ranges::contains(groups, def.group)) {
        groups.push_back(def.group);
      }
    }
    for (const auto& group : groups) {
      std::vector<const Setting*> defs;
      for (const auto& def : desktopWidgetSettings()) {
        if (def.id.starts_with(prefix) && def.group == group) {
          defs.push_back(&def);
        }
      }
      addSection(content, defs, group);
    }
  }

  void SettingsWindow::addListEditor(Flex& content, const Setting& s) {
    auto current = std::get<StringList>(m_model.get(s));
    if (s.page == "navigation-keys") {
      for (std::size_t i = 0; i < current.size() + (m_listPicker == s.id && current.size() < 4 ? 1 : 0); ++i) {
        auto row = parts::row(8);
        auto record = std::make_unique<KeybindRecorder>();
        record->setModifierPolicy(ModifierPolicy::Optional);
        record->setUnsetPlaceholder("Record key");
        record->setRecordingPlaceholder("Press keys…");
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
        row->addChild(button(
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
        ));
        content.addChild(std::move(row));
      }
      auto add = button(
          "Add key", "plus",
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
    auto editor = std::make_unique<ListEditor>();
    editor->setAddLabel(s.id == "dock.pinned" ? "Add application" : "Add item");
    editor->setAddPlaceholder("Add item");
    editor->setSuggestedOptions(options);
    editor->setDragTooltip("Drag to reorder");
    wireListEditor(*editor, current, [this, &s](const auto& values) {
      m_model.set(s, values);
      requestBody(true);
    });
    editor->setOnAddPickerRequested([this, id = s.id] {
      m_listPicker = id;
      m_newListItem.clear();
      requestBody(true);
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
          "Add", "plus",
          [this, &s] {
            auto values = std::get<StringList>(m_model.get(s));
            values.push_back(m_newListItem);
            m_model.set(s, values);
            m_listPicker.clear();
            requestBody(true);
          },
          ButtonVariant::Primary, 38
      ));
      picker->addChild(button(
          "Cancel", "x",
          [this] {
            m_listPicker.clear();
            requestBody(true);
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
    addTitle(content, "BAR WIDGET", m_widgetEditor, "Configure this widget instance · " + type);
    auto actions = row(8);
    actions->addChild(
        button("Back to widget section", "chevron-left", [this] { closeWidgetEditor(); }, ButtonVariant::Outline, 38)
    );
    spacer(*actions);
    actions->addChild(button(
        "Reset widget", "refresh",
        [this] {
          m_model.resetWidget();
          requestBody(true);
          feedback("Widget settings reset.");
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
          group, "adjustments-horizontal",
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
