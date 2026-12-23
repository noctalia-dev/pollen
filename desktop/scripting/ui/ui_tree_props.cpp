#include "scripting/ui/ui_tree_props.h"

#include "core/log.h"
#include "render/core/color.h"

#include <charconv>
#include <string_view>

namespace ui {
  namespace {

    constexpr Logger kLog("ui-tree");

  } // namespace

  const double* numProp(const UiTreeNode& node, const char* key) {
    const auto it = node.props.find(key);
    return it != node.props.end() ? std::get_if<double>(&it->second) : nullptr;
  }

  const std::string* strProp(const UiTreeNode& node, const char* key) {
    const auto it = node.props.find(key);
    return it != node.props.end() ? std::get_if<std::string>(&it->second) : nullptr;
  }

  const bool* boolProp(const UiTreeNode& node, const char* key) {
    const auto it = node.props.find(key);
    return it != node.props.end() ? std::get_if<bool>(&it->second) : nullptr;
  }

  const std::vector<double>* arrayProp(const UiTreeNode& node, const char* key) {
    const auto it = node.props.find(key);
    return it != node.props.end() ? std::get_if<std::vector<double>>(&it->second) : nullptr;
  }

  const std::vector<std::string>* strArrayProp(const UiTreeNode& node, const char* key) {
    const auto it = node.props.find(key);
    return it != node.props.end() ? std::get_if<std::vector<std::string>>(&it->second) : nullptr;
  }

  const std::vector<UiOption>* optionProp(const UiTreeNode& node, const char* key) {
    const auto it = node.props.find(key);
    return it != node.props.end() ? std::get_if<std::vector<UiOption>>(&it->second) : nullptr;
  }

  const UiTreeNode* nodeProp(const UiTreeNode& node, const char* key) {
    const auto it = node.props.find(key);
    return it != node.props.end() ? std::get_if<UiTreeNode>(&it->second) : nullptr;
  }

  const std::string* callbackProp(const UiTreeNode& node, const char* key) {
    const std::string* name = strProp(node, key);
    return name != nullptr && !name->empty() ? name : nullptr;
  }

  void warnMistypedOptionalProp(const UiTreeNode& node, const char* key, const char* expected) {
    if (node.props.contains(key)) {
      kLog.warn(
          "ui tree: '{}' key '{}': prop '{}' expects {}; default used", node.type,
          node.key.empty() ? "<unkeyed>" : node.key, key, expected
      );
    }
  }

  std::optional<ColorSpec> parseColor(const UiTreeNode& node, const char* key) {
    const std::string* token = strProp(node, key);
    if (token == nullptr) {
      return std::nullopt;
    }
    std::string_view base = *token;
    float alpha = 1.0F;
    if (const auto slash = base.find('/'); slash != std::string_view::npos) {
      const std::string_view alphaText = base.substr(slash + 1);
      base = base.substr(0, slash);
      const auto* end = alphaText.data() + alphaText.size();
      if (const auto res = std::from_chars(alphaText.data(), end, alpha);
          res.ec != std::errc{} || res.ptr != end || alpha < 0.0F || alpha > 1.0F) {
        kLog.warn(
            "ui node '{}': invalid alpha '{}' in color '{}' for prop '{}' (expected 0.0-1.0)", node.type, alphaText,
            *token, key
        );
        return std::nullopt;
      }
    }
    if (auto role = colorRoleFromToken(base); role.has_value()) {
      return colorSpecFromRole(*role, alpha);
    }
    if (base.size() != token->size()) {
      kLog.warn("ui node '{}': alpha suffix requires a color role, got '{}' for prop '{}'", node.type, base, key);
      return std::nullopt;
    }
    Color fixed;
    if (tryParseHexColor(*token, fixed)) {
      return fixedColorSpec(fixed);
    }
    kLog.warn("ui node '{}': unknown color '{}' for prop '{}'", node.type, *token, key);
    return std::nullopt;
  }

  std::optional<ImageFit> parseImageFit(const UiTreeNode& node, std::string_view control) {
    const std::string* token = strProp(node, "fit");
    if (token == nullptr) {
      return std::nullopt;
    }
    if (*token == "contain") {
      return ImageFit::Contain;
    }
    if (*token == "cover") {
      return ImageFit::Cover;
    }
    if (*token == "stretch") {
      return ImageFit::Stretch;
    }
    kLog.warn("ui tree: {} has unknown fit '{}'", control, *token);
    return std::nullopt;
  }

  TextFont fontProp(const UiTreeNode& desired, TextFont font, float scale) {
    if (const auto it = desired.props.find("font"); it != desired.props.end()) {
      if (const auto* own = std::get_if<UiFont>(&it->second)) {
        font.size = own->size.value_or(font.size);
        font.weight = own->weight.value_or(font.weight);
        font.family = own->family.value_or(font.family);
        font.italic = own->italic.value_or(font.italic);
      } else {
        warnMistypedOptionalProp(desired, "font", "a table");
      }
    }
    font.size *= scale;
    return font;
  }

} // namespace ui
