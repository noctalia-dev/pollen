#include "controls/ui_parts.h"
#include "core/input/key_symbols.h"
#include "i18n/i18n.h"
#include "render/render_context.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/select.h"
#include "util/string_utils.h"
#include "window/preview.h"
#include "window/settings_window.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <glib.h>
#include <linux/input-event-codes.h>
#include <ranges>

namespace pollen {
  using namespace parts;
  namespace {
    void actionOverlay(Box& card, const std::function<void()>& callback, bool selected = false, bool footer = false) {
      auto area = std::make_unique<InputArea>();
      area->setSize(card.width(), card.height());
      area->setFocusable(true);
      area->setTabStop(true);
      area->setAcceptedButtons(InputArea::buttonMask(BTN_LEFT));
      area->setCursorShape(4);
      auto* ptr = area.get();
      auto* bg = &card;
      auto visual = [ptr, bg, selected, footer] {
        const bool focused = ptr->focused() && InputDispatcher::keyboardModality();
        bg->setFill(colorSpecFromRole(selected ? ColorRole::PrimaryContainer : ColorRole::SurfaceContainerLow));
        if (footer && !focused) {
          bg->clearBorder();
          return;
        }
        bg->setBorder(
            itemStateBorder(selected, focused, ptr->hovered()), focused ? Style::focusRingWidth : Style::borderWidth
        );
      };
      area->setOnEnter([visual](const auto&) { visual(); });
      area->setOnLeave(visual);
      area->setOnFocusGain(visual);
      area->setOnFocusLoss(visual);
      area->setOnKeyboardModalityChange(visual);
      area->setOnClick([callback](const auto&) { callback(); });
      area->setOnKeyDown([callback](const auto& key) {
        if (key.pressed && KeySymbol::isEnterOrSpace(key.sym)) {
          callback();
        }
      });
      card.addChild(std::move(area));
      visual();
    }

  } // namespace
  void SettingsWindow::resetCurrentPage(std::string_view target) {
    const bool resetUmbriel = m_umbriel.writable() && page(m_location.page).umbrielFields() != UmbrielFields::None;
    if (!m_model.resetPage(m_location.page, target, m_umbriel.writable())) {
      chooseScratchpad(
          {i18n::tr("settings.scratchpads.reset"), i18n::tr("settings.window.reset-page"),
           m_model.scratchpadTargets(m_location.page == "scratchpads"),
           [this](std::string_view name) { resetCurrentPage(name); }}
      );
      return;
    }
    if (m_location.page == "appearance") {
      synchronizeTheme();
      changeFont();
    }
    if (m_location.page == "general") {
      synchronizeLanguage();
    }
    if (m_location.page == "profile") {
      m_chromeDirty = true;
    }
    if (m_location.page == "displays") {
      requestBody(true);
      return;
    }
    if (!resetUmbriel || syncUmbriel(UmbrielOperation::Save)) {
      feedback(i18n::tr("settings.window.reset-done"), Notice::Success);
    }
    requestBody(true);
  }

  void
  SettingsWindow::addTitle(Flex& content, std::string_view eyebrow, std::string_view title, std::string_view subtitle) {
    auto heading = column(7);
    if (!eyebrow.empty()) {
      heading->addChild(text(eyebrow, 11, ColorRole::Primary, FontWeight::SemiBold));
    }
    auto titleRow = row(12);
    auto titleLabel = text(title, 29, ColorRole::OnSurface, FontWeight::SemiBold, 0);
    titleLabel->setFlexGrow(1);
    titleRow->addChild(std::move(titleLabel));
    if (!m_location.page.empty()
        && (m_location.page != "displays" || !m_model.displayPreviewing())
        && (m_umbriel.writable() || page(m_location.page).umbrielFields() != UmbrielFields::All)
        && m_query.empty()
        && m_appPicker.empty()
        && m_widgetEditor.empty()) {
      auto reset = button(
          i18n::tr("settings.window.reset-page"), "refresh", [this] { resetCurrentPage(); }, ButtonVariant::Ghost, 34
      );
      reset->setEnabled(m_model.changedCount(m_location.page) > 0);
      m_resetButton = reset.get();
      titleRow->addChild(std::move(reset));
    }
    heading->addChild(std::move(titleRow));
    if (!subtitle.empty()) {
      heading->addChild(text(subtitle, 14, ColorRole::OnSurfaceVariant, FontWeight::Normal, 3));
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
      const auto fontSize = size * .35F;
      TextFont font;
      font.weight = FontWeight::SemiBold;
      const auto metrics = renderer.measureText(letters, fontSize, font);
      auto name = text(letters, fontSize, ColorRole::Primary, font.weight);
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

  void SettingsWindow::addAccount(Box& sidebar, float width) {
    auto tile = box(ColorRole::SurfaceContainerLow, width, 76);
    const float top = sidebar.height() - tile->height();
    place(sidebar, dividerLine(width), 0, top - 1);
    auto slot = ui::node({.width = 38, .height = 38});
    slot->addChild(avatar(38, selected(m_model, "profile.portrait")));
    m_sidebarAvatar = place(*tile, std::move(slot), 20, 19);
    auto name = text(displayName(m_model), 14, ColorRole::OnSurface, FontWeight::SemiBold);
    name->setMaxWidth(width - 108);
    m_sidebarName = place(*tile, std::move(name), 70, 18);
    place(*tile, text(i18n::tr("settings.profile.edit"), 12, ColorRole::OnSurfaceVariant), 70, 40);
    place(*tile, icon("chevron-right", 15, ColorRole::OnSurfaceVariant), width - 32, 31);
    actionOverlay(*tile, [this] { navigate({"personal", "profile"}); }, m_location.page == "profile", true);
    place(sidebar, std::move(tile), 0, top);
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
    auto panel = card(19, 15);
    auto identity = row(18);
    auto slot = ui::node({.width = 74, .height = 74});
    m_profileAvatar = slot.get();
    slot->addChild(avatar(74, selected(m_model, "profile.portrait")));
    identity->addChild(std::move(slot));
    auto details = column(5);
    details->setFlexGrow(1);
    auto name = text(displayName(m_model), 24, ColorRole::OnSurface, FontWeight::SemiBold);
    name->setMaxWidth(m_contentWidth - 160);
    m_profileName = name.get();
    details->addChild(std::move(name));
    details->addChild(text(i18n::tr("settings.profile.session"), 13, ColorRole::OnSurfaceVariant));
    identity->addChild(std::move(details));
    panel->addChild(std::move(identity));
    panel->addChild(dividerLine(1));
    panel->addChild(settingRow(setting("profile.display_name")));
    content.addChild(std::move(panel));

    const auto& portrait = setting("profile.portrait");
    auto choices = card(18, 12);
    if (m_highlight == portrait.id) {
      m_highlightNode = choices.get();
    }
    choices->addChild(text(i18n::tr("settings.profile.picture"), 16, ColorRole::OnSurface, FontWeight::SemiBold));
    auto options = row(10);
    options->setWrap(true);
    for (const auto& item : portrait.choices) {
      const bool active = item == selected(m_model, portrait.id);
      auto tile = box(ColorRole::Surface, 83, 91, 9);
      auto portraitSlot = ui::node({.width = 46, .height = 46});
      if (item == "Initials") {
        m_initialsAvatar = portraitSlot.get();
      }
      portraitSlot->addChild(avatar(46, item));
      place(*tile, std::move(portraitSlot), 18.5F, 10);
      auto caption = text(optionLabel(item), 12, active ? ColorRole::Primary : ColorRole::OnSurface);
      caption->setMinWidth(83);
      caption->setTextAlign(TextAlign::Center);
      place(*tile, std::move(caption), 0, 65);
      actionOverlay(
          *tile,
          [this, item] {
            if (item == "Photo" && selected(m_model, "shell.avatar_path").empty()) {
              openFilePicker(setting("shell.avatar_path"));
            } else {
              change(setting("profile.portrait"), item);
            }
          },
          active
      );
      options->addChild(std::move(tile));
    }
    choices->addChild(std::move(options));
    if (selected(m_model, portrait.id) == "Photo" || m_highlight == "shell.avatar_path") {
      choices->addChild(settingRow(setting("shell.avatar_path")));
    }
    choices->addChild(dividerLine(1));
    choices->addChild(settingRow(setting("shell.circular_avatar")));
    content.addChild(std::move(choices));
  }

  void SettingsWindow::addPageCard(Flex& parent, const Page& p) {
    const float w = m_contentWidth >= 705 ? (m_contentWidth - 14) / 2 : m_contentWidth - 2;
    auto tile = box(ColorRole::SurfaceContainerLow, w, 94, 10);
    auto mark = box(ColorRole::PrimaryContainer, 40, 40, 10);
    place(*mark, icon(p.icon, 22), 9, 9);
    place(*tile, std::move(mark), 16, 27);
    auto title = text(p.title(), 16, ColorRole::OnSurface, FontWeight::SemiBold);
    title->setMaxWidth(w - 114);
    place(*tile, std::move(title), 70, 17);
    auto desc = text(p.summary(), 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 2);
    desc->setMaxWidth(w - 114);
    place(*tile, std::move(desc), 70, 43);
    place(*tile, icon("chevron-right", 16, ColorRole::OnSurfaceVariant), w - 32, 39);
    actionOverlay(*tile, [this, loc = Location{p.domain, p.id}] { navigate(loc); });
    parent.addChild(std::move(tile));
  }

  void SettingsWindow::domainHub(Flex& content) {
    const auto& d = domain(m_location.domain);
    content.addChild(categoryBanner(m_surface.renderTarget().renderer(), d, m_contentWidth - 2));
    auto grid = column(12);
    auto band = row(12);
    for (const auto& p : pages()) {
      if (p.domain != d.id) {
        continue;
      }
      addPageCard(*band, p);
      if (m_contentWidth < 705 || band->children().size() == 2) {
        grid->addChild(std::move(band));
        band = row(12);
      }
    }
    if (!band->children().empty()) {
      grid->addChild(std::move(band));
    }
    content.addChild(std::move(grid));
  }

  void SettingsWindow::addEntryActions(Flex& line, Collection& collection, std::size_t index) {
    if ((m_location.page != "rules" && m_location.page != "layers")
        || collection.canMove(index, -1)
        || collection.canMove(index, 1)) {
      for (int delta : {-1, 1}) {
        auto move = button(
            "", delta < 0 ? "arrow-up" : "arrow-down",
            [this, &collection, index, delta] {
              collection.selected = index;
              if (collection.move(delta)) {
                syncUmbriel(UmbrielOperation::Save);
                requestBody(true);
              }
            },
            ButtonVariant::Ghost, 34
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
        ButtonVariant::Ghost, 34
    );
    del->setTooltip(i18n::tr("settings.collections.remove"));
    line.addChild(std::move(del));
  }

  void SettingsWindow::addCollection(Flex& content, Collection& collection) {
    auto panel = card(13, 10);
    auto line = row(8);
    if (!collection.entries.empty()) {
      auto picker = std::make_unique<Select>();
      StringList labels;
      for (std::size_t i = 0; i < collection.entries.size(); ++i) {
        auto label = collection.label(i);
        if (!collection.changed()) {
          label += " · " + i18n::tr("settings.controls.inherited");
        }
        labels.push_back(std::move(label));
      }
      picker->setOptions(labels);
      picker->setSize(std::min(330.F, m_contentWidth - 300), 38);
      picker->setSelectedIndexSilently(collection.selected);
      picker->setOnSelectionChanged([this, &collection](std::size_t index, std::string_view) {
        collection.selected = index;
        m_listPicker.clear();
        requestBody(true);
      });
      line->addChild(std::move(picker));
      addEntryActions(*line, collection, collection.selected);
    } else {
      line->addChild(text(
          i18n::tr(m_location.page == "scratchpads" ? "settings.scratchpads.implicit" : "settings.collections.empty"),
          14, ColorRole::OnSurfaceVariant
      ));
    }
    line->addChild(ui::spacer());
    line->addChild(button(
        i18n::tr("settings.collections.add", "name", i18n::tr(collection.itemKey)), "plus",
        [this, &collection] {
          collection.add();
          m_listPicker.clear();
          m_activeGroups.erase(m_location.page);
          m_highlight.clear();
          requestBody(true);
        },
        ButtonVariant::Primary, 36
    ));
    panel->addChild(std::move(line));
    if (m_location.page == "scratchpads" && collection.names().empty()) {
      panel->addChild(
          text(i18n::tr("settings.scratchpads.first"), 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0)
      );
    }
    content.addChild(std::move(panel));
  }

  void SettingsWindow::results(Flex& content) {
    auto hits = search(m_query, m_model.bindings.items(), m_umbriel.writable());
    addTitle(
        content, "", i18n::tr("settings.search.title"),
        i18n::trp("settings.search.matches", static_cast<long>(hits.size()), "query", m_query)
    );
    if (hits.empty()) {
      auto no = card(24);
      no->addChild(text(i18n::tr("settings.search.empty"), 19, ColorRole::OnSurface, FontWeight::SemiBold));
      no->addChild(text(i18n::tr("settings.search.hint"), 14, ColorRole::OnSurfaceVariant, FontWeight::Normal, 3));
      content.addChild(std::move(no));
      return;
    }
    auto list = card(5, 0);
    // Keep broad queries responsive while the user is still typing.
    const std::size_t count = std::min(hits.size(), 24 * m_searchBatches);
    for (std::size_t i = 0; i < count; ++i) {
      const auto& hit = hits[i];
      const auto& p = page(hit.pageId);
      const Setting* s = hit.settingId.empty() ? nullptr : &setting(hit.settingId);
      auto line = row(11);
      line->setPadding(8, 10);
      line->addChild(icon(p.icon, 20));
      const auto caption = domain(p.domain).title()
          + " / "
          + p.title()
          + (s ? " / " + i18n::tr("settings.navigation.groups." + s->group) : "");
      line->addChild(copyBlock(
          s ? s->title()
              : hit.bindingQuery.empty() ? p.title()
                                         : actionLabel(hit.bindingQuery),
          caption, 14
      ));
      auto b = button(
          i18n::tr("common.open"), "arrow-up-right",
          [this, loc = Location{p.domain, p.id}, id = hit.settingId, query = hit.bindingQuery] {
            m_bindingFilter = query;
            m_bindingGroup = "All";
            navigate(loc, id);
          },
          ButtonVariant::Ghost, 32
      );
      line->addChild(std::move(b));
      list->addChild(std::move(line));
      if (i + 1 < count) {
        list->addChild(dividerLine(1));
      }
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
    addTitle(content, "", p.title(), explanationOnly ? "" : p.summary());
    if (unavailable && m_umbrielFailure != UmbrielOperation::Load) {
      auto help = card(16, 8);
      help->addChild(
          text(i18n::tr("settings.window.enable-overrides"), 15, ColorRole::OnSurface, FontWeight::Medium, 0)
      );
      help->addChild(text(
          "umbriel --overrides ~/.local/state/pollen/umbriel.toml", 14, ColorRole::OnSurfaceVariant, FontWeight::Normal,
          0
      ));
      content.addChild(std::move(help));
    }
    if (explanationOnly) {
      return;
    }
    if (fields != UmbrielFields::None && m_umbriel.hasRuntimeOverrides() && m_umbriel.writable()) {
      content.addChild(
          text(i18n::tr("settings.window.runtime-overrides"), 14, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0)
      );
    }
    if (p.id == "profile") {
      addProfile(content);
      addRelated(content, p);
      return;
    }
    if (p.id == "layout") {
      addLayoutPicker(content);
    }
    if (p.id == "displays") {
      if (m_model.monitors().empty()) {
        return;
      }
      addDisplayMap(content);
    }
    if (p.id == "workspaces" && !m_model.monitors().empty()) {
      auto panel = card(14, 10);
      auto scope = row(12);
      scope->addChild(
          copyBlock(i18n::tr("settings.displays.monitor"), i18n::tr("settings.displays.workspace-scope"), 15)
      );
      auto select = std::make_unique<Select>();
      select->setOptions(m_model.outputNames());
      select->setSize(280, 38);
      select->setSelectedIndexSilently(m_model.workspaceOutput());
      select->setOnSelectionChanged([this](std::size_t i, std::string_view) {
        m_model.selectWorkspaceOutput(i);
        requestBody(true);
      });
      scope->addChild(std::move(select));
      panel->addChild(std::move(scope));
      content.addChild(std::move(panel));
    }
    if (p.id == "rules" || p.id == "layers") {
      addRules(content);
      addRelated(content, p);
      return;
    }
    if (auto group = m_model.collections.find(p.id); group != m_model.collections.end()) {
      addCollection(content, group->second);
      if (group->second.entries.empty()) {
        return;
      }
      if (p.id == "scratchpads"
          && !group->second.entries[group->second.selected].fields.contains(group->second.labelKey)) {
        addSection(content, {&setting(group->second.labelKey)}, "scratchpad");
        return;
      }
    }
    if (p.id == "apps") {
      auto hint = card(12, 6);
      auto r = row(10);
      r->addChild(icon("apps", 23));
      r->addChild(copyBlock(i18n::tr("settings.apps.choose"), i18n::tr("settings.apps.hint"), 15));
      hint->addChild(std::move(r));
      content.addChild(std::move(hint));
    }
    if (p.id == "shortcuts") {
      addBindings(content);
      addRelated(content, p);
      return;
    }
    if (p.id == "panels" || p.id == "dock") {
      addSurfaceManagement(content, p.id == "dock");
      addSurfaceGroups(content, p);
      addRelated(content, p);
      return;
    }
    const auto layoutGroup = StringUtils::toLower(selected(m_model, "layout.mode")) + "-layout";
    StringList groups;
    std::map<std::string, std::vector<const Setting*>> sections;
    for (const auto& field : settings()) {
      if (field.page != p.id || field.id == "layout.mode") {
        continue;
      }
      if (field.id.contains("[].match.") && !controlEnabled(field) && m_highlight != field.id) {
        continue;
      }
      if (p.id == "layout"
          && field.group.ends_with("-layout")
          && field.group != layoutGroup
          && m_highlight != field.id) {
        continue;
      }
      if (p.id == "appearance" && m_highlight != field.id) {
        const auto source = selected(m_model, "theme.source");
        if ((field.id == "theme.builtin" && source != "Built-in")
            || (field.id == "theme.community_palette" && source != "Community")
            || (field.id == "theme.custom_palette" && source != "Custom")
            || ((field.id == "theme.wallpaper_scheme" || field.id == "theme.terminal_colors")
                && source != "From wallpaper")) {
          continue;
        }
      }
      if (p.id == "workspaces"
          && field.id.starts_with("output.")
          && m_highlight != field.id
          && !controlEnabled(field)) {
        continue;
      }
      if (!sections.contains(field.group)) {
        groups.push_back(field.group);
      }
      sections[field.group].push_back(&field);
    }

    const bool grouped = groups.size() > 3 && !enabled(m_model, "shell.settings_expand_all_groups");
    if (grouped && p.id == "layout") {
      auto chosen = std::ranges::find(groups, layoutGroup);
      if (chosen != groups.end()) {
        std::rotate(groups.begin(), chosen, chosen + 1);
      }
    }
    // A missing entry opens the first section. An empty value keeps all sections collapsed.
    if (grouped) {
      auto& active = m_activeGroups.try_emplace(p.id, groups.front()).first->second;
      if (!active.empty() && !std::ranges::contains(groups, active)) {
        active = groups.front();
      }
    }
    auto stack = column(grouped ? 9 : 18);
    for (const auto& group : groups) {
      if (!grouped) {
        addSection(*stack, sections.at(group), group);
        continue;
      }
      const bool expanded = m_activeGroups.at(p.id) == group;
      auto section = card(4, 0);
      auto heading = button(
          i18n::tr("settings.navigation.groups." + group), expanded ? "chevron-down" : "chevron-right",
          [this, id = p.id, group, expanded] {
            m_activeGroups[id] = expanded ? "" : group;
            m_highlight.clear();
            m_listPicker.clear();
            requestBody(true);
          },
          ButtonVariant::Ghost, 44
      );
      heading->setContentAlign(ButtonContentAlign::Start);
      heading->setFontSize(15);
      heading->setGlyphSize(16);
      heading->inputArea()->setTabFocusKey("section-" + group);
      section->addChild(std::move(heading));
      if (expanded) {
        section->addChild(dividerLine(1));
        addSettingRows(*section, sections.at(group));
      }
      stack->addChild(std::move(section));
    }
    content.addChild(std::move(stack));
    addRelated(content, p);
  }
  void SettingsWindow::addLayoutPicker(Flex& content) {
    const auto& def = setting("layout.mode");
    if (!m_model.registry.find(def.id)->supported) {
      content.addChild(settingRow(def));
      return;
    }
    auto section = column(9);
    const auto current = selected(m_model, def.id);
    const std::array<std::string, 4> descriptions{
        i18n::tr("settings.layout.stacking"), i18n::tr("settings.layout.scrolling"),
        i18n::tr("settings.layout.dwindle"), i18n::tr("settings.layout.master")
    };
    const std::size_t cols = m_contentWidth >= 760 ? 4 : 2;
    const float tileW = (m_contentWidth - static_cast<float>(cols - 1) * 10 - 6) / static_cast<float>(cols);
    for (std::size_t start = 0; start < def.choices.size(); start += cols) {
      auto band = row(10);
      for (std::size_t i = start; i < std::min(start + cols, def.choices.size()); ++i) {
        const auto& mode = def.choices[i];
        const bool active = mode == current;
        auto tile = box(active ? ColorRole::PrimaryContainer : ColorRole::SurfaceContainerLow, tileW, 161, 10);
        auto slot = ui::box({.styleRadius = 8, .width = tileW - 20, .height = 89});
        slot->addChild(layoutPreview(m_model, mode, slot->width(), slot->height()));
        m_layoutPreviews.emplace_back(slot.get(), mode);
        place(*tile, std::move(slot), 10, 10);
        place(
            *tile,
            text(optionLabel(mode), 15, active ? ColorRole::Primary : ColorRole::OnSurface, FontWeight::SemiBold), 11,
            108
        );
        if (active) {
          place(*tile, icon("circle-check-filled", 18), tileW - 28, 108);
        }
        auto desc = text(descriptions[i], 12, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
        desc->setMaxWidth(tileW - 22);
        place(*tile, std::move(desc), 11, 132);
        if (controlEnabled(def)) {
          actionOverlay(
              *tile,
              [this, mode] {
                m_highlight.clear();
                m_activeGroups["layout"] = StringUtils::toLower(mode) + "-layout";
                change(setting("layout.mode"), mode);
              },
              active
          );
        } else {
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

  void SettingsWindow::beginAppPicker(const Setting& s) {
    m_appPicker = s.id;
    m_appCandidate = selected(m_model, s.id);
    m_highlight.clear();
    clearFeedback();
    m_chromeDirty = true;
    requestBody();
  }
  void SettingsWindow::cancelAppPicker() {
    const auto id = m_appPicker;
    m_appPicker.clear();
    m_appCandidate.clear();
    m_highlight = id;
    m_chromeDirty = true;
    requestBody();
  }
  void SettingsWindow::appPicker(Flex& content) {
    const auto& s = setting(m_appPicker);
    addTitle(
        content, i18n::tr("settings.apps.title"), i18n::tr("settings.apps.choose-one"),
        s.title() + " · " + s.description()
    );
    auto current = card(14, 9);
    auto r = row(12);
    const auto& old = application(selected(m_model, s.id));
    r->addChild(icon(old.icon, 25));
    r->addChild(copyBlock(i18n::tr("settings.apps.current"), old.name, 15));
    current->addChild(std::move(r));
    content.addChild(std::move(current));
    auto heading = row(8);
    heading->addChild(text(i18n::tr("settings.apps.compatible"), 16, ColorRole::OnSurface, FontWeight::SemiBold, 0));
    heading->addChild(ui::spacer());
    heading->addChild(text(std::to_string(s.choices.size()), 13, ColorRole::OnSurfaceVariant));
    content.addChild(std::move(heading));
    for (const auto& id : s.choices) {
      const auto& app = application(id);
      const float w = m_contentWidth - 2;
      auto tile = box(ColorRole::SurfaceContainerLow, w, 76, 12);
      auto mark = box(ColorRole::PrimaryContainer, 42, 42, 10);
      place(*mark, icon(app.icon, 24), 9, 9);
      place(*tile, std::move(mark), 14, 17);
      auto name = text(app.name, 16, ColorRole::OnSurface, FontWeight::SemiBold, 0);
      name->setMaxWidth(w - 124);
      place(*tile, std::move(name), 70, 12);
      auto desc = text(
          i18n::tr(app.descriptionKey) + (id == old.id ? " · " + i18n::tr("settings.apps.current") : ""), 13,
          ColorRole::OnSurfaceVariant, FontWeight::Normal, 0
      );
      desc->setMaxWidth(w - 124);
      place(*tile, std::move(desc), 70, 39);
      const bool selected = id == m_appCandidate;
      place(
          *tile,
          icon(
              selected ? "circle-check-filled" : "circle", 22,
              selected ? ColorRole::Primary : ColorRole::OnSurfaceVariant
          ),
          w - 40, 27
      );
      actionOverlay(
          *tile,
          [this, id] {
            m_appCandidate = id;
            requestBody(true);
          },
          selected
      );
      content.addChild(std::move(tile));
    }
    auto actions = row(8);
    actions->addChild(ui::spacer());
    actions->addChild(
        button(i18n::tr("common.cancel"), "x", [this] { cancelAppPicker(); }, ButtonVariant::Outline, 40)
    );
    auto confirm = button(
        i18n::tr("settings.apps.set-default"), "check",
        [this] {
          const auto id = m_appPicker;
          m_model.set(setting(id), m_appCandidate);
          const auto name = application(m_appCandidate).name;
          cancelAppPicker();
          feedback(i18n::tr("settings.apps.preview-default", "name", name));
        },
        ButtonVariant::Primary, 40
    );
    confirm->setEnabled(m_appCandidate != old.id);
    actions->addChild(std::move(confirm));
    content.addChild(std::move(actions));
  }
  void SettingsWindow::addRelated(Flex& content, const Page& p) {
    auto related = column(8);
    related->addChild(text(i18n::tr("settings.window.related"), 16, ColorRole::OnSurface, FontWeight::SemiBold));
    auto options = row(8);
    options->setWrap(true);
    for (const auto& id : p.related) {
      const auto& target = page(id);
      auto b = button(
          target.title(), target.icon, [this, loc = Location{target.domain, target.id}] { navigate(loc); },
          ButtonVariant::Outline, 36
      );
      b->setFontSize(13);
      options->addChild(std::move(b));
    }
    related->addChild(std::move(options));
    content.addChild(std::move(related));
  }
} // namespace pollen
