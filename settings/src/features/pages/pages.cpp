#include "app/settings_window.h"
#include "features/pages/preview.h"
#include "i18n/i18n.h"
#include "icons/icon_resolver.h"
#include "pollen-desktop-ipc/calendar.h"
#include "pollen-desktop-ipc/commands.h"
#include "render/render_context.h"
#include "ui/action_overlay.h"
#include "ui/controls/collapsible.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/select.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <glib.h>
#include <ranges>

namespace pollen {
  using namespace parts;

  void SettingsWindow::syncDiscoverability(std::optional<bool> enabled) {
    auto reply = desktop::ipc::bluetoothDiscoverable(
        desktop::ipc::socketPath(), std::chrono::steady_clock::now() + std::chrono::milliseconds(150), enabled
    );
    m_discoverable->setEnabled(reply.has_value());
    if (!enabled || !reply) {
      m_discoverable->setCheckedImmediate(reply && reply->get<bool>());
    }
    if (enabled && !reply) {
      feedback(i18n::tr("settings.bluetooth.error"), Notice::Error);
    }
  }

  std::unique_ptr<Node> SettingsWindow::wallpaperRow() {
    constexpr float kWidth = 96, kHeight = 54;
    auto thumbnail = box(ColorRole::SurfaceContainerHigh, kWidth, kHeight, Style::radiusMd);
    const auto& path = m_desktop.wallpaper();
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
        image->setAsyncReadyCallback([this] { m_surface.requestLayout(); });
        // Twice the width keeps ultrawide images sharp once cropped to the thumbnail.
        image->setSourceFile(
            m_surface.renderTarget().renderer(), path,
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
        feedback(i18n::tr("settings.picker.open-error"), Notice::Error);
      }
    });
    choose->setTabFocusKey("choose-wallpaper");
    if (!canEditDesktop()) {
      choose->setEnabled(false);
      choose->setOpacity(Style::disabledAlpha);
    }
    return choose;
  }

  std::unique_ptr<Button> SettingsWindow::resetButton(const Page& p) {
    const bool section = p.inlineSection();
    auto reset = button(
        section ? std::string{}
                : i18n::tr(p.extra == PageExtra::SystemClock ? "settings.time.reset" : "settings.window.reset-page"),
        "refresh", [this, &p] { resetPage(p); }, ButtonVariant::Ghost, Style::controlHeightSm
    );
    if (section) {
      reset->setTooltip(i18n::tr("settings.window.reset-section", "name", p.title()));
    }
    reset->inputArea()->setTabFocusKey("reset-" + p.id);
    m_resetButtons.emplace_back(&p, reset.get());
    return reset;
  }

  void
  SettingsWindow::addTitle(Flex& content, std::string_view eyebrow, std::string_view title, std::string_view subtitle) {
    auto heading = column(Style::spaceSm);
    if (!eyebrow.empty()) {
      heading->addChild(text(eyebrow, Style::fontSizeMini, ColorRole::Primary, FontWeight::SemiBold));
    }
    auto titleRow = row(Style::spaceMd);
    auto titleLabel = text(title, Style::fontSizeHeader * 1.45F, ColorRole::OnSurface, FontWeight::SemiBold, 0);
    titleLabel->setFlexGrow(1);
    titleRow->addChild(std::move(titleLabel));
    if (!m_location.page.empty()
        && (page(m_location.page).extra != PageExtra::DisplayMap || !m_model.displayPreviewing())
        && (m_umbriel.writable() || page(m_location.page).umbrielFields() != UmbrielFields::All)
        && m_query.empty()
        && page(m_location.page).extra != PageExtra::DefaultApps
        && page(m_location.page).view != PageView::Network
        && !m_appPicker) {
      titleRow->addChild(resetButton(page(m_location.page)));
    }
    heading->addChild(std::move(titleRow));
    if (!subtitle.empty()) {
      heading->addChild(text(subtitle, Style::fontSizeBody, ColorRole::OnSurfaceVariant, FontWeight::Normal, 3));
    }
    content.addChild(std::move(heading));
  }

  namespace {
    std::string displayName(const Model& model) {
      auto name = selected(model, "profile.display_name");
      return StringUtils::isBlank(name) ? i18n::tr("settings.profile.fallback-name") : name;
    }

    std::string initials(const Model& model) {
      const auto name = displayName(model);
      std::string letters;
      for (const auto& word : StringUtils::splitWhitespace(name)) {
        const auto first = g_utf8_get_char(word.c_str());
        if (!g_unichar_isalnum(first)) {
          continue;
        }
        letters += StringUtils::utf32ToUtf8(g_unichar_toupper(first));
        if (g_utf8_strlen(letters.c_str(), -1) == 2) {
          break;
        }
      }
      return letters.empty() ? "P" : letters;
    }
  } // namespace

  std::unique_ptr<Box> SettingsWindow::avatar(float size, std::string_view portrait) {
    const auto radius = enabled(m_model, "shell.circular_avatar") ? size / 2 : size * .2F;
    auto frame = ui::box({
        .fill = colorSpecFromRole(ColorRole::PrimaryContainer),
        .border = colorSpecFromRole(ColorRole::Primary),
        .radius = radius,
        .width = size,
        .height = size,
    });
    const auto path = selected(m_model, "shell.avatar_path");
    if (portrait == "Photo" && !path.empty() && path != m_failedPhoto) {
      auto image = ui::image({.fit = ImageFit::Cover, .radius = radius, .width = size, .height = size});
      auto* ptr = image.get();
      image->setAsyncReadyCallback([this, ptr] {
        if (ptr->loadState() == ImageLoadState::Failed) {
          m_failedPhoto = selected(m_model, "shell.avatar_path");
          m_chromeDirty = true;
          feedback(i18n::tr("settings.profile.load-failed"), Notice::Error);
        }
        m_surface.requestLayout();
      });
      image->setSourceFile(
          m_surface.renderTarget().renderer(), path,
          {.targetSize = static_cast<int>(size), .centerSquareCrop = true, .symbolicColor = std::nullopt}
      );
      if (image->loadState() != ImageLoadState::Failed) {
        frame->addChild(std::move(image));
        return frame;
      }
    }
    if (portrait == "Initials" || (portrait == "Photo" && !path.empty())) {
      auto& renderer = m_surface.renderTarget().renderer();
      const auto letters = initials(m_model);
      const TextFont font{.size = size * .35F, .weight = FontWeight::SemiBold};
      const auto metrics = renderer.measureText(letters, font);
      auto name = text(letters, font.size, ColorRole::Primary, font.weight);
      name->setBaselineMode(LabelBaselineMode::InkCentered);
      name->measure(renderer);
      const float x = (size - metrics.inkLeft - metrics.inkRight) * .5F;
      const float y = (size - name->height()) * .5F;
      place(*frame, std::move(name), x, y);
    } else {
      auto glyph = icon(
          portrait == "Mountains"    ? "mountain"
              : portrait == "Moon"   ? "moon-stars"
              : portrait == "Cat"    ? "cat"
              : portrait == "Pollen" ? "flower"
                                     : "photo",
          size * .55F
      );
      if (portrait == "Mountains" || portrait == "Moon" || portrait == "Cat") {
        const auto tint = rgbHex(portrait == "Mountains" ? 0x9acdae : portrait == "Moon" ? 0xb5b0ee : 0xf0ac9b);
        frame->setFill(tint);
        frame->clearBorder();
        glyph->setColor(readableTextColorForBackground(tint));
      }
      place(*frame, std::move(glyph), size * .225F, size * .225F);
    }
    return frame;
  }

  void SettingsWindow::addAccount(Flex& sidebar) {
    auto tile = ui::row({
        .align = FlexAlign::Center,
        .gap = Style::spaceMd,
        .padding = Style::spaceSm,
        .styleRadius = Style::radiusMd,
    });
    auto slot = ui::node({.out = &m_sidebarAvatar, .width = Style::controlHeight, .height = Style::controlHeight});
    slot->addChild(avatar(Style::controlHeight, selected(m_model, "profile.portrait")));
    tile->addChild(std::move(slot));
    auto copy = column(Style::spaceXs);
    copy->setFlexGrow(1);
    auto name = text(displayName(m_model), Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold);
    name->setEllipsize(TextEllipsize::End);
    m_sidebarName = name.get();
    auto edit = text(i18n::tr("settings.profile.edit"), Style::fontSizeCaption);
    edit->setEllipsize(TextEllipsize::End);
    auto chevron = icon("chevron-right", Style::fontSizeBody);
    ActionOverlayOptions options{
        .chosen = isProfilePage(m_location.page),
        .style = {.restFill = colorSpecFromRole(ColorRole::Surface)},
        .parts = {
            {m_sidebarName}, {edit.get(), ColorRole::OnSurfaceVariant}, {chevron.get(), ColorRole::OnSurfaceVariant}
        }
    };
    copy->addChild(std::move(name));
    copy->addChild(std::move(edit));
    tile->addChild(std::move(copy));
    tile->addChild(std::move(chevron));
    sidebar.addChild(
        ui::actionItem(std::move(tile), [this] { navigate({"personal", "profile"}); }, std::move(options))
    );
  }

  void SettingsWindow::updateIdentity() {
    for (auto* label : {m_sidebarName, m_profileName}) {
      if (label) {
        label->setText(displayName(m_model));
      }
    }
    for (auto* slot : {m_sidebarAvatar, m_profileAvatar, m_initialsAvatar}) {
      if (!slot) {
        continue;
      }
      while (!slot->children().empty()) {
        slot->removeChild(slot->children().back().get());
      }
      slot->addChild(
          avatar(slot->width(), slot == m_initialsAvatar ? "Initials" : selected(m_model, "profile.portrait"))
      );
    }
    m_surface.requestLayout();
  }

  void SettingsWindow::addProfile(Flex& content) {
    auto panel = card(3, 0);
    auto identity = row(Style::spaceLg);
    identity->setPadding(Style::spaceMd);
    auto slot = ui::node({.width = 74, .height = 74});
    m_profileAvatar = slot.get();
    slot->addChild(avatar(74, selected(m_model, "profile.portrait")));
    identity->addChild(std::move(slot));
    auto details = column(Style::spaceXs);
    details->setFlexGrow(1);
    auto name = text(displayName(m_model), Style::fontSizeHeader * 1.2F, ColorRole::OnSurface, FontWeight::SemiBold);
    name->setMaxWidth(m_contentWidth - 160);
    m_profileName = name.get();
    details->addChild(std::move(name));
    details->addChild(text(i18n::tr("settings.profile.session"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
    identity->addChild(std::move(details));
    panel->addChild(std::move(identity));
    panel->addChild(settingRow(setting("profile.display_name")));
    content.addChild(std::move(panel));

    const auto& portrait = setting("profile.portrait");
    auto picture = column(Style::spaceSm);
    picture->addChild(sectionTitle(i18n::tr("settings.profile.picture")));
    auto choices = card(3, 0);
    if (m_highlight == portrait.id) {
      m_highlightNode = choices.get();
    }
    auto options = row(Style::spaceSm);
    options->setPadding(Style::spaceMd);
    options->setWrap(true);
    for (const auto& item : portrait.choices) {
      const bool active = item == selected(m_model, portrait.id);
      auto tile = box(ColorRole::Surface, 83, 91, Style::radiusLg);
      auto portraitSlot = ui::node({.width = 46, .height = 46});
      if (item == "Initials") {
        m_initialsAvatar = portraitSlot.get();
      }
      portraitSlot->addChild(avatar(46, item));
      place(*tile, std::move(portraitSlot), 18.5F, 10);
      auto caption = text(optionLabel(item), Style::fontSizeCaption);
      caption->setMinWidth(83);
      caption->setTextAlign(TextAlign::Center);
      auto* label = place(*tile, std::move(caption), 0, 65);
      addActionOverlay(
          *tile,
          [this, item] {
            if (item == "Photo" && selected(m_model, "shell.avatar_path").empty()) {
              openFilePicker(setting("shell.avatar_path"));
            } else {
              change(setting("profile.portrait"), item);
            }
          },
          {.chosen = active, .style = kCardStyle, .parts = {{label}}}
      );
      options->addChild(std::move(tile));
    }
    choices->addChild(std::move(options));
    if (selected(m_model, portrait.id) == "Photo" || m_highlight == "shell.avatar_path") {
      choices->addChild(settingRow(setting("shell.avatar_path")));
    }
    choices->addChild(settingRow(setting("shell.circular_avatar")));
    picture->addChild(std::move(choices));
    content.addChild(std::move(picture));
  }

  void SettingsWindow::addPageCard(Flex& parent, const Page& p, float w) {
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
    addActionOverlay(*tile, [this, loc = Location{p.domain, p.id}] { navigate(loc); }, std::move(options));
    parent.addChild(std::move(tile));
  }

  void SettingsWindow::resolveSection(Location& loc, std::string_view highlight) {
    m_sectionTarget = nullptr;
    const auto* p = findPage(loc.page);
    if (!p) {
      return;
    }
    const auto* field = highlight.empty() ? nullptr : &setting(highlight);
    if (p->inlineSection()) {
      m_sectionTarget = p;
      loc.page.clear();
      if (!field || !field->essential) {
        m_expandedSections.insert(p->id);
      }
    } else if (p->extra == PageExtra::BarManager && field && !field->essential && field->control != Control::List) {
      m_expandedSections.insert(p->id);
    }
  }

  void SettingsWindow::domainHub(Flex& content) {
    const auto& d = domain(m_location.domain);
    content.addChild(categoryBanner(m_surface.renderTarget().renderer(), d, m_contentWidth - 2));
    if (m_umbriel.writable() && m_umbriel.hasRuntimeOverrides() && std::ranges::any_of(pages(), [&](const Page& p) {
          return p.domain == d.id && p.inlineSection() && p.umbrielFields() != UmbrielFields::None;
        })) {
      content.addChild(infoBox(i18n::tr("settings.window.runtime-overrides")));
    }
    std::vector<const Page*> tiles;
    const auto addTiles = [&] {
      if (tiles.empty()) {
        return;
      }
      const std::size_t columns = m_contentWidth >= 705 ? 2 : 1;
      auto grid = column(Style::spaceMd);
      for (std::size_t start = 0; start < tiles.size(); start += columns) {
        const auto count = std::min(columns, tiles.size() - start);
        auto band = row(Style::spaceMd);
        for (std::size_t i = start; i < start + count; ++i) {
          addPageCard(*band, *tiles[i], count == 2 ? (m_contentWidth - 14) / 2 : m_contentWidth - 2);
        }
        grid->addChild(std::move(band));
      }
      content.addChild(std::move(grid));
      tiles.clear();
    };
    for (const auto& p : pages()) {
      // The account tile in the sidebar opens the profile.
      if (p.domain != d.id || p.view == PageView::Profile) {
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

  void SettingsWindow::addOptions(Flex& content, const Page& p, const std::vector<const Setting*>& fields) {
    const bool bars = p.extra == PageExtra::BarManager;
    const bool unavailable = !m_umbriel.writable() && p.umbrielFields() == UmbrielFields::All;
    std::vector<const Setting*> slots, essentials, rest;
    for (const auto* field : fields) {
      if (field->id != m_highlight && !m_model.isVisible(*field)) {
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
      addSections(content, slots);
    }
    const bool expandable = !rest.empty() || p.extra == PageExtra::Bluetooth;
    if (essentials.empty() && !expandable && p.extra != PageExtra::LayoutPicker) {
      return;
    }
    auto heading = row(Style::spaceSm);
    heading->setMinHeight(Style::controlHeightSm);
    if (m_sectionTarget == &p) {
      m_highlightNode = heading.get();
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
      addLayoutPicker(*picker, m_contentWidth - 2 * (Style::spaceMd + kInset));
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
        navigate({"online-accounts", "online-accounts"});
      });
      accounts->setTabFocusKey("calendar-accounts");
      summary->addChild(std::move(accounts));
    }
    addSettingRows(*summary, essentials);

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
        addSections(*body, rest, true);
      }
      if (p.extra == PageExtra::Bluetooth) {
        syncDiscoverability();
      }
    };
    section->setBody(std::move(body));
    if (m_expandedSections.contains(p.id)) {
      populate();
      section->setExpandedImmediate(true);
    }
    section->setOnToggle([this, &p, populate = std::move(populate)](bool open) mutable {
      if (open) {
        m_expandedSections.insert(p.id);
        populate();
      } else {
        m_expandedSections.erase(p.id);
      }
    });
    content.addChild(std::move(section));
  }

  void SettingsWindow::addEntryActions(Flex& line, Collection& collection, std::size_t index) {
    if (page(m_location.page).view != PageView::Rules
        || collection.canMove(index, -1)
        || collection.canMove(index, 1)) {
      for (int delta : {-1, 1}) {
        auto move = button(
            "", delta < 0 ? "arrow-up" : "arrow-down",
            [this, &collection, index, delta] {
              collection.selected = index;
              if (collection.move(delta)) {
                syncConfig(Backend::Umbriel, Operation::Save);
                requestBody(true);
              }
            },
            ButtonVariant::Ghost, Style::controlHeightSm
        );
        move->setEnabled(collection.canMove(index, delta));
        move->setTooltip(
            delta < 0 ? i18n::tr("settings.collections.move-up") : i18n::tr("settings.collections.move-down")
        );
        line.addChild(std::move(move));
      }
    }
    auto del = button(
        "", "trash",
        [this, &collection, index] {
          collection.selected = index;
          removeEntry(collection);
        },
        ButtonVariant::Ghost, Style::controlHeightSm
    );
    del->setTooltip(i18n::tr("settings.collections.remove"));
    line.addChild(std::move(del));
  }

  void SettingsWindow::addCollection(Flex& content, Collection& collection) {
    auto panel = card(Style::cardPadding, Style::spaceSm);
    auto line = row(Style::spaceSm);
    if (!collection.entries.empty()) {
      StringList labels;
      for (std::size_t i = 0; i < collection.entries.size(); ++i) {
        auto label = collection.label(i);
        if (!collection.changed()) {
          label += " · " + i18n::tr("settings.controls.inherited");
        }
        labels.push_back(std::move(label));
      }
      line->addChild(
          ui::select({
              .options = std::move(labels),
              .selectedIndex = collection.selected,
              .width = std::min(330.F, m_contentWidth - 300),
              .height = Style::controlHeight,
              .onSelectionChanged = [this, &collection](std::size_t index, std::string_view) {
                collection.selected = index;
                m_listPicker.clear();
                requestBody(true);
              },
          })
      );
      addEntryActions(*line, collection, collection.selected);
    } else {
      line->addChild(text(
          i18n::tr(
              collectionKind(m_location.page) == CollectionKind::Scratchpads ? "settings.scratchpads.implicit"
                                                                             : "settings.collections.empty"
          ),
          Style::fontSizeBody, ColorRole::OnSurfaceVariant
      ));
    }
    line->addChild(ui::spacer());
    line->addChild(addButton(i18n::tr(collection.addKey), [this, &collection] {
      collection.add();
      m_listPicker.clear();
      m_highlight.clear();
      requestBody(true);
    }));
    panel->addChild(std::move(line));
    if (collection.kind == CollectionKind::Scratchpads && collection.names().empty()) {
      panel->addChild(text(
          i18n::tr("settings.scratchpads.first"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant,
          FontWeight::Normal, 0
      ));
    }
    content.addChild(std::move(panel));
  }

  void SettingsWindow::results(Flex& content) {
    auto hits = search(m_query, m_model.keybinds.items(), m_umbriel.writable());
    addTitle(
        content, "", i18n::tr("settings.search.title"),
        i18n::trp("settings.search.matches", static_cast<long>(hits.size()), "query", m_query)
    );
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
    const std::size_t count = std::min(hits.size(), 24 * m_searchBatches);
    const float w = std::max(0.F, m_contentWidth - 12);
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
            m_keybinds.setFilter(query);
            navigate(loc, id);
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
            ++m_searchBatches;
            requestBody(true);
          },
          ButtonVariant::Outline
      ));
    }
  }

  void SettingsWindow::detail(Flex& content) {
    const auto& p = page(m_location.page);
    const auto fields = p.umbrielFields();
    const bool unavailable = !m_umbriel.writable() && fields != UmbrielFields::None;
    const bool explanationOnly = unavailable && fields == UmbrielFields::All;
    if (p.id == p.domain) {
      content.addChild(categoryBanner(m_surface.renderTarget().renderer(), domain(p.domain), m_contentWidth - 2));
    } else {
      addTitle(content, "", p.title(), explanationOnly ? "" : p.summary());
    }
    if (explanationOnly) {
      return;
    }
    if (fields != UmbrielFields::None && m_umbriel.hasRuntimeOverrides() && m_umbriel.writable()) {
      content.addChild(infoBox(i18n::tr("settings.window.runtime-overrides")));
    }
    switch (p.view) {
    case PageView::Network:
      m_network.addList(content);
      return;
    case PageView::Profile:
      addProfile(content);
      return;
    case PageView::Rules:
      m_rules.addList(content, m_location.page);
      return;
    case PageView::Keybinds:
      m_keybinds.addList(content, m_contentWidth);
      return;
    case PageView::Settings:
      break;
    }
    switch (p.extra) {
    case PageExtra::DisplayMap: {
      if (m_model.monitors().empty()) {
        content.addChild(infoBox(i18n::tr("settings.displays.empty")));
        return;
      }
      auto& rows = m_display.addDisplays(content, m_contentWidth);
      markHighlight(rows, setting("output.enabled"));
      break;
    }
    case PageExtra::WorkspaceOutput:
      content.addChild(workspaceOutputs(m_model, m_contentWidth, [this] {
        m_highlight.clear();
        requestBody(true);
      }));
      break;
    case PageExtra::SystemClock:
      m_time.addControls(content);
      break;
    case PageExtra::CalendarAccounts:
      if (!m_restoreFocus && !editingCalendar()) {
        m_calendar.refresh();
      }
      m_calendar.addList(content);
      break;
    case PageExtra::BarManager:
      m_widgets.addSurfaceManagement(content, m_contentWidth);
      break;
    default:
      break;
    }
    if (auto group = m_model.collections.find(p.id); group != m_model.collections.end()) {
      auto& collection = group->second;
      addCollection(content, collection);
      if (collection.entries.empty()) {
        return;
      }
      // A scratchpad needs a name before its other settings apply.
      if (collection.kind == CollectionKind::Scratchpads
          && !collection.entries[collection.selected].fields.contains(collection.labelKey)) {
        addSections(content, {&setting(collection.labelKey)});
        return;
      }
    }
    const bool surface = p.extra == PageExtra::BarManager;
    if (surface || p.id == "panels") {
      auto shared = linkRow({}, i18n::tr("settings.navigation.edit-shared-appearance"), [this] {
        navigate({"bars-panels", "shared-appearance"});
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
      if (workspaceOutput && m_model.monitors().empty()) {
        continue;
      }
      if (field.id == m_highlight) {
        fieldsToShow.push_back(&field);
        continue;
      }
      if ((surface || workspaceOutput || field.ruleCondition) && !controlEnabled(field)) {
        continue;
      }
      fieldsToShow.push_back(&field);
    }
    if (surface) {
      addOptions(content, p, fieldsToShow);
      return;
    }
    std::ranges::stable_partition(fieldsToShow, [](const Setting* field) { return !field->placeholder(); });
    addSections(content, fieldsToShow);
  }

  void SettingsWindow::addLayoutPicker(Flex& content, float width) {
    const auto& def = setting("layout.mode");
    if (!m_model.state.find(def.id)->supported) {
      content.addChild(settingRow(def));
      return;
    }
    auto section = column(Style::spaceSm);
    const auto current = selected(m_model, def.id);
    const auto layoutDescription = [](std::string_view mode) {
      return i18n::tr("settings.layout." + StringUtils::toLower(mode));
    };
    const std::size_t cols = m_contentWidth >= 760 ? 4 : 2;
    const float tileW = (width - static_cast<float>(cols - 1) * Style::spaceSm) / static_cast<float>(cols);
    for (std::size_t start = 0; start < def.choices.size(); start += cols) {
      auto band = row(Style::spaceSm);
      for (std::size_t i = start; i < std::min(start + cols, def.choices.size()); ++i) {
        const auto& mode = def.choices[i];
        const bool active = mode == current;
        auto tile = box(ColorRole::SurfaceContainerLow, tileW, 161, Style::radiusLg);
        auto slot = ui::box({.styleRadius = Style::radiusLg, .width = tileW - 20, .height = 89});
        slot->addChild(layoutPreview(m_model, mode, slot->width(), slot->height()));
        m_layoutPreviews.emplace_back(slot.get(), mode);
        place(*tile, std::move(slot), 10, 10);
        auto* label = place(
            *tile, text(optionLabel(mode), Style::fontSizeTitle, ColorRole::OnSurface, FontWeight::SemiBold), 11, 108
        );
        Glyph* check = nullptr;
        if (active) {
          check = place(*tile, icon("circle-check-filled", Style::fontSizeTitle * 1.125F), tileW - 28, 108);
        }
        auto desc =
            text(layoutDescription(mode), Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
        desc->setMaxWidth(tileW - 22);
        auto* detail = place(*tile, std::move(desc), 11, 132);
        ActionOverlayOptions options{
            .chosen = active,
            .style = kCardStyle,
            .parts = {{label}, {detail, ColorRole::OnSurfaceVariant}, {check, ColorRole::Primary}}
        };
        if (controlEnabled(def)) {
          addActionOverlay(
              *tile,
              [this, mode] {
                m_highlight.clear();
                change(setting("layout.mode"), mode);
              },
              std::move(options)
          );
        } else {
          applyItemState(*tile, {.chosen = active, .enabled = false}, options.parts, options.style);
          tile->setOpacity(Style::disabledAlpha);
        }
        band->addChild(std::move(tile));
      }
      section->addChild(std::move(band));
    }
    if (m_highlight == def.id) {
      m_highlightNode = section.get();
    }
    content.addChild(std::move(section));
  }

  std::unique_ptr<Node> SettingsWindow::appIcon(const apps::Application& app, float size) {
    IconResolver::setThemeName(selected(m_model, "shell.icon_theme"));
    static IconResolver resolver;
    const auto pixels = static_cast<int>(std::ceil(size * m_surface.effectiveBufferScale()));
    const auto resolved = resolver.resolveAppIcon({.appId = app.id, .desktopIcon = app.icon}, pixels);
    if (resolved.empty()) {
      return icon("apps", size, ColorRole::OnSurfaceVariant);
    }
    auto image = ui::image({.fit = ImageFit::Contain, .width = size, .height = size});
    image->setAsyncReadyCallback([this] { m_surface.requestLayout(); });
    image->setSourceAppIcon(m_surface.renderTarget().renderer(), resolved, pixels);
    return image;
  }

  void SettingsWindow::beginAppPicker(std::string key, std::string title, Association target) {
    if (browsingTypes()) {
      closePicker();
    }
    m_appPicker.emplace(std::move(key), std::move(title), std::move(target));
    m_highlight.clear();
    clearFeedback();
    m_chromeDirty = true;
    requestBody();
  }

  void SettingsWindow::cancelAppPicker() {
    m_highlight = m_appPicker->key;
    m_appPicker.reset();
    m_chromeDirty = true;
    requestBody();
  }

  void SettingsWindow::appPicker(Flex& content) {
    auto& picker = *m_appPicker;
    const auto* old = std::get_if<apps::Application>(&picker.previous);
    addTitle(
        content, i18n::tr("settings.apps.choose-one"), picker.title,
        picker.key.empty() ? "" : setting(picker.key).description()
    );
    if (!old || !std::ranges::contains(picker.choices, old->id, &apps::Application::id)) {
      content.addChild(text(
          i18n::tr("settings.apps.current-value", "name", apps::displayName(picker.previous)), Style::fontSizeBody,
          ColorRole::OnSurfaceVariant
      ));
    }
    if (picker.choices.empty()) {
      content.addChild(infoBox(i18n::tr("settings.apps.empty")));
    }
    for (const auto& app : picker.choices) {
      auto tile = row(Style::spaceMd);
      tile->setPadding(Style::spaceMd);
      tile->setStyleRadius(Style::radiusXl);
      tile->addChild(appIcon(app, 32));
      auto name = text(app.name, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold);
      name->setEllipsize(TextEllipsize::End);
      const bool chosen = app.id == picker.candidate;
      auto radio = icon(chosen ? "circle-check-filled" : "circle", Style::fontSizeHeader * 1.1F);
      ActionOverlayOptions options{
          .chosen = chosen, .style = kCardStyle, .parts = {{name.get()}, {radio.get(), ColorRole::OnSurfaceVariant}}
      };
      auto copy = column(Style::spaceXs);
      copy->setFlexGrow(1);
      copy->addChild(std::move(name));
      if (std::ranges::count(picker.choices, app.name, &apps::Application::name) > 1) {
        auto id = text(app.id, Style::fontSizeCaption, ColorRole::OnSurfaceVariant);
        id->setEllipsize(TextEllipsize::End);
        options.parts.push_back({id.get(), ColorRole::OnSurfaceVariant});
        copy->addChild(std::move(id));
      }
      tile->addChild(std::move(copy));
      if (old && old->id == app.id) {
        auto current = text(i18n::tr("settings.apps.current"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant);
        options.parts.push_back({current.get(), ColorRole::OnSurfaceVariant});
        tile->addChild(std::move(current));
      }
      tile->addChild(std::move(radio));
      auto item = ui::actionItem(
          std::move(tile),
          [this, id = app.id] {
            m_appPicker->candidate = id;
            requestBody(true);
          },
          std::move(options)
      );
      item->setTooltip(app.id);
      item->setTabFocusKey(app.id);
      content.addChild(std::move(item));
    }
    auto actions = row(Style::spaceSm);
    actions->addChild(ui::spacer());
    actions->addChild(button(
        i18n::tr("common.cancel"), "x", [this] { cancelAppPicker(); }, ButtonVariant::Outline, Style::controlHeight
    ));
    auto confirm = button(
        i18n::tr("settings.apps.set-default"), "check",
        [this] {
          auto& selection = *m_appPicker;
          if (auto result = apps::setDefault(selection.target, selection.candidate); !result) {
            const auto* key = result.error() == apps::Error::Unavailable ? "settings.apps.unavailable"
                : result.error() == apps::Error::NotApplied              ? "settings.apps.not-applied"
                                                                         : "settings.apps.failed";
            selection.refresh();
            requestBody(true);
            feedback(i18n::tr(key), Notice::Error);
            return;
          }
          const auto chosen = std::ranges::find(selection.choices, selection.candidate, &apps::Application::id);
          const auto name = chosen != selection.choices.end() ? chosen->name : selection.candidate;
          cancelAppPicker();
          feedback(i18n::tr("settings.apps.changed", "name", name), Notice::Success);
        },
        ButtonVariant::Primary, Style::controlHeight
    );
    confirm->setEnabled(!picker.candidate.empty() && (!old || picker.candidate != old->id));
    actions->addChild(std::move(confirm));
    content.addChild(std::move(actions));
  }
} // namespace pollen
