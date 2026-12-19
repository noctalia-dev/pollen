#pragma once

#include <string_view>

namespace lockscreen_login_box {

  constexpr std::string_view kWidgetType = "login_box";
  constexpr std::string_view kWidgetIdPrefix = "lockscreen-login-box@";

  constexpr std::string_view kLayoutKey = "layout";
  constexpr std::string_view kLayoutCompact = "compact";
  constexpr std::string_view kLayoutRegular = "regular";
  constexpr std::string_view kShowSessionButtonsKey = "show_session_buttons";
  constexpr std::string_view kShowMediaKey = "show_media";
  constexpr std::string_view kShowMediaControlsKey = "show_media_controls";
  constexpr std::string_view kShowWeatherKey = "show_weather";
  constexpr std::string_view kInputOpacityKey = "input_opacity";
  constexpr std::string_view kInputRadiusKey = "input_radius";
  constexpr std::string_view kCenterPasswordTextKey = "center_password_text";
  constexpr std::string_view kShowLoginButtonKey = "show_login_button";
  constexpr std::string_view kShowCapsLockKey = "show_caps_lock";
  constexpr std::string_view kShowKeyboardLayoutKey = "show_keyboard_layout";
  constexpr std::string_view kShowUnlockHintKey = "show_unlock_hint";
  constexpr std::string_view kShowPasswordRevealKey = "show_password_reveal";

} // namespace lockscreen_login_box
