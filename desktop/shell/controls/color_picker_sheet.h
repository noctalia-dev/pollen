#pragma once

#include "ui/controls/color_picker.h"
#include "ui/controls/flex.h"

#include <functional>
#include <string_view>

class InputArea;
class Label;

// Title + ColorPicker + Cancel/Apply row — reusable chrome for dialogs or embedded UIs.
class ColorPickerSheet : public Flex {
public:
  explicit ColorPickerSheet(float chromeScale);

  ColorPicker* colorPicker() noexcept { return m_picker; }
  InputArea* initialFocusArea() const noexcept;

  void setTitle(std::string_view title);
  void setPickerColumnWidth(float width);

  void setOnCancel(std::function<void()> callback) { m_onCancel = std::move(callback); }
  void setOnApply(std::function<void(const Color&)> callback) { m_onApply = std::move(callback); }

  static float preferredDialogWidth(float scale);
  static float preferredDialogHeight(float dialogWidth, float scale);

private:
  float m_chromeScale = 1.0F;
  Label* m_title = nullptr;
  ColorPicker* m_picker = nullptr;
  std::function<void()> m_onCancel;
  std::function<void(const Color&)> m_onApply;
};
