#include "ui/controls/glyph_picker.h"

#include "core/input/key_symbols.h"
#include "cursor-shape-v1-client-protocol.h"
#include "render/text/glyph_registry.h"
#include "ui/builders.h"
#include "ui/item_state.h"
#include "ui/style.h"
#include "util/string_utils.h"

#include <algorithm>
#include <optional>
#include <set>
#include <unordered_set>
#include <utility>

class GlyphGridAdapter : public VirtualGridAdapter {
public:
  explicit GlyphGridAdapter(float scale) : m_scale(scale) {
    const auto& tabler = GlyphRegistry::tablerGlyphMetadata();
    const auto& aliases = GlyphRegistry::aliases();
    std::set<std::string> categories;
    std::unordered_set<std::string_view> seen;
    seen.reserve(tabler.size() + aliases.size());
    m_all.reserve(tabler.size() + aliases.size());
    const auto add = [&](const std::string& name, const std::string& category) {
      if (seen.insert(name).second) {
        m_all.push_back({name, category});
        categories.insert(category);
      }
    };
    for (const auto& [name, target] : aliases) {
      if (const auto it = tabler.find(std::string(target)); it != tabler.end()) {
        add(name, it->second.category);
      }
    }
    for (const auto& [name, metadata] : tabler) {
      add(name, metadata.category);
    }
    std::ranges::sort(m_all, {}, &Entry::name);
    m_categories.assign(categories.begin(), categories.end());
    filter({}, {});
  }

  std::size_t itemCount() const override { return m_visible.size(); }

  [[nodiscard]] std::unique_ptr<Node> createTile() override {
    Glyph* glyph = nullptr;
    auto tile = ui::column({
        .align = FlexAlign::Center,
        .justify = FlexJustify::Center,
        .padding = 0.0F,
        .configure = [this](Flex& flex) { flex.setStyleRadius(Style::radiusMd, m_scale); },
    });
    tile->addChild(ui::glyph({.out = &glyph, .glyphSize = 28.0F * m_scale}));
    tile->setUserData(glyph);
    return tile;
  }

  void bindTile(Node& tile, std::size_t index, ItemState state) override {
    auto* glyph = static_cast<Glyph*>(tile.userData());
    // A click or an arrow key picks the glyph and the host applies it later, so the highlight is chosen.
    const ItemPart parts[] = {{glyph}};
    state.chosen = state.target;
    state.target = false;
    applyItemState(static_cast<Flex&>(tile), state, parts, {.scale = m_scale});
    glyph->setGlyph(nameAt(index));
  }

  std::string itemTooltip(std::size_t index) const override {
    return index < m_visible.size() ? nameAt(index) : std::string{};
  }

  void filter(std::string_view query, std::string_view category) {
    m_visible.clear();
    const std::string needle = StringUtils::toLower(query);
    for (std::size_t i = 0; i < m_all.size(); ++i) {
      if ((category.empty() || m_all[i].category == category) && m_all[i].name.contains(needle)) {
        m_visible.push_back(i);
      }
    }
  }

  const std::vector<std::string>& categories() const noexcept { return m_categories; }

  std::optional<std::size_t> indexOf(std::string_view name) const {
    const auto it =
        std::ranges::find(m_visible, name, [this](std::size_t i) -> std::string_view { return m_all[i].name; });
    return it == m_visible.end() ? std::nullopt : std::optional(static_cast<std::size_t>(it - m_visible.begin()));
  }

  const std::string& nameAt(std::size_t index) const { return m_all[m_visible[index]].name; }

private:
  struct Entry {
    std::string name, category;
  };

  float m_scale;
  std::vector<Entry> m_all;
  std::vector<std::size_t> m_visible;
  std::vector<std::string> m_categories;
};

GlyphPicker::GlyphPicker(const Labels& labels, float scale) : m_adapter(std::make_unique<GlyphGridAdapter>(scale)) {
  setDirection(FlexDirection::Vertical);
  setAlign(FlexAlign::Stretch);
  setGap(Style::spaceMd * scale);

  std::vector<std::string> categories{labels.allCategories};
  categories.reserve(m_adapter->categories().size() + 1);
  for (const auto& category : m_adapter->categories()) {
    auto id = StringUtils::toLower(category);
    std::ranges::replace(id, ' ', '-');
    categories.push_back(labels.category(id));
  }

  addChild(
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceSm * scale},
          ui::input({
              .out = &m_search,
              .placeholder = labels.search,
              .font = TextFont{.size = Style::fontSizeBody * scale},
              .controlHeight = Style::controlHeight * scale,
              .horizontalPadding = Style::spaceMd * scale,
              .clearButtonEnabled = true,
              .flexGrow = 1.0F,
              .onChange = [this](const std::string&) { applyFilter(); },
              // Left and Right stay with the text cursor.
              .onKeyEvent =
                  [this](std::uint32_t sym, std::uint32_t modifiers) {
                    return modifiers == 0 && (KeySymbol::isUp(sym) || KeySymbol::isDown(sym)) && moveSelection(sym);
                  },
          }),
          ui::select({
              .out = &m_category,
              .options = std::move(categories),
              .selectedIndex = 0,
              .fontSize = Style::fontSizeBody * scale,
              .controlHeight = Style::controlHeight * scale,
              .horizontalPadding = Style::spaceMd * scale,
              .glyphSize = Style::fontSizeBody * scale,
              .width = 180.0F * scale,
              .onSelectionChanged = [this](std::size_t, std::string_view) { applyFilter(); },
          })
      )
  );
  addChild(
      ui::virtualGridView({
          .out = &m_grid,
          .contentScale = scale,
          .minCellWidth = 56.0F * scale,
          .squareCells = true,
          .columnGap = Style::spaceXs * scale,
          .rowGap = Style::spaceXs * scale,
          .overscanRows = 2,
          .itemCursorShape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER,
          .adapter = m_adapter.get(),
          .flexGrow = 1.0F,
          .onSelectionChanged = [this](std::optional<std::size_t>) {
            if (m_onGlyphChanged) {
              m_onGlyphChanged(glyph());
            }
          },
      })
  );
  m_grid->focusArea()->setOnKeyDown([this](const InputArea::KeyData& key) {
    if (key.modifiers == 0) {
      moveSelection(key.sym);
    }
  });
}

GlyphPicker::~GlyphPicker() {
  // The grid is destroyed after the adapter its tiles come from.
  m_grid->setAdapter(nullptr);
}

void GlyphPicker::setGlyph(std::string_view name) { m_grid->setSelectedIndex(m_adapter->indexOf(name)); }

std::string GlyphPicker::glyph() const {
  const auto index = m_grid->selectedIndex();
  return index && *index < m_adapter->itemCount() ? m_adapter->nameAt(*index) : std::string{};
}

void GlyphPicker::setOnGlyphChanged(std::function<void(const std::string&)> callback) {
  m_onGlyphChanged = std::move(callback);
}

InputArea* GlyphPicker::primaryInputArea() const noexcept { return m_search->inputArea(); }

void GlyphPicker::applyFilter() {
  const auto selected = glyph();
  const auto category = m_category->selectedIndex();
  // The indices change meaning with the filter, so drop the old one without reporting it.
  auto onChanged = std::exchange(m_onGlyphChanged, nullptr);
  m_grid->setSelectedIndex(std::nullopt);
  m_adapter->filter(m_search->value(), category == 0 ? std::string_view{} : m_adapter->categories()[category - 1]);
  m_grid->notifyDataChanged();
  m_grid->scrollView().setScrollOffset(0.0F);
  setGlyph(selected);
  m_onGlyphChanged = std::move(onChanged);
  if (m_onGlyphChanged && glyph() != selected) {
    m_onGlyphChanged({});
  }
}

bool GlyphPicker::moveSelection(std::uint32_t sym) {
  const auto count = m_adapter->itemCount();
  if (count == 0) {
    return false;
  }
  const auto current = m_grid->selectedIndex();
  auto next = current.value_or(0);
  if (KeySymbol::isUp(sym) || KeySymbol::isDown(sym)) {
    next = current ? m_grid->verticalIndex(next, KeySymbol::isUp(sym) ? -1 : 1) : next;
  } else if (KeySymbol::isLeft(sym) || KeySymbol::isRight(sym)) {
    const bool back = KeySymbol::isLeft(sym) != Style::rtl();
    next = !current ? next : back ? next - std::min<std::size_t>(next, 1) : std::min(next + 1, count - 1);
  } else {
    return false;
  }
  m_grid->setSelectedIndex(next);
  return true;
}
