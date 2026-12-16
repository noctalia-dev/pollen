#pragma once

#include "catalog.h"
#include "ui/controls/box.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/glyph.h"
#include "ui/controls/label.h"
#include "ui/palette.h"

#include <memory>
#include <utility>

namespace pollen::parts {
  inline auto text(
      std::string_view content, float size = 14, ColorRole role = ColorRole::OnSurface,
      FontWeight weight = FontWeight::Normal, int lines = 1
  ) {
    auto label = std::make_unique<Label>();
    label->setText(content);
    label->setFontSize(size);
    label->setFontWeight(weight);
    label->setColor(colorSpecFromRole(role));
    label->setMaxLines(lines);
    return label;
  }
  inline auto icon(std::string_view name, float size = 20, ColorRole role = ColorRole::Primary) {
    auto glyph = std::make_unique<Glyph>();
    glyph->setGlyph(name);
    glyph->setGlyphSize(size);
    glyph->setColor(colorSpecFromRole(role));
    return glyph;
  }
  inline auto column(float gap = 8) {
    auto f = std::make_unique<Flex>();
    f->setDirection(FlexDirection::Vertical);
    f->setAlign(FlexAlign::Stretch);
    f->setGap(gap);
    return f;
  }
  inline auto row(float gap = 10) {
    auto f = std::make_unique<Flex>();
    f->setDirection(FlexDirection::Horizontal);
    f->setAlign(FlexAlign::Center);
    f->setGap(gap);
    return f;
  }
  inline auto card(float padding = 16, float gap = 10) {
    auto f = column(gap);
    f->setPadding(padding);
    f->setRadius(10);
    f->setFill(colorSpecFromRole(ColorRole::SurfaceContainerLow));
    f->setBorder(colorSpecFromRole(ColorRole::OutlineVariant, 0.32F), 1);
    return f;
  }
  inline auto button(
      std::string_view title, std::string_view glyph, std::function<void()> fn,
      ButtonVariant variant = ButtonVariant::Ghost, float height = 38
  ) {
    auto b = std::make_unique<Button>();
    if (!title.empty()) {
      b->setText(title);
      b->setFontSize(14);
    } else {
      // setFontSize creates a label whose gap shifts a lone glyph off center.
      b->setPadding(0);
      b->setSize(height, height);
    }
    if (!glyph.empty()) {
      b->setGlyph(glyph);
      b->setGlyphSize(title.empty() ? 18 : 14);
    }
    b->setControlHeight(height);
    b->setVariant(variant);
    b->setStyleRadius(7);
    b->setOnClick(std::move(fn));
    b->setTabStop(true);
    return b;
  }
  inline auto box(Color color, float w, float h, float radius = 0) {
    auto b = std::make_unique<Box>();
    b->setFill(color);
    b->setRadius(radius);
    b->setSize(w, h);
    return b;
  }
  template <class T> T* place(Node& parent, std::unique_ptr<T> child, float x, float y) {
    child->setPosition(x, y);
    auto* ptr = child.get();
    parent.addChild(std::move(child));
    return ptr;
  }
  inline void spacer(Flex& f) {
    auto b = box(clearColor(), 1, 1);
    b->setFlexGrow(1);
    f.addChild(std::move(b));
  }
  inline auto dividerLine(float width, float height = 1) {
    return box(withAlpha(palette.outlineVariant, .22F), width, height);
  }
  inline void divider(Flex& f) { f.addChild(dividerLine(1)); }
  inline std::string selected(const Model& m, std::string_view id) { return std::get<std::string>(m.get(id)); }
  inline bool enabled(const Model& m, std::string_view id) { return std::get<bool>(m.get(id)); }
  inline std::unique_ptr<Flex> copyBlock(std::string_view title, std::string_view subtitle, float titleSize = 15) {
    auto copy = column(5);
    copy->addChild(text(title, titleSize, ColorRole::OnSurface, FontWeight::SemiBold, 0));
    if (!subtitle.empty()) {
      copy->addChild(text(subtitle, 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0));
    }
    copy->setFlexGrow(1);
    return copy;
  }

} // namespace pollen::parts
