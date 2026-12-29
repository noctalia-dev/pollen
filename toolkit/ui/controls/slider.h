#pragma once

#include "ui/controls/flex.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <functional>
#include <optional>
#include <string_view>

class Glyph;
class InputArea;
class Label;
class RectNode;

class Slider : public Flex {
public:
  Slider();

  void setRange(double minValue, double maxValue);
  void setStep(double step);
  void setValue(double value);
  void setEnabled(bool enabled);
  void setTrackHeight(float height);
  void setThumbSize(float size);
  // An empty name restores the standard thumb.
  void setThumbGlyph(std::string_view name);
  void setControlHeight(float height);
  // Paint a full-height bar without a thumb, filled like a selected ui::splitButton(). Its icon sits in the leading
  // square and its text at the far end, which is square to join ui::splitDetails(). Call once.
  void setFilled(float scale);
  // Filled style only.
  void setGlyph(std::string_view name);
  void setText(std::string_view text);
  // Filled style only: an inactive fill is neutral while the slider stays usable, as for a muted volume.
  void setFillActive(bool active);
  // Filled style only: opacity of the track.
  void setSurfaceOpacity(float opacity);
  void setWheelAdjustEnabled(bool enabled);
  void setOnValueChanged(std::function<void(double)> callback);
  void setOnDragEnd(std::function<void()> callback);

  double value() const noexcept { return m_value; }
  double minValue() const noexcept { return m_min; }
  double maxValue() const noexcept { return m_max; }
  bool enabled() const noexcept { return m_enabled; }
  bool dragging() const noexcept;
  InputArea* inputArea() const noexcept { return m_inputArea; }

private:
  void doLayout(Renderer& renderer) override;
  LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override;
  void doArrange(Renderer& renderer, const LayoutRect& rect) override;
  void updateFromLocalX(float x);
  void updateGeometry();
  void applyVisualState();
  void applyFilledState(Interaction state, bool focused);
  float trackInset() const noexcept { return m_filledScale ? 0.0F : Style::sliderHorizontalPadding; }
  float normalizedValue() const noexcept;
  double snapped(double value) const noexcept;

  RectNode* m_track = nullptr;
  Node* m_fillClip = nullptr;
  RectNode* m_fill = nullptr;
  RectNode* m_thumb = nullptr;
  Glyph* m_thumbGlyph = nullptr;
  InputArea* m_inputArea = nullptr;
  Signal<>::ScopedConnection m_roundingConn;

  std::function<void(double)> m_onValueChanged;
  std::function<void()> m_onDragEnd;

  double m_min = 0.0;
  double m_max = 100.0;
  double m_step = 1.0;
  double m_value = 50.0;
  bool m_enabled = true;
  bool m_wheelAdjustEnabled = true;
  std::optional<float> m_filledScale;
  Glyph* m_glyph = nullptr;
  Label* m_label = nullptr;
  bool m_fillActive = true;
  float m_surfaceOpacity = 1.0F;
  float m_trackHeight = Style::sliderTrackHeight;
  float m_thumbSizePx = Style::sliderThumbSize;
  float m_controlHeightPx = Style::controlHeight;
};
