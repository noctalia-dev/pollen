#pragma once

#include "ui/controls/flex.h"

#include <functional>
#include <string>
#include <string_view>

class Button;
class GlyphPicker;
class InputArea;

// Title + GlyphPicker + Cancel/Apply row: reusable chrome for dialogs or embedded UIs.
class GlyphPickerSheet : public Flex {
public:
  GlyphPickerSheet(float chromeScale, std::string_view title);

  void setGlyph(std::string_view name);
  InputArea* initialFocusArea() const noexcept;

  void setOnCancel(std::function<void()> callback) { m_onCancel = std::move(callback); }
  void setOnApply(std::function<void(const std::string&)> callback) { m_onApply = std::move(callback); }

  static float preferredDialogWidth(float scale);
  static float preferredDialogHeight(float scale);

private:
  GlyphPicker* m_picker = nullptr;
  Button* m_applyButton = nullptr;
  std::function<void()> m_onCancel;
  std::function<void(const std::string&)> m_onApply;
};
