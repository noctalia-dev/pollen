#include "app/settings_window.h"
#include "core/input/key_symbols.h"
#include "features/apps/startup_view.h"
#include "i18n/i18n.h"
#include "render/core/async_texture_cache.h"
#include "render/render_context.h"
#include "ui/action_overlay.h"
#include "ui/controls/color_picker.h"
#include "ui/controls/input.h"
#include "ui/controls/select.h"
#include "ui/ui_parts.h"
#include "util/file_utils.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <glib.h>
#include <unistd.h>

namespace pollen {
  using namespace parts;
  namespace fs = std::filesystem;

  void SettingsWindow::openForm(Modal modal, std::string focus) {
    m_dispatcher.stashTabFocus();
    m_dispatcher.setFocus(nullptr);
    m_modal = std::move(modal);
    m_pickerQuery.clear();
    m_pickerFocus = std::move(focus);
    m_pickerDirty = true;
    m_surface.requestLayout();
  }

  UsersHost SettingsWindow::usersHost() {
    return {
        .model = m_model,
        .feedback = [this](const std::string& message, Notice kind) { feedback(message, kind); },
        .refresh =
            [this](bool identity) {
              if (identity) {
                m_chromeDirty = true;
              }
              if (identity || (isProfilePage(m_location.page) && m_query.empty() && !pickerOpen())) {
                requestBody(true);
              }
            },
        .open = [this](UserEditor editor, std::string focus) { openForm(std::move(editor), std::move(focus)); },
        .close = [this] { closePicker(); },
        .choosePicture = [this](auto choose) { openFilePicker(setting("shell.avatar_path"), std::move(choose)); },
        .setOverride =
            [this](const std::string& file) {
              const auto& field = setting("shell.avatar_path");
              if (!controlEnabled(field)) {
                return false;
              }
              change(field, file);
              return !m_desktopFailure && selected(m_model, field.id) == file;
            },
        .invalidatePicture =
            [this](const std::string& file) {
              if (auto* cache = m_render.asyncTextureCache(); cache && !file.empty()) {
                cache->invalidatePath(file);
              }
            },
    };
  }

  TimeHost SettingsWindow::timeHost() {
    return {
        .feedback = [this](const std::string& message, Notice kind) { feedback(message, kind); },
        .requestBody =
            [this] {
              if (timeVisible() && !m_bodyDirty && canRefreshConfig()) {
                requestBody(true);
              }
            },
        .chooseZone = [this] { openForm(ZonePicker{}, {}); },
        .editTime = [this](timedate::SetTime draft) { openForm(std::move(draft), "settings.time.date"); },
        .closeEditor = [this] { closePicker(); },
    };
  }

  bool SettingsWindow::networkVisible() const {
    return m_location.page == desktop::ipc::network::page && m_query.empty() && !m_appPicker;
  }

  NetworkHost SettingsWindow::networkHost() {
    return {
        .feedback = [this](const std::string& message, Notice kind) { feedback(message, kind); },
        .showEditor =
            [this] {
              if (!editingNetwork()) {
                m_dispatcher.stashTabFocus();
                m_modal = NetworkProfileModal{};
              }
              m_dispatcher.setFocus(nullptr);
              m_pickerFocus.clear();
              m_pickerDirty = true;
              m_surface.requestLayout();
            },
        .closeEditor = [this] { closePicker(); },
        .requestBody =
            [this] {
              if (networkVisible() && !m_bodyDirty && canRefreshConfig()) {
                requestBody(true);
              }
            },
    };
  }

  bool SettingsWindow::calendarVisible() const {
    return !m_location.page.empty()
        && page(m_location.page).extra == PageExtra::CalendarAccounts
        && m_query.empty()
        && !m_appPicker;
  }

  CalendarHost SettingsWindow::calendarHost() {
    return {
        .fileChooser = m_fileChooser,
        .canEditDesktop = [this] { return canEditDesktop(); },
        .activationToken = [this] { return m_wayland.requestActivationToken(m_surface.wlSurface()); },
        .feedback = [this](const std::string& message, Notice kind) { feedback(message, kind); },
        .showEditor =
            [this](std::string focus) {
              if (!editingCalendar()) {
                m_dispatcher.stashTabFocus();
                m_modal = CalendarAccountModal{};
              }
              m_dispatcher.setFocus(nullptr);
              m_pickerFocus = std::move(focus);
              m_pickerDirty = true;
              m_surface.requestLayout();
            },
        .closeEditor = [this] { closePicker(); },
        .pickColor =
            [this](Color color) {
              m_colorEdit = ColorEdit{.color = color};
              m_colorDirty = true;
              m_surface.requestLayout();
            },
        .requestBody =
            [this] {
              if (calendarVisible() && !m_bodyDirty && canRefreshConfig()) {
                requestBody(true);
              }
            },
        .refreshDesktop = [this] { desktopChanged(); },
        .enableSync =
            [this] {
              const auto& field = setting("calendar.enabled");
              if (m_model.set(field, true)) {
                commitSetting(field);
              }
            },
    };
  }

  bool SettingsWindow::pickerOpen() const {
    return m_widgets.editing() || !std::holds_alternative<std::monostate>(m_modal);
  }

  void SettingsWindow::closePicker() {
    m_dispatcher.setFocus(nullptr);
    if (activeKeybind() || activeRuleModal() || m_model.ruleDraft || editingForm()) {
      clearFeedback();
    }
    if (std::holds_alternative<UserEditor>(m_modal)) {
      m_users.discard();
      requestBody(true);
    }
    if (editingNetwork()) {
      m_network.discard();
      requestBody(true);
    }
    if (editingCalendar()) {
      m_calendar.discard();
      requestBody(true);
    }
    if (m_widgets.editing()) {
      m_model.selectWidget({});
      m_listPicker.clear();
    }
    m_modal = std::monostate{};
    m_model.ruleDraft.reset();
    if (m_rules.hasFields()) {
      m_listPicker.clear();
      m_rules.clear();
    }
    m_pickerDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::saveStartupCommand(startup::Command command) {
    if (!command.valid()) {
      return;
    }
    const auto& field = setting(kAutostart);
    auto commands = std::get<StringList>(m_model.get(field));
    closePicker();
    if (!controlEnabled(field) || (command.index && *command.index >= commands.size())) {
      feedback(i18n::tr("settings.controls.unavailable"), Notice::Warning);
      return;
    }
    if (command.index) {
      commands[*command.index] = std::move(command.text);
    } else {
      commands.push_back(std::move(command.text));
    }
    change(field, commands);
  }

  void SettingsWindow::buildPicker(Renderer& renderer) {
    m_dropdown.closeSelectDropdown();
    if (m_model.ruleDraft && m_pickerResults && !m_pickerSearch) {
      m_rules.setScroll(m_pickerResults->scrollOffset());
    }
    const bool widget = m_widgets.editing();
    const bool calendar = editingCalendar();
    const bool network = editingNetwork();
    auto* user = std::get_if<UserEditor>(&m_modal);
    auto* time = std::get_if<timedate::SetTime>(&m_modal);
    auto* command = std::get_if<startup::Command>(&m_modal);
    const bool form = editingForm();
    const float editorScroll = (widget || form) && m_pickerResults ? m_pickerResults->scrollOffset() : 0;
    if (m_pickerOverlay) {
      m_dispatcher.setFocus(nullptr);
      m_calendar.preservePasswordField();
      m_users.preservePasswords();
      m_root->removeChild(m_pickerOverlay);
    }
    m_pickerOverlay = nullptr;
    m_pickerSearch = nullptr;
    m_pickerResults = nullptr;
    m_display.clearCountdown();
    m_pickerDirty = false;
    m_pickerResultsDirty = false;
    if (!pickerOpen()) {
      m_dispatcher.restoreStashedTabFocus();
      return;
    }
    const auto w = static_cast<float>(m_width), h = static_cast<float>(m_height);
    auto overlay = box(ColorRole::Scrim, w, h);
    if (widget || form) {
      overlay->setFill(colorSpecFromRole(ColorRole::Scrim, .5F));
    }
    overlay->setZIndex(100);
    auto scrim = std::make_unique<InputArea>();
    scrim->setSize(w, h);
    const bool preview = m_model.displayPreviewing();
    scrim->setOnClick([this](const auto&) {
      if (!m_model.displayPreviewing()) {
        closePicker();
      }
    });
    overlay->addChild(std::move(scrim));
    const bool keybind = activeKeybind() != nullptr;
    const bool rule = activeRuleModal() != nullptr;
    const bool optionPicker = browsingOptions();
    const bool scratchpad = activeScratchpadPrompt() != nullptr;
    const bool editor = keybind || rule || widget || form;
    const float dw = std::min(w - 48, keybind ? 710.F : editor ? 704.F : (scratchpad || preview) ? 480.F : 620.F);
    const float pickerHeight = keybind ? 850.F : editor ? 660.F : preview ? 174.F : scratchpad ? 250.F : 540.F;
    const float dh = editingKeybind() ? h - 48 : std::min(h - 48, pickerHeight);
    auto dialog = box(editor ? ColorRole::Surface : ColorRole::SurfaceContainerLow, dw, dh, Style::radiusXl);
    dialog->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
    auto shield = std::make_unique<InputArea>();
    auto* backdrop = shield.get();
    shield->setOnClick([](const auto&) {});
    dialog->addChild(std::move(shield));
    auto header = row(Style::spaceSm);
    const float inset = editor ? 22 : 16;
    header->setSize(dw - 2 * inset, Style::controlHeightLg);
    std::string title;
    if (user) {
      header->addChild(icon("user-circle", Style::fontSizeHeader));
      title = UsersPage::title(*user);
    } else if (time || browsingZones()) {
      header->addChild(icon(time ? "clock" : "world", Style::fontSizeHeader));
      title = i18n::tr(time ? "settings.time.edit" : "settings.time.choose-zone");
    } else if (command) {
      header->addChild(icon("terminal-2", Style::fontSizeHeader));
      title = i18n::tr(command->index ? "settings.startup.edit-command" : "settings.startup.add-command");
    } else if (browsingStartupApps()) {
      header->addChild(icon("apps", Style::fontSizeHeader));
      title = i18n::tr("settings.controls.add-app");
    } else if (browsingTypes()) {
      header->addChild(icon("file", Style::fontSizeHeader));
      title = i18n::tr("settings.apps.browse");
    } else if (optionPicker) {
      auto back = button(
          "", "arrow-left",
          [this] {
            if (activeRulePicker()) {
              m_rules.returnFromPicker();
            } else {
              m_keybinds.returnFromPicker();
            }
          },
          ButtonVariant::Ghost, Style::controlHeight
      );
      back->setTooltip(i18n::tr("settings.window.back"));
      header->addChild(std::move(back));
      title = activeRulePicker()
          ? i18n::tr(
                *activeRulePicker() == RuleSection::Conditions ? "settings.rules.condition" : "settings.rules.effect"
            )
          : i18n::tr("settings.keybinds.choose");
    } else if (keybind) {
      header->addChild(icon("keyboard", Style::fontSizeHeader * 1.15F));
      title = i18n::tr(m_keybinds.index() ? "settings.keybinds.edit" : "settings.keybinds.add");
    } else if (rule) {
      header->addChild(icon("list-details", Style::fontSizeHeader * 1.15F));
      const bool edit = m_model.ruleDraft->index.has_value();
      title = collectionKind(m_model.ruleDraft->page) == CollectionKind::LayerRules
          ? i18n::tr(edit ? "settings.rules.edit-layer" : "settings.rules.add-layer")
          : i18n::tr(edit ? "settings.rules.edit-window" : "settings.rules.add-window");
    } else if (network) {
      header->addChild(icon(m_network.editorIcon(), Style::fontSizeHeader));
      title = m_network.editorTitle();
    } else if (calendar) {
      header->addChild(icon("calendar-event", Style::fontSizeHeader));
      title = m_calendar.editorTitle();
    } else if (widget) {
      header->addChild(icon("settings", Style::fontSizeHeader));
      title = m_widgets.editorTitle();
    } else if (preview) {
      header->addChild(icon("device-desktop", Style::fontSizeHeader * 1.15F));
      title = i18n::tr("settings.displays.keep-question");
    } else if (scratchpad) {
      header->addChild(icon("layers-subtract", Style::fontSizeHeader * 1.15F));
      title = i18n::tr("settings.scratchpads.choose");
    } else {
      header->addChild(icon("apps", Style::fontSizeHeader * 1.15F));
      const auto* picker = activeWidgetPicker();
      title = i18n::tr(
          picker && Model::isHomeColumn(picker->target) ? "settings.control-center.add" : "settings.widgets.add"
      );
    }
    header->addChild(text(title, Style::fontSizeHeader, ColorRole::OnSurface, FontWeight::SemiBold));
    header->addChild(ui::spacer());
    if (widget) {
      m_widgets.addResetAction(*header);
    }
    if (!preview) {
      auto close = button("", "x", [this] { closePicker(); }, ButtonVariant::Ghost, Style::controlHeight);
      close->setTooltip(i18n::tr("common.close"));
      header->addChild(std::move(close));
    }
    place(*dialog, std::move(header), inset, 12);
    if (optionPicker) {
      addOptionPicker(*dialog, renderer);
    } else if (widget || form) {
      const auto y = Style::spaceMd + Style::controlHeightLg + Style::spaceSm;
      auto body = ui::scrollView(
          {.scrollbarVisible = true,
           .viewportPaddingH = 0,
           .viewportPaddingV = 0,
           .width = dw - 2 * inset,
           .height = dh - y - (form ? 72.F : Style::spaceLg)}
      );
      body->setReserveScrollbarGutter(true);
      body->content()->setAlign(FlexAlign::Stretch);
      body->content()->setGap(Style::spaceMd);
      body->requestScrollToOffset(editorScroll);
      m_pickerResults = place(*dialog, std::move(body), inset, y);
      if (form) {
        auto footer = row(Style::spaceSm);
        auto& content = *m_pickerResults->content();
        if (user) {
          m_users.buildEditor(content, *user);
          m_users.buildFooter(*footer, *user);
        } else if (command) {
          startup::buildEditor(
              content, *footer, *command, [this, command] { saveStartupCommand(*command); }, [this] { closePicker(); }
          );
        } else if (time) {
          m_time.buildEditor(content, *time);
          m_time.buildFooter(*footer, *time);
        } else if (network) {
          m_network.buildEditor(content);
          m_network.buildFooter(*footer);
        } else {
          m_calendar.buildEditor(content);
          m_calendar.buildFooter(*footer);
        }
        const float width = dw - 2 * inset;
        LayoutConstraints constraints;
        constraints.setExactWidth(m_pickerResults->contentViewportWidth(true));
        const float height = std::min(m_pickerResults->height(), content.measure(renderer, constraints).height);
        m_pickerResults->setSize(width, height);
        dialog->setSize(dw, y + height + 72);
        footer->setSize(width, Style::controlHeightLg);
        place(*dialog, dividerLine(width), inset, dialog->height() - 64);
        place(*dialog, std::move(footer), inset, dialog->height() - 54);
      } else {
        m_widgets.buildEditor(*m_pickerResults->content());
      }
    } else if (editor) {
      addEditor(*dialog, renderer);
    } else if (preview) {
      m_display.addConfirmation(*dialog);
    } else if (scratchpad) {
      addScratchpadPicker(*dialog);
    } else {
      m_widgets.addPicker(*dialog);
    }
    backdrop->setSize(dw, dialog->height());
    const auto top = (h - dialog->height()) * .5F;
    place(*overlay, std::move(dialog), (w - dw) * .5F, top);
    m_pickerOverlay = place(*m_root, std::move(overlay), 0, 0);
    if (m_pickerSearch) {
      m_dispatcher.setFocus(m_pickerSearch->inputArea());
    } else {
      m_dispatcher.restoreTabFocus({.index = {}, .key = m_pickerFocus});
    }
  }

  void SettingsWindow::refreshControl(const Setting& field) {
    if (m_model.editingRule(field)) {
      m_rules.refresh(field.id);
    } else {
      requestBody(true);
    }
  }

  void SettingsWindow::setColor(const Setting& field, const std::string& value) {
    if (m_model.set(field, value) && !m_model.editingRule(field)) {
      commitSetting(field);
    }
    refreshControl(field);
  }

  void SettingsWindow::closeColorPicker() {
    m_colorEdit.reset();
    m_colorDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::applyColor() {
    const auto [field, color] = *m_colorEdit;
    closeColorPicker();
    // The backend can go away while the dialog is open.
    if (!field) {
      m_calendar.setColor(formatRgbHex(color));
    } else if (controlEnabled(*field)) {
      setColor(*field, color.a < 1 ? formatRgbaHex(color) : formatRgbHex(color));
    }
  }

  void SettingsWindow::buildColorPicker() {
    m_colorDirty = false;
    m_dropdown.closeSelectDropdown();
    if (m_colorOverlay) {
      m_dispatcher.setFocus(nullptr);
      m_root->removeChild(m_colorOverlay);
      m_colorOverlay = nullptr;
    }
    if (!m_colorEdit) {
      m_dispatcher.restoreTabFocus(std::exchange(m_colorFocus, {}));
      return;
    }
    if (!m_colorFocus.index && !m_colorFocus.key) {
      m_colorFocus = m_dispatcher.captureTabFocus();
    }
    const auto w = static_cast<float>(m_width), h = static_cast<float>(m_height);
    auto overlay = box(ColorRole::Scrim, w, h);
    overlay->setFill(colorSpecFromRole(ColorRole::Scrim, .5F));
    overlay->setZIndex(101);
    auto scrim = std::make_unique<InputArea>();
    scrim->setSize(w, h);
    scrim->setOnClick([this](const auto&) { closeColorPicker(); });
    overlay->addChild(std::move(scrim));

    constexpr float width = 340, inset = Style::spaceLg;
    auto content = column(Style::spaceMd);
    content->setAlign(FlexAlign::Stretch);
    content->addChild(text(
        m_colorEdit->field ? m_colorEdit->field->title() : i18n::tr("settings.calendar.color"), Style::fontSizeTitle,
        ColorRole::OnSurface, FontWeight::SemiBold
    ));
    auto picker = std::make_unique<ColorPicker>();
    picker->setPickerWidth(width - 2 * inset);
    picker->setAlphaEnabled(m_colorEdit->field != nullptr);
    picker->setColor(m_colorEdit->color);
    picker->setOnColorChanged([this](const Color& color) {
      if (m_colorEdit) {
        m_colorEdit->color = color;
      }
    });
    auto* hex = picker->primaryInputArea();
    content->addChild(std::move(picker));
    auto footer = row(Style::spaceSm);
    footer->addChild(ui::spacer());
    footer->addChild(button(
        i18n::tr("common.cancel"), "", [this] { closeColorPicker(); }, ButtonVariant::Outline, Style::controlHeight
    ));
    footer->addChild(button(
        i18n::tr("common.apply"), "check", [this] { applyColor(); }, ButtonVariant::Primary, Style::controlHeight
    ));
    content->addChild(std::move(footer));

    LayoutConstraints constraints;
    constraints.setExactWidth(width - 2 * inset);
    const float height = content->measure(m_surface.renderTarget().renderer(), constraints).height + 2 * inset;
    content->setSize(width - 2 * inset, height - 2 * inset);
    auto dialog = box(ColorRole::SurfaceContainerLow, width, height, Style::radiusXl);
    dialog->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
    auto shield = std::make_unique<InputArea>();
    shield->setSize(width, height);
    shield->setOnClick([](const auto&) {});
    dialog->addChild(std::move(shield));
    place(*dialog, std::move(content), inset, inset);
    place(*overlay, std::move(dialog), (w - width) * .5F, (h - height) * .5F);
    m_colorOverlay = place(*m_root, std::move(overlay), 0, 0);
    m_dispatcher.setFocus(hex);
  }

  void SettingsWindow::addEditor(Box& dialog, Renderer& renderer) {
    const float w = dialog.width() - 44;
    float h = dialog.height();
    auto footer = row(Style::spaceSm);
    footer->setSize(w, Style::controlHeightLg);
    footer->addChild(ui::spacer());
    footer->addChild(
        button(i18n::tr("common.cancel"), "", [this] { closePicker(); }, ButtonVariant::Outline, Style::controlHeight)
    );
    auto save = button(
        i18n::tr(m_model.ruleDraft ? "settings.rules.save" : "settings.keybinds.save"), "check",
        [this] {
          if (m_model.ruleDraft) {
            m_rules.save();
          } else {
            m_keybinds.save();
          }
        },
        ButtonVariant::Primary, Style::controlHeight
    );
    save->setTooltip(i18n::tr(m_model.ruleDraft ? "settings.rules.save-hint" : "settings.keybinds.save-hint"));
    footer->addChild(std::move(save));

    auto body = ui::scrollView({.scrollbarVisible = true, .viewportPaddingH = 0, .viewportPaddingV = 0});
    auto& content = *body->content();
    content.setAlign(FlexAlign::Stretch);
    content.setPadding(Style::spaceSm, Style::spaceSm, m_model.ruleDraft ? Style::spaceMd : Style::spaceSm, 2);
    content.setGap(m_model.ruleDraft ? 18 : 14);
    if (m_model.ruleDraft) {
      body->requestScrollToOffset(m_rules.scroll());
      m_rules.addSection(*body, RuleSection::Conditions);
      m_rules.addSection(*body, RuleSection::Changes);
    } else {
      m_keybinds.addEditor(*body, std::min(310.F, w * .5F));
    }
    LayoutConstraints constraints;
    constraints.setExactWidth(w + 12);
    h = std::min(h, content.measure(renderer, constraints).height + 128);
    dialog.setSize(dialog.width(), h);
    body->setSize(w + 12, h - 128);
    m_pickerResults = place(dialog, std::move(body), 20, 58);
    place(dialog, dividerLine(w), 22, h - 64);
    place(dialog, std::move(footer), 22, h - 54);
  }

  void SettingsWindow::addOptionPicker(Box& dialog, Renderer& renderer) {
    const float w = dialog.width() - 32;
    auto filter = row(Style::spaceSm);
    filter->setSize(w, Style::controlHeight);
    auto refresh = [this] {
      m_pickerResultsDirty = true;
      m_surface.requestLayout();
    };
    auto search = ui::input({
        .out = &m_pickerSearch,
        .value = m_pickerQuery,
        .placeholder = i18n::tr(
            browsingZones()             ? "settings.time.search"
                : browsingStartupApps() ? "settings.startup.search"
                : browsingTypes()       ? "settings.apps.search"
                : activeRulePicker()    ? "settings.window.search"
                                        : "settings.keybinds.search-actions"
        ),
        .controlHeight = Style::controlHeight,
        .clearButtonEnabled = true,
        .flexGrow = 1,
        .onChange =
            [this, refresh](const auto& query) {
              m_pickerQuery = query;
              if (auto* zones = std::get_if<ZonePicker>(&m_modal)) {
                zones->limit = ZonePicker::batchSize;
              }
              if (auto* types = std::get_if<apps::TypePicker>(&m_modal)) {
                types->limit = apps::TypePicker::batchSize;
              }
              if (auto* apps = std::get_if<startup::Picker>(&m_modal)) {
                apps->limit = startup::Picker::batchSize;
              }
              refresh();
            },
        .onSubmit =
            [this](const auto&) {
              if (browsingZones()) {
                const auto matches = timedate::matches(m_time.zones(), m_pickerQuery);
                if (matches.size() == 1) {
                  m_time.chooseZone(matches.front());
                }
                return;
              }
              if (const auto* picker = std::get_if<startup::Picker>(&m_modal)) {
                const auto matches = picker->matches(m_pickerQuery);
                if (matches.size() == 1) {
                  saveStartupCommand({.text = matches.front()->command});
                }
                return;
              }
              if (const auto* picker = std::get_if<apps::TypePicker>(&m_modal)) {
                const auto matches = picker->matches(m_pickerQuery);
                if (!matches.empty()) {
                  const auto& type = *matches.front();
                  beginAppPicker({}, type.id, StringList{type.id});
                }
                return;
              }
              if (const auto rulePicker = activeRulePicker()) {
                const auto options = m_rules.options(*rulePicker, m_pickerQuery, m_rules.category());
                if (!options.empty()) {
                  const auto exact = std::ranges::find(
                      options, StringUtils::normalizeForSearch(m_pickerQuery),
                      [](const Setting* field) { return StringUtils::normalizeForSearch(field->title()); }
                  );
                  m_rules.returnFromPicker(exact == options.end() ? options.front() : *exact);
                }
                return;
              }
              auto matches = matchingActions(m_pickerQuery, m_keybinds.actionCategory());
              if (!matches.empty()) {
                m_keybinds.returnFromPicker(matches.front());
              }
            },
    });
    search->setSubmitOnEnter(true);
    filter->addChild(std::move(search));
    if (activeRulePicker() == RuleSection::Changes) {
      StringList groups{""}, names{i18n::tr("settings.rules.all-groups")};
      for (const auto* field : m_rules.options(RuleSection::Changes)) {
        if (groups.back() != field->group) {
          groups.push_back(field->group);
          names.push_back(i18n::tr("settings.navigation.groups." + field->group));
        }
      }
      if (groups.size() > 2) {
        filter->addChild(
            ui::select({
                .options = std::move(names),
                .selectedIndex =
                    static_cast<std::size_t>(std::ranges::find(groups, m_rules.category()) - groups.begin()),
                .controlHeight = Style::controlHeight,
                .width = 210,
                .height = Style::controlHeight,
                .onSelectionChanged = [this, groups, refresh](std::size_t i, std::string_view) {
                  m_rules.setCategory(groups.at(i));
                  refresh();
                },
            })
        );
      }
    } else if (browsingActions()) {
      StringList groups{"All"};
      for (const auto& action : actions()) {
        if (!std::ranges::contains(groups, action.group)) {
          groups.push_back(action.group);
        }
      }
      filter->addChild(
          ui::select({
              .options = optionLabels(groups),
              .selectedIndex = static_cast<std::size_t>(
                  std::distance(groups.begin(), std::ranges::find(groups, m_keybinds.actionCategory()))
              ),
              .controlHeight = Style::controlHeight,
              .width = 180,
              .height = Style::controlHeight,
              .onSelectionChanged = [this, groups, refresh](std::size_t i, std::string_view) {
                m_keybinds.setActionCategory(groups.at(i));
                refresh();
              },
          })
      );
    }
    place(dialog, std::move(filter), 16, 62);

    auto results = ui::scrollView({
        .scrollbarVisible = true,
        .width = w,
        .height = dialog.height() - 121,
        .configure = [this](ScrollView& view) {
          view.setReserveScrollbarGutter(true);
          view.content()->setAlign(FlexAlign::Stretch);
          view.content()->setPadding(2);
          view.content()->setGap(browsingActions() ? 16 : 0);
        },
    });
    m_pickerResults = place(dialog, std::move(results), 16, 110);
    refreshOptionResults();
    if (activeRulePicker()) {
      LayoutConstraints constraints;
      constraints.setExactWidth(m_pickerResults->contentViewportWidth(true));
      const auto contentHeight = m_pickerResults->content()->measure(renderer, constraints).height;
      const auto height = std::min(m_pickerResults->height(), contentHeight + 2 * m_pickerResults->viewportPaddingV());
      m_pickerResults->setSize(w, height);
      dialog.setSize(dialog.width(), height + 121);
    }
  }

  void SettingsWindow::refreshOptionResults() {
    m_pickerResultsDirty = false;
    auto& list = *m_pickerResults->content();
    while (!list.children().empty()) {
      list.removeChild(list.children().back().get());
    }
    auto option = [&](std::string_view title, std::string_view subtitle, std::function<void()> choose,
                      std::string_view tooltip = {}, const apps::Application* app = nullptr) {
      auto content = ui::column(
          {.align = FlexAlign::Stretch,
           .gap = Style::spaceXs,
           .padding = Style::spaceSm,
           .styleRadius = Style::radiusMd}
      );
      auto label = text(
          title, Style::fontSizeBody, ColorRole::OnSurface,
          subtitle.empty() ? FontWeight::Medium : FontWeight::SemiBold, 0
      );
      auto* name = label.get();
      content->addChild(std::move(label));
      Label* detail = nullptr;
      if (!subtitle.empty()) {
        auto sub = text(subtitle, Style::fontSizeCaption);
        detail = sub.get();
        content->addChild(std::move(sub));
      }
      if (app) {
        auto line = row(Style::spaceSm);
        line->setPadding(0, Style::spaceSm);
        line->setStyleRadius(Style::radiusMd);
        line->addChild(appIcon(*app, 28));
        content->setFlexGrow(1);
        line->addChild(std::move(content));
        content = std::move(line);
      }
      auto item = ui::actionItem(
          std::move(content), std::move(choose), {.style = {}, .parts = {{name}, {detail, ColorRole::OnSurfaceVariant}}}
      );
      if (!tooltip.empty()) {
        item->setTooltip(std::string(tooltip));
      }
      return item;
    };
    float scroll = 0;
    auto batch = [&]<class Picker>(Picker* picker, const auto& matches, auto add) {
      if (picker->limit > Picker::batchSize) {
        scroll = m_pickerResults->scrollOffset();
      }
      for (std::size_t i = 0; i < std::min(picker->limit, matches.size()); ++i) {
        add(matches[i]);
      }
      if (picker->limit < matches.size()) {
        list.addChild(button(
            i18n::tr("settings.search.more"), "chevron-down",
            [this, picker] {
              picker->limit += Picker::batchSize;
              m_pickerResultsDirty = true;
              m_surface.requestLayout();
            },
            ButtonVariant::Outline
        ));
      }
    };
    if (auto* zones = std::get_if<ZonePicker>(&m_modal)) {
      batch(zones, timedate::matches(m_time.zones(), m_pickerQuery), [&](const std::string& zone) {
        auto local = timedate::now(zone);
        const auto detail = local ? local->time + "  ·  " + local->offset : std::string{};
        list.addChild(option(timedate::zoneName(zone), detail, [this, zone] { m_time.chooseZone(zone); }));
      });
    } else if (auto* apps = std::get_if<startup::Picker>(&m_modal)) {
      batch(apps, apps->matches(m_pickerQuery), [&](const startup::Choice* choice) {
        const auto& app = choice->app;
        list.addChild(option(
            app.name, app.id, [this, command = choice->command] { saveStartupCommand({.text = command}); },
            choice->command, &app
        ));
      });
    } else if (auto* picker = std::get_if<apps::TypePicker>(&m_modal)) {
      batch(picker, picker->matches(m_pickerQuery), [&](const auto* type) {
        const auto handler = apps::displayName(apps::current(StringList{type->id}));
        const auto detail = type->description.empty() ? handler : type->description + " · " + handler;
        list.addChild(option(type->id, detail, [this, type] { beginAppPicker({}, type->id, StringList{type->id}); }));
      });
    } else if (const auto rulePicker = activeRulePicker()) {
      const auto options = m_rules.options(*rulePicker, m_pickerQuery, m_rules.category());
      const bool grouped = !options.empty() && options.front()->group != options.back()->group;
      std::string_view category;
      for (const auto* field : options) {
        if (grouped && category != field->group) {
          auto heading = column(0);
          heading->setPadding(category.empty() ? 0 : 14, 10, 4, 10);
          heading->addChild(sectionTitle(i18n::tr("settings.navigation.groups." + field->group)));
          list.addChild(std::move(heading));
          category = field->group;
        }
        list.addChild(option(field->title(), field->description(), [this, field] { m_rules.returnFromPicker(field); }));
      }
    } else {
      Flex* group = nullptr;
      std::string_view category;
      for (const auto* action : matchingActions(m_pickerQuery, m_keybinds.actionCategory())) {
        if (!group || category != action->group) {
          category = action->group;
          group = &optionGroup(list, m_keybinds.actionCategory() == "All" ? optionLabel(category) : "");
        }
        group->addChild(
            option(action->title(), {}, [this, action] { m_keybinds.returnFromPicker(action); }, action->name)
        );
      }
    }
    if (list.children().empty()) {
      list.addChild(text(
          i18n::tr(browsingActions() ? "settings.keybinds.no-actions" : "settings.search.empty"), Style::fontSizeBody,
          ColorRole::OnSurfaceVariant
      ));
    }
    m_pickerResults->requestScrollToOffset(scroll);
  }

  void SettingsWindow::applyPath(const Setting& field, const std::string& path) {
    if ((field.usesDesktop() && !controlEnabled(field)) || !m_model.set(field, path)) {
      return;
    }
    if (field.usesDesktop()) {
      commitSetting(field);
    }
    requestBody(true);
  }

  std::unique_ptr<Node> SettingsWindow::pathControl(const Setting& field, float width, bool active) {
    auto controls = row(Style::spaceSm);
    controls->addChild(
        ui::input({
            .value = std::get<std::string>(m_model.get(field)),
            .placeholder = field.path == PathKind::Directory ? i18n::tr("settings.picker.folder-path")
                                                             : i18n::tr("settings.picker.file-path"),
            .font = TextFont{.size = Style::fontSizeCaption},
            .enabled = active,
            .width = width - Style::controlHeight - Style::spaceSm,
            .height = Style::controlHeight,
            .onSubmit =
                [this, &field](const std::string& path) {
                  if (std::get<std::string>(m_model.get(field)) != path) {
                    applyPath(field, path);
                  }
                },
            .submitOnFocusLoss = true,
            .configure =
                [&field](Input& control) {
                  control.inputArea()->setTabFocusKey(field.id);
                  control.setSubmitOnEnter(true);
                },
        })
    );
    auto browse = button("", "folder", [this, &field] { openFilePicker(field); }, ButtonVariant::Outline);
    browse->setTooltip(i18n::tr("settings.picker.browse"));
    browse->setEnabled(active);
    controls->addChild(std::move(browse));
    return controls;
  }

  void SettingsWindow::openFilePicker(const Setting& field, std::function<void(const std::string&)> choose) {
    m_dropdown.closeSelectDropdown();
    m_dispatcher.setFocus(nullptr);
    fs::path path = std::get<std::string>(m_model.get(field));
    if (field.path != PathKind::Directory) {
      path = path.parent_path();
    }
    std::error_code ec;
    if (!path.is_absolute()
        || !fs::is_directory(path, ec)
        || access(path.c_str(), R_OK | X_OK) != 0
        || (!field.avoidDir.empty() && path == field.avoidDir)) {
      const auto pictures = FileUtils::defaultPicturesDirectory();
      path = field.path == PathKind::Image && fs::is_directory(pictures, ec) ? pictures : fs::path(g_get_home_dir());
    }
    FileChooser::Options options{
        .title = field.title(), .startDirectory = std::move(path), .directory = field.path == PathKind::Directory
    };
    if (field.path == PathKind::Image) {
      options.extensions = {".png", ".jpg", ".jpeg", ".webp", ".jxl", ".bmp", ".gif", ".svg", ".tga"};
    } else if (field.path == PathKind::Palette) {
      options.extensions = {".json"};
    }
    m_fileChooser.open(
        std::move(options),
        [this, &field, widget = m_model.selectedWidget(),
         choose = std::move(choose)](const FileChooser::Result& result) {
          if (field.storage == Storage::Widget && widget != m_model.selectedWidget()) {
            return;
          }
          if (result.status == FileChooser::Status::Selected) {
            if (choose) {
              choose(result.path.string());
            } else {
              applyPath(field, result.path.string());
            }
          } else if (result.status == FileChooser::Status::Failed) {
            feedback(i18n::tr("settings.picker.open-error"), Notice::Error);
          }
        }
    );
  }
} // namespace pollen
