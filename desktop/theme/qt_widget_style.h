#pragma once

#include "pollen-desktop-ipc/qt.h"

#include <string_view>

namespace pollen::desktop::theme {
  ipc::qt::Choices qtWidgetStyles();
  void applyQtWidgetStyle(std::string_view selected);
} // namespace pollen::desktop::theme
