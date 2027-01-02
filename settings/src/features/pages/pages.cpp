#include "features/pages/pages.h"

#include "app/config_sync.h"
#include "app/toast.h"
#include "dialogs/dialogs.h"
#include "features/apps/app_picker.h"
#include "features/bluetooth/bluetooth_page.h"
#include "features/calendar/accounts.h"
#include "features/displays/display_controller.h"
#include "features/keybinds/keybinds_editor.h"
#include "features/network/network_page.h"
#include "features/pages/collections.h"
#include "features/pages/preview.h"
#include "features/rules/rules_editor.h"
#include "features/scratchpads/scratchpad_controls.h"
#include "features/sound/sound_page.h"
#include "features/time/time_section.h"
#include "features/users/users_page.h"
#include "features/widgets/widgets_editor.h"
#include "ipc/lock.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/control_center.h"
#include "ui/action_overlay.h"
#include "ui/controls/image.h"
#include "ui/option_section.h"
#include "ui/setting_controls.h"
#include "ui/ui_parts.h"

#include <algorithm>
#include <array>
#include <chrono>

namespace pollen {
  using namespace parts;

  namespace {
    // Names what a page's reset covers: not user accounts, the system clock or other bars.
    std::string resetName(const Page& page, const Model& model) {
      return page.view == PageView::Profile      ? i18n::tr("settings.users.desktop")
          : page.extra == PageExtra::SystemClock ? i18n::tr("settings.time.reset")
          : page.extra == PageExtra::BarManager  ? model.surfaceProfile().name
                                                 : page.title();
    }
  } // namespace

  Pages::Pages(PageHost page, PagesHost host)
      : m_page(std::move(page)), m_host(host), m_layouts(m_page, m_host.controls), m_panels(m_page, m_host.controls) {}

  void Pages::build(Flex& content, bool refreshed) {
    const auto& location = m_page.navigation.location();
    m_plugins.setSourcesVisible(
        location.page == "plugin-sources" && m_page.navigation.query().empty() && !m_host.appPicker.isOpen()
    );
    m_plugins.setVisible(
        location.domain == page("plugins").domain
        && location.page.empty()
        && m_page.navigation.query().empty()
        && !m_host.appPicker.isOpen()
    );
    if (!m_page.navigation.query().empty()) {
      results(content);
    } else if (m_host.appPicker.isOpen()) {
      m_host.appPicker.build(content);
    } else if (m_page.navigation.location().page.empty()) {
      domainHub(content);
    } else {
      detail(content, refreshed);
      if (location.page == location.domain) {
        for (const auto& p : pages()) {
          if (p.domain == location.domain && p.id != location.page && p.inlineSection()) {
            addInlineSection(content, p);
          }
        }
      }
    }
  }

  void Pages::forget() {
    m_layouts.forget();
    m_panels.forget();
    m_host.sound.forget();
    m_resetButtons.clear();
  }

  void Pages::updateActions() {
    for (const auto& [page, reset] : m_resetButtons) {
      const bool can = page->view != PageView::Keybinds ? m_page.config.canReset(*page)
          : m_host.keybinds.desktop                     ? m_page.config.canEditDesktop()
              && std::ranges::any_of(settings(),
                                     [&](const Setting& field) {
                                       return field.page == page->id && m_page.model.changed(field);
                                     })
                                    : m_page.config.umbriel().writable() && m_page.model.keybinds.changed();
      reset->setVisible(can);
    }
  }

  std::unique_ptr<Node> Pages::wallpaperRow() {
    constexpr float kWidth = 96, kHeight = 54;
    auto thumbnail = box(ColorRole::SurfaceContainerHigh, kWidth, kHeight, Style::radiusMd);
    const auto& path = m_page.config.desktop().wallpaper();
    if (Color color; path.starts_with("color:") && tryParseHexColor(path.substr(6), color)) {
      thumbnail->setFill(color);
    } else {
      // Stays visible while the image loads or when it can't be read.
      constexpr float kGlyph = 24;
      place(
          *thumbnail, icon("photo", kGlyph, ColorRole::OnSurfaceVariant), (kWidth - kGlyph) / 2, (kHeight - kGlyph) / 2
      );
      if (!path.empty()) {
        auto image = ui::image({.fit = ImageFit::Cover, .width = kWidth, .height = kHeight});
        image->setStyleRadius(Style::radiusMd);
        image->setAsyncReadyCallback([this] { m_page.requestLayout(); });
        // Twice the width keeps ultrawide images sharp once cropped to the thumbnail.
        image->setSourceFile(
            m_page.renderer(), path,
            {.targetSize = static_cast<int>(kWidth * 2), .mipmap = true, .symbolicColor = std::nullopt}
        );
        place(*thumbnail, std::move(image), 0, 0);
      }
    }
    auto line = row();
    line->setPadding(Style::spaceMd);
    line->addChild(std::move(thumbnail));
    line->addChild(ui::spacer());
    auto choose = button(
        i18n::tr("settings.picker.wallpaper"), "photo",
        [this] {
          constexpr std::array args{desktop::ipc::cmd::wallpaperPanel};
          if (!desktop::ipc::command(
                  desktop::ipc::socketPath(), desktop::ipc::cmd::panelOpen, args, {},
                  std::chrono::steady_clock::now() + std::chrono::seconds(2)
              )) {
            m_page.toast.show(i18n::tr("settings.picker.open-error"), Notice::Error);
          }
        },
        ButtonVariant::Outline
    );
    choose->inputArea()->setTabFocusKey("choose-wallpaper");
    choose->setEnabled(m_page.config.canEditDesktop());
    line->addChild(std::move(choose));
    return line;
  }

  std::unique_ptr<Node> Pages::sharedAppearanceRow() {
    auto shared = linkRow({}, i18n::tr("settings.navigation.edit-shared-appearance"), [this] {
      m_page.navigate({"bars-panels", "shared-appearance"}, {});
    });
    shared->setTabFocusKey("edit-shared-appearance");
    return shared;
  }

  void Pages::resetPage(const Page& current, std::string_view target) {
    const auto done = i18n::tr("settings.window.reset-done", "name", resetName(current, m_page.model));
    if (current.view == PageView::Keybinds && m_host.keybinds.desktop) {
      for (const auto& field : settings()) {
        if (field.page == current.id && m_page.model.changed(field)) {
          m_page.model.resetField(field);
        }
      }
      if (m_page.config.save(ConfigSync::Backend::Desktop)) {
        m_page.toast.show(done, Notice::Success);
      }
      m_page.requestBody(true);
      return;
    }
    SettingsState::Edits removed;
    if (current.inlineSection()) {
      removed = m_page.model.state.overrides();
    }
    if (!m_page.model.resetPage(current.id, target, m_page.config.umbriel().writable())) {
      openScratchpadPrompt(
          m_page.dialogs,
          {i18n::tr("settings.scratchpads.reset"),
           i18n::tr("settings.window.reset", "name", resetName(current, m_page.model)),
           m_page.model.scratchpadTargets(collectionKind(current.id) == CollectionKind::Scratchpads),
           [this, &current](std::string_view name) { resetPage(current, name); }}
      );
      return;
    }
    if (current.extra == PageExtra::DisplayMap) {
      m_page.requestBody(true);
      return;
    }
    const bool ok = m_page.config.commitPage(current);
    if (!ok) {
      return;
    }
    if (!current.inlineSection()) {
      m_page.toast.show(done, Notice::Success);
      return;
    }
    std::erase_if(removed, [this](const auto& item) {
      return m_page.model.state.find(item.first)->overrideValue == item.second;
    });
    m_page.toast.show(done, Notice::Success, [this, &current, removed = std::move(removed)] {
      m_page.model.restoreOverrides(removed);
      m_page.config.commitPage(current);
    });
  }

  std::unique_ptr<Button> Pages::resetButton(const Page& p) {
    auto reset = parts::resetButton(resetName(p, m_page.model), "reset-" + p.id, [this, &p] { resetPage(p); });
    m_resetButtons.emplace_back(&p, reset.get());
    return reset;
  }

  void Pages::addPageCard(Flex& parent, const Page& p, float w) {
    auto tile = box(ColorRole::SurfaceContainerLow, w, 94, Style::radiusLg);
    // A centered row keeps one- and two-line summaries vertically balanced.
    auto line = row(Style::spaceMd);
    line->setSize(w, 94);
    line->setPadding(0, Style::spaceLg);
    auto mark = box(ColorRole::PrimaryContainer, 40, 40, Style::radiusLg);
    place(*mark, icon(p.icon, Style::fontSizeHeader * 1.1F), 9, 9);
    line->addChild(std::move(mark));
    auto copy = column(Style::spaceXs);
    copy->setFlexGrow(1);
    auto title = text(p.title(), Style::fontSizeTitle, ColorRole::OnSurface, FontWeight::SemiBold);
    title->setMaxWidth(w - 114);
    auto desc = text(p.summary(), Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 2);
    desc->setMaxWidth(w - 114);
    auto chevron = icon("chevron-right", Style::fontSizeTitle);
    ActionOverlayOptions options{
        .style = kCardStyle,
        .parts = {
            {title.get()}, {desc.get(), ColorRole::OnSurfaceVariant}, {chevron.get(), ColorRole::OnSurfaceVariant}
        }
    };
    copy->addChild(std::move(title));
    copy->addChild(std::move(desc));
    line->addChild(std::move(copy));
    line->addChild(std::move(chevron));
    place(*tile, std::move(line), 0, 0);
    addActionOverlay(*tile, [this, loc = Location{p.domain, p.id}] { m_page.navigate(loc, {}); }, std::move(options));
    parent.addChild(std::move(tile));
  }

  void Pages::domainHub(Flex& content) {
    const auto& d = domain(m_page.navigation.location().domain);
    content.addChild(categoryBanner(m_page.renderer(), d, m_page.layout.width - 2));
    if (m_page.config.umbriel().writable()
        && m_page.config.umbriel().hasRuntimeOverrides()
        && std::ranges::any_of(pages(), [&](const Page& p) {
             return p.domain == d.id && p.inlineSection() && p.umbrielFields() != UmbrielFields::None;
           })) {
      content.addChild(infoBox(i18n::tr("settings.window.runtime-overrides")));
    }
    std::vector<const Page*> tiles;
    const auto addTiles = [&] {
      if (tiles.empty()) {
        return;
      }
      const std::size_t columns = m_page.layout.width >= 705 ? 2 : 1;
      auto grid = column(Style::spaceMd);
      for (std::size_t start = 0; start < tiles.size(); start += columns) {
        const auto count = std::min(columns, tiles.size() - start);
        auto band = row(Style::spaceMd);
        for (std::size_t i = start; i < start + count; ++i) {
          addPageCard(*band, *tiles[i], count == 2 ? (m_page.layout.width - 14) / 2 : m_page.layout.width - 2);
        }
        grid->addChild(std::move(band));
      }
      content.addChild(std::move(grid));
      tiles.clear();
    };
    for (const auto& p : pages()) {
      if (p.domain != d.id) {
        continue;
      }
      if (!p.inlineSection()) {
        tiles.push_back(&p);
        continue;
      }
      addTiles();
      addInlineSection(content, p);
    }
    addTiles();
  }

  void Pages::addInlineSection(Flex& content, const Page& p) {
    if (p.extra == PageExtra::Plugins) {
      m_plugins.build(content);
      return;
    }
    std::vector<const Setting*> fields;
    for (const auto& s : settings()) {
      if (s.page == p.id && s.listed) {
        fields.push_back(&s);
      }
    }
    addOptions(content, p, fields);
  }

  std::unique_ptr<Button> Pages::editModeButton(std::string_view target) {
    auto edit = button(
        i18n::tr("settings.widgets.edit-desktop"), "pencil",
        [this, target] {
          const std::array args{target};
          if (!desktop::ipc::command(
                  desktop::ipc::socketPath(), desktop::ipc::cmd::desktopWidgetsEditOpen,
                  std::span(args).first(target.empty() ? 0 : 1), {},
                  std::chrono::steady_clock::now() + std::chrono::seconds(2)
              )) {
            m_page.toast.show(i18n::tr("settings.widgets.edit-desktop-error"), Notice::Error);
          }
        },
        ButtonVariant::Outline
    );
    edit->inputArea()->setTabFocusKey(target.empty() ? "edit-desktop-widgets" : "edit-control-center");
    edit->setEnabled(m_page.config.canEditDesktop());
    return edit;
  }

  void Pages::addOptions(Flex& content, const Page& p, const std::vector<const Setting*>& fields) {
    const bool bars = p.extra == PageExtra::BarManager;
    const bool unavailable = !m_page.config.umbriel().writable() && p.umbrielFields() == UmbrielFields::All;
    std::vector<const Setting*> slots, essentials, rest;
    for (const auto* field : fields) {
      if (field->id != m_page.navigation.highlight() && !m_page.model.isVisible(*field)) {
        continue;
      }
      if (bars && field->control == Control::List) {
        slots.push_back(field);
      } else if (field->essential) {
        essentials.push_back(field);
      } else if (!unavailable) {
        rest.push_back(field);
      }
    }
    if (!slots.empty()) {
      m_host.controls.addSections(content, slots);
    }
    const bool network = p.extra == PageExtra::Network;
    if (essentials.empty() && rest.empty() && p.extra != PageExtra::LayoutPicker && !network) {
      return;
    }
    auto heading = row(Style::spaceSm);
    heading->setMinHeight(Style::controlHeightSm);
    if (m_page.navigation.sectionTarget() == &p) {
      m_page.layout.highlight = heading.get();
    }
    heading->addChild(sectionTitle(bars ? i18n::tr("settings.widgets.bar-options") : p.title()));
    if (!bars && !unavailable && !network) {
      heading->addChild(resetButton(p));
    }
    heading->addChild(ui::spacer());
    auto summary = column(0);
    if (p.extra == PageExtra::LayoutPicker) {
      auto picker = column(0);
      picker->setPadding(Style::spaceMd);
      m_layouts.add(*picker, m_page.layout.width - 2 * (Style::spaceMd + kSectionInset));
      summary->addChild(std::move(picker));
      std::ranges::stable_partition(rest, [](const Setting* field) {
        return std::ranges::contains(field->visibleWhen, "layout.mode", &Condition::key);
      });
    }
    std::function<void(Flex&)> more;
    if (network) {
      summary->addChild(fieldRow(i18n::tr("settings.network.profiles"), p.summary()));
      more = [this](Flex& body) { m_host.network.addList(body); };
    } else if (p.extra == PageExtra::Bluetooth && m_host.bluetooth.addPreferences(*summary)) {
      more = [this](Flex& body) {
        // Without a header to unfold, the list needs its own title.
        m_host.bluetooth.addPaired(
            body, alwaysExpanded(m_page.model) ? i18n::tr("settings.bluetooth.paired") : std::string{}
        );
      };
    } else if (!rest.empty()) {
      more = [this, rest = std::move(rest)](Flex& body) mutable {
        std::ranges::stable_partition(rest, [](const Setting* field) { return !field->placeholder(); });
        m_host.controls.addSections(body, rest, true);
      };
    }
    if (p.id == "wallpaper") {
      summary->addChild(wallpaperRow());
    }
    m_host.controls.addSettingRows(*summary, essentials);
    if (p.extra == PageExtra::DesktopWidgets) {
      auto actions = row();
      actions->setPadding(0, Style::spaceMd, Style::spaceMd, Style::spaceMd);
      actions->setJustify(FlexJustify::End);
      actions->addChild(editModeButton());
      summary->addChild(std::move(actions));
    }
    if (bars) {
      summary->addChild(sharedAppearanceRow());
    }
    addOptionSection(content, m_page, p, std::move(heading), std::move(summary), std::move(more));
  }

  void Pages::results(Flex& content) {
    auto hits = search(m_page.navigation.query(), m_page.model.keybinds.items(), m_page.config.umbriel().writable());
    content.addChild(pageHeading(
        "", i18n::tr("settings.search.title"),
        i18n::trp("settings.search.matches", static_cast<long>(hits.size()), "query", m_page.navigation.query())
    ));
    if (hits.empty()) {
      auto no = card(Style::spaceLg * 1.5F);
      no->addChild(
          text(i18n::tr("settings.search.empty"), Style::fontSizeHeader, ColorRole::OnSurface, FontWeight::SemiBold)
      );
      no->addChild(text(
          i18n::tr("settings.search.hint"), Style::fontSizeBody, ColorRole::OnSurfaceVariant, FontWeight::Normal, 3
      ));
      content.addChild(std::move(no));
      return;
    }
    auto list = card(Style::spaceXs, 0);
    // Keep broad queries responsive while the user is still typing.
    const std::size_t count = std::min(hits.size(), 24 * m_page.navigation.searchBatches());
    for (std::size_t i = 0; i < count; ++i) {
      const auto& hit = hits[i];
      const auto& p = page(hit.pageId);
      const Setting* s = hit.settingId.empty() ? nullptr : &setting(hit.settingId);
      const auto title = s ? s->title() : hit.keybindQuery.empty() ? p.title() : actionLabel(hit.keybindQuery);
      const auto caption = p.id == p.domain ? p.summary()
                                            : domain(p.domain).title()
              + " / "
              + p.title()
              + (s ? " / " + i18n::tr("settings.navigation.groups." + s->group) : "");
      auto glyph = icon(p.icon, Style::fontSizeHeader);
      auto name = text(title, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold, 0);
      auto detail = text(caption, Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
      auto chevron = icon("chevron-right", Style::fontSizeTitle);
      ActionOverlayOptions options{
          .style = {.restFill = colorSpecFromRole(ColorRole::SurfaceContainerLow)},
          .parts = {
              {glyph.get(), ColorRole::Primary},
              {name.get()},
              {detail.get(), ColorRole::OnSurfaceVariant},
              {chevron.get(), ColorRole::OnSurfaceVariant}
          }
      };
      auto line = ui::row(
          {.align = FlexAlign::Center,
           .gap = Style::spaceMd,
           .paddingV = Style::spaceSm,
           .paddingH = Style::spaceMd,
           .styleRadius = Style::radiusMd,
           .minHeight = 58},
          std::move(glyph),
          ui::column(
              {.align = FlexAlign::Stretch, .gap = Style::spaceXs, .flexGrow = 1}, std::move(name), std::move(detail)
          ),
          std::move(chevron)
      );
      list->addChild(
          ui::actionItem(
              std::move(line),
              [this, loc = Location{p.domain, p.id}, id = hit.settingId, query = hit.keybindQuery] {
                m_host.keybinds.setFilter(query, id);
                m_page.navigate(loc, id);
              },
              std::move(options)
          )
      );
    }
    content.addChild(std::move(list));
    if (count < hits.size()) {
      content.addChild(button(
          i18n::tr("settings.search.more"), "chevron-down",
          [this] {
            m_page.navigation.showMoreResults();
            m_page.requestBody(true);
          },
          ButtonVariant::Outline
      ));
    }
  }

  void Pages::detail(Flex& content, bool refreshed) {
    const auto& p = page(m_page.navigation.location().page);
    const auto fields = p.umbrielFields();
    const bool unavailable = !m_page.config.umbriel().writable() && fields != UmbrielFields::None;
    const bool explanationOnly = unavailable && fields == UmbrielFields::All;
    if (p.view == PageView::Keybinds && unavailable) {
      m_host.keybinds.desktop = true;
    }
    if (p.id == p.domain) {
      content.addChild(categoryBanner(m_page.renderer(), domain(p.domain), m_page.layout.width - 2));
    } else {
      const bool resettable = !explanationOnly && p.extra != PageExtra::DefaultApps && p.extra != PageExtra::Login;
      const auto summary = explanationOnly ? std::string{}
          : p.view == PageView::Keybinds
          ? i18n::tr(m_host.keybinds.desktop ? "settings.keybinds.desktop-hint" : "settings.keybinds.global-hint")
          : p.summary();
      content.addChild(pageHeading({}, p.title(), summary, resettable ? resetButton(p) : nullptr));
    }
    if (explanationOnly) {
      return;
    }
    if (p.id == desktop::ipc::control_center::panel) {
      auto actions = row();
      actions->setJustify(FlexJustify::End);
      actions->addChild(editModeButton(desktop::ipc::control_center::panel));
      content.addChild(std::move(actions));
    }
    if (p.view == PageView::Keybinds && !unavailable) {
      content.addChild(
          ui::segmented(
              {.options =
                   std::vector<ui::SegmentedOption>{
                       {.label = i18n::tr("settings.keybinds.global")}, {.label = i18n::tr("settings.keybinds.desktop")}
                   },
               .selectedIndex = m_host.keybinds.desktop ? 1U : 0U,
               .fontSize = Style::fontSizeBody,
               .compact = true,
               .equalSegmentWidths = true,
               .height = Style::controlHeight,
               .onChange =
                   [this](std::size_t index) {
                     m_host.keybinds.desktop = index == 1;
                     m_page.navigation.clearHighlight();
                     m_page.requestBody(false);
                   },
               .configure = [](Segmented& control) { control.focusArea()->setTabFocusKey("shortcut-scope"); }}
          )
      );
    }
    if (fields != UmbrielFields::None
        && (p.view != PageView::Keybinds || !m_host.keybinds.desktop)
        && m_page.config.umbriel().hasRuntimeOverrides()
        && m_page.config.umbriel().writable()) {
      content.addChild(infoBox(i18n::tr("settings.window.runtime-overrides")));
    }
    switch (p.view) {
    case PageView::Profile:
      m_host.controls.markHighlight(m_host.users.addList(content, m_page.renderer()), setting("shell.avatar_path"));
      return;
    case PageView::Rules:
      m_host.rules.addList(content, m_page.navigation.location().page);
      return;
    case PageView::Keybinds:
      m_host.keybinds.addList(content, m_page, m_host.controls);
      return;
    case PageView::Settings:
      break;
    }
    switch (p.extra) {
    case PageExtra::Login:
      m_login.build(content, refreshed, m_host.controls.settingRow(setting(lock::outputSetting)));
      return;
    case PageExtra::DisplayMap: {
      if (m_page.model.monitors().empty()) {
        content.addChild(infoBox(i18n::tr("settings.displays.empty")));
        return;
      }
      auto& rows = m_host.display.addDisplays(
          content, m_page.layout.width, !unavailable && !m_page.model.displayPreviewing() ? resetButton(p) : nullptr
      );
      m_host.controls.markHighlight(rows, setting("output.enabled"));
      break;
    }
    case PageExtra::WorkspaceOutput:
      content.addChild(workspaceOutputs(m_page.model, m_page.layout.width, [this] {
        m_page.navigation.clearHighlight();
        m_page.requestBody(true);
      }));
      break;
    case PageExtra::Sound:
      m_host.sound.addControls(content, m_host.controls.settingRow(setting("audio.enable_overdrive")));
      break;
    case PageExtra::SystemClock:
      m_host.time.addControls(content);
      break;
    case PageExtra::CalendarAccounts:
      if (!refreshed && !m_page.dialogs.isOpen()) {
        m_host.calendar.refresh();
      }
      m_host.calendar.addList(content);
      break;
    case PageExtra::BarManager:
      m_host.widgets.addSurfaceManagement(content, m_page.layout.width);
      break;
    case PageExtra::Panels:
      m_panels.add(content);
      content.addChild(sharedAppearanceRow());
      break;
    default:
      break;
    }
    if (auto group = m_page.model.collections.find(p.id); group != m_page.model.collections.end()) {
      auto& collection = group->second;
      m_host.collections.addPicker(content, collection);
      if (collection.entries.empty()) {
        return;
      }
      // A scratchpad needs a name before its other settings apply.
      if (collection.kind == CollectionKind::Scratchpads
          && !collection.entries[collection.selected].fields.contains(collection.labelKey)) {
        m_host.controls.addSections(content, {&setting(collection.labelKey)});
        return;
      }
    }
    const bool surface = p.extra == PageExtra::BarManager;
    std::vector<const Setting*> fieldsToShow;
    for (const auto& field : settings()) {
      if (field.page != p.id || !field.listed || field.id == "output.enabled" || field.id == "plugins.source") {
        continue;
      }
      const bool workspaceOutput = p.extra == PageExtra::WorkspaceOutput && field.storage == Storage::Output;
      if (workspaceOutput && m_page.model.monitors().empty()) {
        continue;
      }
      if (field.id == m_page.navigation.highlight()) {
        fieldsToShow.push_back(&field);
        continue;
      }
      if ((surface || workspaceOutput || field.ruleCondition) && !m_host.controls.controlEnabled(field)) {
        continue;
      }
      fieldsToShow.push_back(&field);
    }
    if (surface) {
      addOptions(content, p, fieldsToShow);
      return;
    }
    std::ranges::stable_partition(fieldsToShow, [](const Setting* field) { return !field->placeholder(); });
    m_host.controls.addSections(content, fieldsToShow, false, p.extra == PageExtra::Sound ? resetButton(p) : nullptr);
    if (p.id == "plugin-sources") {
      m_plugins.buildSources(content);
    }
  }
} // namespace pollen
