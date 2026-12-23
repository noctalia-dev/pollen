#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

struct lua_State;
struct Color;

namespace scripting {

  struct ApiModuleContext;

  // Theme colors and the color picker dialog.
  class ColorApi {
  public:
    // Runs on the main thread. `color` is nullopt when the picker was dismissed.
    using PickerResultHandler =
        std::function<void(std::uint64_t hostId, int callbackRef, std::optional<std::string> color)>;

    explicit ColorApi(ApiModuleContext& context) : m_context(context) {}

    void bindTo(lua_State* L);
    void setPickerResultHandler(PickerResultHandler handler) { m_pickerResultHandler = std::move(handler); }

    // False while a picker of this entry is already open.
    [[nodiscard]] bool openPicker(const Color& initialColor, int callbackRef);
    bool hasPickerCallback(int callbackRef) const { return m_pickerCallback == callbackRef; }
    bool callPickerCallback(int callbackRef, const std::optional<std::string>& color, std::chrono::milliseconds budget);

  private:
    ApiModuleContext& m_context;
    std::optional<int> m_pickerCallback;
    PickerResultHandler m_pickerResultHandler;
  };

} // namespace scripting
