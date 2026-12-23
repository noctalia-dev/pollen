#pragma once

#include <functional>
#include <optional>
#include <string>

struct GlyphPickerDialogOptions {
  std::string initialGlyph;
  std::string title;
};

class GlyphPickerDialogPresenter {
public:
  virtual ~GlyphPickerDialogPresenter() = default;

  [[nodiscard]] virtual bool openGlyphPicker() = 0;
  virtual void closeGlyphPickerWithoutResult() = 0;
};

class GlyphPickerDialog {
public:
  using CompletionCallback = std::function<void(std::optional<std::string>)>;

  static void setPresenter(GlyphPickerDialogPresenter* presenter) noexcept;
  [[nodiscard]] static bool open(GlyphPickerDialogOptions options, CompletionCallback callback);
  static void complete(const std::string& glyph);
  static void cancelIfPending();

  static const GlyphPickerDialogOptions& currentOptions();
};
