#pragma once

#include "catalog/catalog.h"

#include <functional>
#include <memory>

class Button;
class Select;

namespace pollen {
  class Dialogs;
  class Model;

  namespace parts {
    // Opens the font picker. The button names the font in its own typeface.
    std::unique_ptr<Button> fontFamilyControl(
        Dialogs& dialogs, const Model& model, const Setting& field, float width, bool active,
        const std::function<void(Value)>& onChange
    );
    std::unique_ptr<Select> fontWeightControl(
        const Model& model, const Setting& field, float width, bool active, std::function<void(Value)> onChange
    );
  } // namespace parts
} // namespace pollen
