#pragma once

#include "ui/controls/flex.h"

#include <functional>
#include <string>
#include <string_view>

class Button;
class GlyphPicker;
class InputArea;
class Label;

class PlaceIconDialog : public Flex {
public:
  PlaceIconDialog(
      std::string_view initialGlyph, const std::function<void(std::string)>& submit, std::function<void()> cancel
  );

  InputArea* initialFocusArea() const noexcept;
  void setEnabled(bool enabled);
  void showError(std::string_view message);

protected:
  LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override;

private:
  GlyphPicker* m_picker = nullptr;
  Label* m_selectedName = nullptr;
  Button* m_applyButton = nullptr;
  Button* m_resetButton = nullptr;
};
