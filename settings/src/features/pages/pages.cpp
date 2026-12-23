#include "features/pages/pages.h"

#include "app/config_sync.h"
#include "app/toast.h"
#include "dialogs/dialogs.h"
#include "features/apps/app_picker.h"
#include "features/calendar/accounts.h"
#include "features/displays/display_controller.h"
#include "features/keybinds/keybinds_editor.h"
#include "features/network/network_page.h"
#include "features/pages/collections.h"
#include "features/pages/preview.h"
#include "features/rules/rules_editor.h"
#include "features/scratchpads/scratchpad_controls.h"
#include "features/time/time_section.h"
#include "features/users/users_page.h"
#include "features/widgets/widgets_editor.h"
#include "pollen-desktop-ipc/calendar.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/commands.h"
#include "ui/action_overlay.h"
#include "ui/controls/collapsible.h"
#include "ui/controls/image.h"
#include "ui/controls/toggle.h"
#include "ui/setting_controls.h"
#include "ui/ui_parts.h"

#include <algorithm>
#include <array>
#include <chrono>

namespace pollen {
  using namespace parts;

  Pages::Pages(PageHost page, PagesHost host)
      : m_page(std::move(page)), m_host(host), m_layouts(m_page, m_host.controls) {}

  void Pages::build(Flex& content, bool refreshed) {
    if (!m_page.navigation.query().empty()) {
      results(content);
    } else if (m_host.appPicker.isOpen()) {
      m_host.appPicker.build(content);
    } else if (m_page.navigation.location().page.empty()) {
      domainHub(content);
    } else {
      detail(content, refreshed);
    }
  }

  void Pages::forget() {
    m_discoverable = nullptr;
    m_layouts.forget();
    m_resetButtons.clear();
  }

  void Pages::updateActions() {
    for (const auto& [page, reset] : m_resetButtons) {
      const bool can = m_page.config.canReset(*page);
      reset->setEnabled(can);
      // In a heading the button also tells that something in the section has changed.
      reset->setVisible(can || !page->inlineSection());
    }
  }

  void Pages::refreshDiscoverability() {
    if (m_discoverable && m_page.navigation.isExpanded("bluetooth")) {
      syncDiscoverability();
    }
  }

  void Pages::syncDiscoverability(std::optional<bool> enabled) {
    auto reply = desktop::ipc::bluetoothDiscoverable(
        desktop::ipc::socketPath(), std::chrono::steady_clock::now() + std::chrono::milliseconds(150), enabled
    );
    m_discoverable->setEnabled(reply.has_value());
    if (!enabled || !reply) {
      m_discoverable->setCheckedImmediate(reply && reply->get<bool>());
    }
    if (enabled && !reply) {
      m_page.toast.show(i18n::tr("settings.bluetooth.error"), Notice::Error);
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
    auto choose = linkRow(std::move(thumbnail), i18n::tr("settings.picker.wallpaper"), [this] {
      constexpr std::array args{desktop::ipc::cmd::wallpaperPanel};
      if (!desktop::ipc::command(
              desktop::ipc::socketPath(), desktop::ipc::cmd::panelOpen, args, {},
              std::chrono::steady_clock::now() + std::chrono::seconds(2)
          )) {
        m_page.toast.show(i18n::tr("settings.picker.open-error"), Notice::Error);
      }
    });
    choose->setTabFocusKey("choose-wallpaper");
    if (!m_page.config.canEditDesktop()) {
      choose->setEnabled(false);
      choose->setOpacity(Style::disabledAlpha);
    }
    return choose;
  }

  void Pages::resetPage(const Page& current, std::string_view target) {
    SettingsState::Edits removed;
    if (current.inlineSection()) {
      removed = m_page.model.state.overrides();
    }
    if (!m_page.model.resetPage(current.id, target, m_page.config.umbriel().writable())) {
      openScratchpadPrompt(
          m_page.dialogs,
          {i18n::tr("settings.scratchpads.reset"), i18n::tr("settings.window.reset-page"),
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
      m_page.toast.show(i18n::tr("settings.window.reset-done"), Notice::Success);
      return;
    }
    std::erase_if(removed, [this](const auto& item) {
      return m_page.model.state.find(item.first)->overrideValue == item.second;
    });
    m_page.toast.show(
        i18n::tr("settings.window.section-reset", "name", current.title()), Notice::Success,
        [this, &current, removed = std::move(removed)] {
          m_page.model.restoreOverrides(removed);
          m_page.config.commitPage(current);
        }
    );
  }

  std::unique_ptr<Button> Pages::resetButton(const Page& p) {
    const bool section = p.inlineSection();
    auto reset = button(
        section ? std::string{}
                : i18n::tr(
                      p.view == PageView::Profile             ? "settings.users.reset"
                          : p.extra == PageExtra::SystemClock ? "settings.time.reset"
                                                              : "settings.window.reset-page"
                  ),
        "refresh", [this, &p] { resetPage(p); }, ButtonVariant::Ghost, Style::controlHeightSm
    );
    if (section) {
      reset->setTooltip(i18n::tr("settings.window.reset-section", "name", p.title()));
    }
    reset->inputArea()->setTabFocusKey("reset-" + p.id);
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
      std::vector<const Setting*> fields;
      for (const auto& s : settings()) {
        if (s.page == p.id && s.listed) {
          fields.push_back(&s);
        }
      }
      addOptions(content, p, fields);
    }
    addTiles();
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
    const bool expandable = !rest.empty() || p.extra == PageExtra::Bluetooth;
    if (essentials.empty() && !expandable && p.extra != PageExtra::LayoutPicker) {
      return;
    }
    auto heading = row(Style::spaceSm);
    heading->setMinHeight(Style::controlHeightSm);
    if (m_page.navigation.sectionTarget() == &p) {
      m_page.layout.highlight = heading.get();
    }
    auto title = sectionTitle(bars ? i18n::tr("settings.widgets.bar-options") : p.title());
    title->setFlexGrow(1);
    heading->addChild(std::move(title));
    if (!bars && !unavailable) {
      // Keeps reset in one column and clear of the chevron, also where nothing expands.
      const float clearance = Style::spaceMd + (expandable ? 0 : Style::controlHeightSm + Style::spaceXs);
      heading->setPadding(0, clearance, 0, 0);
      heading->addChild(resetButton(p));
    }
    // The section's one card spans the common settings and the ones that unfold below them.
    constexpr float kInset = 3;
    auto summary = column(0);
    summary->setPadding(Style::spaceSm + kInset, kInset, kInset, kInset);
    if (p.extra == PageExtra::LayoutPicker) {
      auto picker = column(0);
      picker->setPadding(Style::spaceMd);
      m_layouts.add(*picker, m_page.layout.width - 2 * (Style::spaceMd + kInset));
      summary->addChild(std::move(picker));
      std::ranges::stable_partition(rest, [](const Setting* field) {
        return std::ranges::contains(field->visibleWhen, "layout.mode", &Condition::key);
      });
    }
    if (p.id == "wallpaper") {
      summary->addChild(wallpaperRow());
    }
    if (p.id == desktop::ipc::calendar::page) {
      auto accounts = linkRow({}, i18n::tr("settings.calendar.accounts"), [this] {
        m_page.navigate({"online-accounts", "online-accounts"}, {});
      });
      accounts->setTabFocusKey("calendar-accounts");
      summary->addChild(std::move(accounts));
    }
    m_host.controls.addSettingRows(*summary, essentials);

    auto section = std::make_unique<Collapsible>();
    section->setFlushHeader();
    section->setHeader(std::move(heading));
    section->setSurface(card(0, 0), Style::spaceSm);
    section->setSummary(std::move(summary));
    if (!expandable) {
      content.addChild(std::move(section));
      return;
    }
    section->headerInput()->setTabFocusKey("more-" + p.id);
    auto body = column(0);
    body->setPadding(0, kInset, kInset, kInset);
    auto populate = [this, &p, body = body.get(), rest = std::move(rest)] mutable {
      if (body->children().empty()) {
        if (p.extra == PageExtra::Bluetooth) {
          auto line = row(Style::spaceMd);
          line->setPadding(Style::spaceMd);
          line->addChild(copyBlock(
              i18n::tr("settings.bluetooth.visible"), i18n::tr("settings.bluetooth.hint"), Style::fontSizeBody
          ));
          line->addChild(
              ui::toggle({
                  .out = &m_discoverable,
                  .onChange = [this](bool enabled) { syncDiscoverability(enabled); },
                  .configure = [](Toggle& toggle) { toggle.setTabFocusKey("bluetooth.discoverable"); },
              })
          );
          subgroup(*body, {}).addChild(std::move(line));
        }
        std::ranges::stable_partition(rest, [](const Setting* field) { return !field->placeholder(); });
        m_host.controls.addSections(*body, rest, true);
      }
      if (p.extra == PageExtra::Bluetooth) {
        syncDiscoverability();
      }
    };
    section->setBody(std::move(body));
    if (m_page.navigation.isExpanded(p.id)) {
      populate();
      section->setExpandedImmediate(true);
    }
    section->setOnToggle([this, &p, populate = std::move(populate)](bool open) mutable {
      if (open) {
        m_page.navigation.setExpanded(p.id, true);
        populate();
      } else {
        m_page.navigation.setExpanded(p.id, false);
      }
    });
    content.addChild(std::move(section));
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
    const float w = std::max(0.F, m_page.layout.width - 12);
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
      auto line = box(ColorRole::SurfaceContainerLow, w, 58, Style::radiusMd);
      auto* glyph = place(*line, icon(p.icon, Style::fontSizeHeader), 12, 19);
      auto label = text(title, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold);
      label->setMaxWidth(std::max(0.F, w - 76));
      auto* name = place(*line, std::move(label), 44, 10);
      auto sub = text(caption, Style::fontSizeCaption);
      sub->setMaxWidth(std::max(0.F, w - 76));
      auto* detail = place(*line, std::move(sub), 44, 31);
      auto* chevron = place(*line, icon("chevron-right", Style::fontSizeTitle), w - 28, 21);
      addActionOverlay(
          *line,
          [this, loc = Location{p.domain, p.id}, id = hit.settingId, query = hit.keybindQuery] {
            m_host.keybinds.setFilter(query);
            m_page.navigate(loc, id);
          },
          {.style = {.restFill = colorSpecFromRole(ColorRole::SurfaceContainerLow)},
           .parts = {
               {glyph, ColorRole::Primary},
               {name},
               {detail, ColorRole::OnSurfaceVariant},
               {chevron, ColorRole::OnSurfaceVariant}
           }}
      );
      list->addChild(std::move(line));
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
    if (p.id == p.domain) {
      content.addChild(categoryBanner(m_page.renderer(), domain(p.domain), m_page.layout.width - 2));
    } else {
      const bool resettable = !explanationOnly
          && (p.extra != PageExtra::DisplayMap || !m_page.model.displayPreviewing())
          && p.extra != PageExtra::DefaultApps
          && p.view != PageView::Network;
      content.addChild(pageHeading(
          {}, p.title(), explanationOnly ? std::string{} : p.summary(), resettable ? resetButton(p) : nullptr
      ));
    }
    if (explanationOnly) {
      return;
    }
    if (fields != UmbrielFields::None
        && m_page.config.umbriel().hasRuntimeOverrides()
        && m_page.config.umbriel().writable()) {
      content.addChild(infoBox(i18n::tr("settings.window.runtime-overrides")));
    }
    switch (p.view) {
    case PageView::Network:
      m_host.network.addList(content);
      return;
    case PageView::Profile:
      m_host.controls.markHighlight(m_host.users.addList(content, m_page.renderer()), setting("shell.avatar_path"));
      optionGroup(content, i18n::tr("settings.users.desktop"))
          .addChild(m_host.controls.settingRow(setting("shell.circular_avatar")));
      return;
    case PageView::Rules:
      m_host.rules.addList(content, m_page.navigation.location().page);
      return;
    case PageView::Keybinds:
      m_host.keybinds.addList(content, m_page.layout.width);
      return;
    case PageView::Settings:
      break;
    }
    switch (p.extra) {
    case PageExtra::DisplayMap: {
      if (m_page.model.monitors().empty()) {
        content.addChild(infoBox(i18n::tr("settings.displays.empty")));
        return;
      }
      auto& rows = m_host.display.addDisplays(content, m_page.layout.width);
      m_host.controls.markHighlight(rows, setting("output.enabled"));
      break;
    }
    case PageExtra::WorkspaceOutput:
      content.addChild(workspaceOutputs(m_page.model, m_page.layout.width, [this] {
        m_page.navigation.clearHighlight();
        m_page.requestBody(true);
      }));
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
    if (surface || p.id == "panels") {
      auto shared = linkRow({}, i18n::tr("settings.navigation.edit-shared-appearance"), [this] {
        m_page.navigate({"bars-panels", "shared-appearance"}, {});
      });
      shared->setTabFocusKey("edit-shared-appearance");
      content.addChild(std::move(shared));
    }
    std::vector<const Setting*> fieldsToShow;
    for (const auto& field : settings()) {
      if (field.page != p.id || !field.listed || field.id == "output.enabled") {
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
    m_host.controls.addSections(content, fieldsToShow);
  }
} // namespace pollen
