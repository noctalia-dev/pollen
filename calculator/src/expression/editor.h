#pragma once

#include "mode_picker.h"

#include <optional>
#include <string>
#include <string_view>

class Input;
struct KeyboardEvent;

namespace calc {
  class ExpressionEditor {
  public:
    explicit ExpressionEditor(std::string decimalPoint);
    // A consumed keystroke has no value. An empty value still goes to the text input.
    std::optional<std::string> keyValue(Input& input, const KeyboardEvent& event, int base);
    void resetPrefix() { m_ansPrefix = AnsPrefix::None; }
    bool prepareInsertion(Input& input, std::string_view text, bool accepted) const;
    void insert(Input& input, const std::string& key, bool accepted) const;

    Mode mode = Mode::Basic;
    const std::string decimal;

  private:
    void negate(Input& input, bool accepted) const;
    void applyFunction(Input& input, const std::string& key, bool accepted) const;
    enum class AnsPrefix { None, A, An };
    AnsPrefix m_ansPrefix = AnsPrefix::None;
  };
} // namespace calc
