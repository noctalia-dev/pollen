#include "shell/wallpaper/panel/palette_picker.h"

#include "config/config_service.h"
#include "i18n/i18n.h"
#include "render/core/color.h"
#include "shell/panel/panel_manager.h"
#include "theme/builtin_palettes.h"
#include "theme/custom_palettes.h"
#include "theme/theme_service.h"
#include "ui/builders.h"
#include "ui/controls/flex.h"
#include "ui/controls/glyph.h"
#include "ui/controls/label.h"
#include "ui/style.h"
#include "util/string_utils.h"

#include <algorithm>
#include <utility>

namespace {
  namespace community = pollen::desktop::ipc::community;
  namespace theme = pollen::desktop::theme;

  ColorSwatchPreview pendingPreview() {
    return {
        .swatches = std::vector(ColorSwatchPreviewStrip::kMaxSwatches, colorSpecFromRole(ColorRole::OutlineVariant))
    };
  }

  ColorSwatchPreview fixedPreview(const theme::FixedPalette& colors) {
    return {
        .surface = fixedColorSpec(colors.surface),
        .swatches = {
            fixedColorSpec(colors.primary), fixedColorSpec(colors.secondary), fixedColorSpec(colors.tertiary),
            fixedColorSpec(colors.error)
        }
    };
  }

  // Community palettes, custom palettes and generated schemes all describe their colors as hex strings.
  ColorSwatchPreview hexPreview(const auto& dark, const auto& light, bool isLight) {
    const bool useLight = isLight && !light.accents.empty();
    ColorSwatchPreview preview;
    Color color;
    if (tryParseHexColor(useLight ? light.surface : dark.surface, color)) {
      preview.surface = fixedColorSpec(color);
    }
    for (const auto& accent : useLight ? light.accents : dark.accents) {
      if (tryParseHexColor(accent, color)) {
        preview.swatches.push_back(fixedColorSpec(color));
      }
    }
    return preview.empty() ? pendingPreview() : preview;
  }

  std::string schemeLabel(std::string_view scheme) {
    return i18n::tr("wallpaper.panel.schemes." + std::string(scheme));
  }
} // namespace

class PalettePicker::Tile final : public Flex {
public:
  explicit Tile(float scale) : m_scale(scale) {
    setDirection(FlexDirection::Horizontal);
    setAlign(FlexAlign::Center);
    setGap(Style::spaceMd * scale);
    setPadding(0.0F, Style::spaceMd * scale);
    setStyleRadius(Style::radiusMd, scale);
    addChild(
        ui::glyph(
            {.out = &m_parent,
             .glyph = Style::rtl() ? "corner-up-right" : "corner-up-left",
             .glyphSize = Style::baseGlyphSize * scale}
        )
    );
    auto swatches = std::make_unique<ColorSwatchPreviewStrip>();
    swatches->setMetricsFromFontSize(Style::fontSizeTitle * scale);
    m_swatches = static_cast<ColorSwatchPreviewStrip*>(addChild(std::move(swatches)));
    addChild(
        ui::label(
            {.out = &m_label,
             .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::Medium},
             .maxLines = 1,
             .ellipsize = TextEllipsize::Middle,
             .flexGrow = 1.0F}
        )
    );
    addChild(ui::label({.out = &m_variants, .font = {.size = Style::fontSizeCaption * scale}, .maxLines = 1}));
    addChild(ui::glyph({.out = &m_trailing, .glyph = "check", .glyphSize = Style::baseGlyphSize * scale}));
  }

  void bind(const Entry& entry, ItemState state) {
    const bool family = entry.kind == Kind::Family;
    m_parent->setVisible(entry.kind == Kind::Parent);
    m_swatches->setVisible(entry.kind != Kind::Parent);
    m_swatches->setPreview(entry.preview);
    m_label->setText(entry.label);
    m_variants->setVisible(family);
    if (family) {
      m_variants->setText(std::to_string(entry.variants));
    }
    m_trailing->setGlyph(!family ? "check" : Style::rtl() ? "chevron-left" : "chevron-right");
    m_trailing->setVisible(family || entry.chosen);
    state.chosen = entry.chosen;
    const ItemPart parts[] = {
        {m_parent},
        {m_label},
        {m_variants, ColorRole::OnSurfaceVariant},
        {m_trailing, family ? ColorRole::OnSurfaceVariant : ColorRole::OnSurface}
    };
    applyItemState(static_cast<Flex&>(*this), state, parts, {.scale = m_scale});
  }

private:
  float m_scale;
  Glyph* m_parent = nullptr;
  ColorSwatchPreviewStrip* m_swatches = nullptr;
  Label* m_label = nullptr;
  Label* m_variants = nullptr;
  Glyph* m_trailing = nullptr;
};

bool PalettePicker::sync(std::string_view query) {
  const auto& config = m_config.config().theme;
  if (config.source != m_inputs.source) {
    m_family.clear();
    m_leftFamily.clear();
  }
  Inputs inputs{
      .source = config.source,
      .current = {},
      .query = StringUtils::normalizeForSearch(query),
      .family = m_family,
      .light = m_theme.isLightMode()
  };
  const community::Catalog* catalog = nullptr;
  const std::vector<community::Palette>* schemes = nullptr;
  switch (config.source) {
  case PaletteSource::Builtin:
    inputs.current = config.builtinPalette;
    break;
  case PaletteSource::Wallpaper:
    inputs.current = config.wallpaperScheme;
    schemes = &m_theme.schemePreviews();
    inputs.loaded = schemes->size();
    break;
  case PaletteSource::Community:
    inputs.current = config.communityPalette;
    catalog = &m_theme.communityCatalog();
    inputs.state = catalog->state;
    inputs.loaded = catalog->palettes.size();
    break;
  case PaletteSource::Custom:
    inputs.current = config.customPalette;
    break;
  }
  if (inputs == m_inputs) {
    return false;
  }
  m_inputs = std::move(inputs);
  m_entries.clear();

  const auto add = [this](std::string value, std::string label, ColorSwatchPreview preview) {
    if (StringUtils::normalizeForSearch(label).contains(m_inputs.query)) {
      const bool chosen = value == m_inputs.current;
      m_entries.push_back(
          {.value = std::move(value), .label = std::move(label), .preview = std::move(preview), .chosen = chosen}
      );
    }
  };
  switch (m_inputs.source) {
  case PaletteSource::Builtin:
    for (const auto& choice : theme::builtinPalettes()) {
      add(std::string(choice.name), std::string(choice.name),
          fixedPreview((m_inputs.light ? choice.light : choice.dark).palette));
    }
    break;
  case PaletteSource::Wallpaper:
    for (const auto scheme : theme::kSchemeNames) {
      const auto found = std::ranges::find(*schemes, scheme, &community::Palette::name);
      add(std::string(scheme), schemeLabel(scheme),
          found == schemes->end() ? pendingPreview() : hexPreview(found->dark, found->light, m_inputs.light));
    }
    break;
  case PaletteSource::Community:
    addPalettes(catalog->palettes);
    break;
  case PaletteSource::Custom:
    addPalettes(theme::availableCustomPalettes());
    break;
  }
  return true;
}

// Groups like the picker in Settings: a family needs two palettes, and searching lists every palette on its own.
void PalettePicker::addPalettes(const std::vector<community::Palette>& palettes) {
  const bool searching = !m_inputs.query.empty();
  if (!searching && !m_family.empty()) {
    m_entries.push_back({.kind = Kind::Parent, .label = i18n::tr("wallpaper.panel.palettes-all")});
  }
  const auto current = std::ranges::find(palettes, m_inputs.current, &community::Palette::name);
  for (auto it = palettes.begin(); it != palettes.end(); ++it) {
    const auto& choice = *it;
    std::string label = choice.name;
    if (searching) {
      if (!StringUtils::normalizeForSearch(choice.name + " " + choice.family).contains(m_inputs.query)) {
        continue;
      }
    } else if (!m_family.empty()) {
      if (choice.family != m_family) {
        continue;
      }
      if (label.starts_with(m_family + " ")) {
        label.erase(0, m_family.size() + 1);
      }
    } else if (!choice.family.empty()) {
      const auto variants = std::ranges::count(palettes, choice.family, &community::Palette::family);
      if (variants > 1) {
        if (std::ranges::find(palettes, choice.family, &community::Palette::family) == it) {
          const bool chosen = current != palettes.end() && current->family == choice.family;
          const auto& shown = chosen ? *current : choice;
          m_entries.push_back(
              {.kind = Kind::Family,
               .value = choice.family,
               .label = choice.family,
               .preview = hexPreview(shown.dark, shown.light, m_inputs.light),
               .chosen = chosen,
               .variants = static_cast<std::size_t>(variants)}
          );
        }
        continue;
      }
    }
    m_entries.push_back(
        {.value = choice.name,
         .label = std::move(label),
         .preview = hexPreview(choice.dark, choice.light, m_inputs.light),
         .chosen = choice.name == m_inputs.current}
    );
  }
}

const char* PalettePicker::statusKey() const {
  if (m_inputs.source == PaletteSource::Custom && m_inputs.query.empty()) {
    return "wallpaper.panel.palettes-no-custom";
  }
  switch (m_inputs.state) {
  case community::State::Loading:
    return "wallpaper.panel.palettes-loading";
  case community::State::Failed:
    return "wallpaper.panel.palettes-failed";
  case community::State::Offline:
    return "wallpaper.panel.palettes-offline";
  case community::State::Ready:
    break;
  }
  return "wallpaper.panel.palettes-empty";
}

std::string PalettePicker::currentLabel() const {
  const auto& config = m_config.config().theme;
  switch (config.source) {
  case PaletteSource::Builtin:
    break;
  case PaletteSource::Wallpaper:
    return schemeLabel(config.wallpaperScheme);
  case PaletteSource::Community:
    return config.communityPalette;
  case PaletteSource::Custom:
    return config.customPalette.empty() ? i18n::tr("wallpaper.panel.choose-palette") : config.customPalette;
  }
  return config.builtinPalette;
}

std::size_t PalettePicker::anchorIndex() const {
  auto found = m_entries.end();
  if (!m_leftFamily.empty()) {
    found = std::ranges::find(m_entries, m_leftFamily, &Entry::value);
  }
  if (found == m_entries.end()) {
    found = std::ranges::find(m_entries, true, &Entry::chosen);
  }
  return found == m_entries.end() ? 0 : static_cast<std::size_t>(found - m_entries.begin());
}

std::unique_ptr<Node> PalettePicker::createTile() { return std::make_unique<Tile>(m_scale); }

void PalettePicker::bindTile(Node& tile, std::size_t index, ItemState state) {
  static_cast<Tile&>(tile).bind(m_entries[index], state);
}

void PalettePicker::onActivate(std::size_t index) {
  if (index >= m_entries.size()) {
    return;
  }
  const auto& entry = m_entries[index];
  m_leftFamily.clear();
  switch (entry.kind) {
  case Kind::Palette: {
    // The reload this triggers may rebuild the entries.
    const auto value = entry.value;
    (void)m_config.setThemeColorScheme(m_inputs.source, value);
    return;
  }
  case Kind::Family:
    m_family = entry.value;
    break;
  case Kind::Parent:
    m_leftFamily = std::exchange(m_family, {});
    break;
  }
  PanelManager::instance().refresh();
}
