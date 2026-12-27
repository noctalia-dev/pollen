#include "features/palettes/palette_picker.h"

#include "app/config_sync.h"
#include "backends/desktop/community.h"
#include "dialogs/dialogs.h"
#include "pollen-desktop-ipc/client.h"
#include "render/core/color.h"
#include "ui/action_overlay.h"
#include "ui/controls/color_swatch_preview.h"
#include "ui/controls/scroll_view.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <utility>

namespace pollen {
  using namespace parts;
  namespace community = desktop::ipc::community;

  namespace {
    std::unique_ptr<Flex> paletteRow(std::unique_ptr<Node> preview, std::unique_ptr<Label> label) {
      auto tile = row(Style::spaceMd);
      tile->setPadding(Style::spaceXs, kOptionInset);
      tile->setMinHeight(Style::controlHeight);
      tile->setStyleRadius(Style::radiusMd);
      label->setFlexGrow(1);
      label->setEllipsize(TextEllipsize::End);
      tile->addChild(std::move(preview));
      tile->addChild(std::move(label));
      return tile;
    }
  } // namespace

  std::unique_ptr<Node>
  PalettePicker::field(const Setting& setting, const std::string& current, bool active, Choose choose) {
    const bool custom = setting.source == ChoiceSource::CustomPalettes;
    const auto browse = i18n::tr(custom ? "settings.palettes.browse-custom" : "settings.palettes.browse");
    auto control = button(
        current.empty() ? browse : current, "palette",
        [this, custom, current, choose = std::move(choose)] { open(custom, current, choose); }, ButtonVariant::Outline
    );
    control->setTooltip(browse);
    control->inputArea()->setTabFocusKey(setting.id);
    control->setEnabled(active);
    return control;
  }

  void PalettePicker::open(bool custom, std::string current, Choose choose) {
    if (std::exchange(m_custom, custom) != custom) {
      m_catalog = {};
    }
    m_current = std::move(current);
    m_choose = std::move(choose);
    m_open = true;
    m_catalogScroll = 0;
    load();
    openFamily({});
  }

  void PalettePicker::openFamily(std::string family) {
    if (const auto* list = m_page.dialogs.body(); list && !family.empty()) {
      m_catalogScroll = list->scrollOffset();
    }
    m_family = std::move(family);
    m_page.dialogs.open([this] { return describe(); }, {}, m_family.empty() ? m_catalogScroll : 0);
  }

  void PalettePicker::load() {
    if (m_catalog.state != community::State::Ready) {
      m_catalog.state = community::State::Loading;
    }
    m_job.start(
        [custom = m_custom](GCancellable* cancel) {
          return pollDesktop<community::Catalog>(
              cancel, custom ? desktop::ipc::customPalettes : desktop::ipc::communityPalettes
          );
        },
        [this](community::Catalog catalog) {
          if (catalog == m_catalog) {
            return;
          }
          m_catalog = std::move(catalog);
          if (m_open) {
            m_page.dialogs.rebuild();
          }
        }
    );
  }

  Dialog PalettePicker::describe() {
    return {
        .glyph = "palette",
        .title = !m_family.empty() ? m_family
            : m_custom             ? i18n::tr("settings.palettes.title-custom")
                                   : i18n::tr("settings.palettes.title"),
        .content =
            OptionContent{
                .placeholder = i18n::tr("settings.palettes.search"),
                .empty = emptyMessage(),
                .fill = [this](Flex& list, std::string_view query, std::size_t /*limit*/) { return fill(list, query); },
                .submit =
                    [this](std::string_view query) {
                      if (const auto found = matches(query); !query.empty() && !found.empty()) {
                        pick(found.front()->name);
                      }
                    },
                .gap = Style::spaceXs,
            },
        .back = m_family.empty() ? std::function<void()>{} : [this] { openFamily({}); },
        .onClose = [this] { m_open = false; },
    };
  }

  std::string PalettePicker::emptyMessage() const {
    switch (m_catalog.state) {
    case community::State::Failed:
      return i18n::tr(m_custom ? "settings.palettes.failed-custom" : "settings.palettes.failed");
    case community::State::Loading:
      return i18n::tr("settings.palettes.loading");
    case community::State::Offline:
      return i18n::tr("settings.palettes.offline");
    case community::State::Ready:
      return i18n::tr(
          m_catalog.palettes.empty() && m_custom ? "settings.palettes.empty-custom" : "settings.palettes.empty"
      );
    }
    return {};
  }

  std::vector<const PalettePicker::Palette*> PalettePicker::matches(std::string_view search) const {
    const auto query = StringUtils::normalizeForSearch(search);
    std::vector<const Palette*> found;
    for (const auto& palette : m_catalog.palettes) {
      if ((m_family.empty() || palette.family == m_family)
          && StringUtils::normalizeForSearch(palette.name + " " + palette.family).contains(query)) {
        found.push_back(&palette);
      }
    }
    return found;
  }

  std::size_t PalettePicker::fill(Flex& list, std::string_view query) {
    const auto found = matches(query);
    // Searching and browsing one family list every palette on its own row.
    const bool grouped = query.empty() && m_family.empty();
    for (auto it = found.begin(); it != found.end(); ++it) {
      const auto& palette = **it;
      if (grouped && !palette.family.empty()) {
        if (const auto count = std::ranges::count(found, palette.family, &Palette::family); count > 1) {
          if (std::ranges::find(found, palette.family, &Palette::family) == it) {
            list.addChild(familyItem(palette, static_cast<std::size_t>(count)));
          }
          continue;
        }
      }
      list.addChild(item(palette));
    }
    return found.size();
  }

  std::unique_ptr<Node> PalettePicker::item(const Palette& palette) {
    std::string_view name = palette.name;
    if (!m_family.empty() && name.starts_with(m_family + " ")) {
      name.remove_prefix(m_family.size() + 1);
    }
    const bool chosen = palette.name == m_current;
    auto label = text(name, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium);
    ActionOverlayOptions options{.chosen = chosen, .style = {}, .parts = {{label.get()}}};
    auto tile = paletteRow(preview(palette), std::move(label));
    if (chosen) {
      auto check = icon("check", Style::fontSizeTitle);
      options.parts.push_back({check.get()});
      tile->addChild(std::move(check));
    }
    const auto key = "palette." + palette.name;
    auto action =
        ui::actionItem(std::move(tile), [this, name = palette.name, key] { pick(name, key); }, std::move(options));
    action->setTabFocusKey(key);
    return action;
  }

  std::unique_ptr<Node> PalettePicker::familyItem(const Palette& first, std::size_t count) {
    const auto current = std::ranges::find(m_catalog.palettes, m_current, &Palette::name);
    const bool chosen = current != m_catalog.palettes.end() && current->family == first.family;
    auto label = text(first.family, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium);
    auto total = text(std::to_string(count), Style::fontSizeCaption, ColorRole::OnSurfaceVariant);
    auto chevron = icon("chevron-right", Style::fontSizeTitle);
    ActionOverlayOptions options{
        .chosen = chosen,
        .style = {},
        .parts = {
            {label.get()}, {total.get(), ColorRole::OnSurfaceVariant}, {chevron.get(), ColorRole::OnSurfaceVariant}
        }
    };
    auto tile = paletteRow(preview(chosen ? *current : first), std::move(label));
    tile->addChild(std::move(total));
    tile->addChild(std::move(chevron));
    return ui::actionItem(std::move(tile), [this, family = first.family] { openFamily(family); }, std::move(options));
  }

  std::unique_ptr<Node> PalettePicker::preview(const Palette& palette) const {
    const auto& shown = m_page.config.desktop().palette();
    const bool light = shown.is_object() && shown.value("light", false);
    const auto& colors = light && !palette.light.accents.empty() ? palette.light : palette.dark;
    ColorSwatchPreview swatches;
    Color color;
    if (tryParseHexColor(colors.surface, color)) {
      swatches.surface = fixedColorSpec(color);
    }
    for (const auto& accent : colors.accents) {
      if (tryParseHexColor(accent, color)) {
        swatches.swatches.push_back(fixedColorSpec(color));
      }
    }
    auto strip = std::make_unique<ColorSwatchPreviewStrip>();
    strip->setMetricsFromFontSize(Style::fontSizeBody);
    strip->setPreview(swatches);
    return strip;
  }

  void PalettePicker::pick(const std::string& name, std::string focus) {
    m_current = name;
    m_choose(name);
    m_page.dialogs.rebuild(std::move(focus));
  }
} // namespace pollen
