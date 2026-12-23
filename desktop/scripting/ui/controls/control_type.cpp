#include "scripting/ui/controls/control_type.h"

#include <algorithm>

namespace ui {

  const ControlType* findControlType(std::string_view name) {
    for (const auto family : {containerControls(), displayControls(), inputControls(), pixelStreamControls()}) {
      if (const auto it = std::ranges::find(family, name, &ControlType::name); it != family.end()) {
        return &*it;
      }
    }
    return nullptr;
  }

} // namespace ui
