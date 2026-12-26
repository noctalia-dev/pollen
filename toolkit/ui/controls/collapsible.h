#pragma once

#include "ui/controls/flex.h"
#include "ui/style.h"

#include <cstdint>
#include <functional>
#include <memory>

class Glyph;
class InputArea;

class Collapsible : public Flex {
public:
  Collapsible();

  void setHeader(std::unique_ptr<Node> header, bool centered = false);
  // Always visible below the header, outside its click target.
  void setSummary(std::unique_ptr<Node> summary);
  void setBody(std::unique_ptr<Node> body);
  // Drawn behind the summary and body, from `top` below the header. Stretches with the animation.
  void setSurface(std::unique_ptr<Node> surface, float top);
  void setExpanded(bool expanded);
  void setExpandedImmediate(bool expanded);
  void setScale(float scale);
  // Header row padding, scaled with setScale(). Defaults to the card-style inset.
  void setHeaderPadding(float vertical, float horizontal);
  // For section titles: no inset, and hover and focus show on the chevron instead of the whole row.
  void setFlushHeader();
  // Fires when the header toggles the section, not when the state is set programmatically.
  void setOnToggle(std::function<void(bool expanded)> callback);

  bool expanded() const noexcept { return m_expanded; }
  InputArea* headerInput() const noexcept { return m_headerInput; }

private:
  void toggleFromInput();
  void refreshHeader();
  void applyExpandedProgress(float t);
  void doLayout(Renderer& renderer) override;
  LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override;
  void doArrange(Renderer& renderer, const LayoutRect& rect) override;

  Flex* m_headerRow = nullptr;
  Node* m_userHeader = nullptr;
  Node* m_summary = nullptr;
  Node* m_surface = nullptr;
  float m_surfaceTop = 0.0F;
  Flex* m_chevronButton = nullptr;
  Glyph* m_chevron = nullptr;
  InputArea* m_headerInput = nullptr;
  Node* m_clipContainer = nullptr;
  Node* m_bodyNode = nullptr;

  std::function<void(bool)> m_onToggle;
  std::uint32_t m_animId = 0;
  float m_expandProgress = 0.0F;
  float m_clipHeight = 0.0F;
  float m_bodyNaturalHeight = 0.0F;
  float m_scale = 1.0F;
  float m_headerPaddingV = 0.0F;
  float m_headerPaddingH = Style::spaceMd;
  bool m_flushHeader = false;
  bool m_expanded = false;
};
