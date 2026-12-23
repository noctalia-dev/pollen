#include "scripting/runtime/script_result_merge.h"

#include <optional>

namespace scripting {

  void mergePatch(ScriptPatch& dest, const ScriptPatch& src) {
    const auto take = []<typename T>(std::optional<T>& field, const std::optional<T>& newer) {
      if (newer.has_value()) {
        field = newer;
      }
    };
    take(dest.text, src.text);
    take(dest.glyph, src.glyph);
    take(dest.image, src.image);
    take(dest.tooltip, src.tooltip);
    take(dest.fontFamily, src.fontFamily);
    take(dest.fontBaseline, src.fontBaseline);
    take(dest.textColor, src.textColor);
    take(dest.glyphColor, src.glyphColor);
    take(dest.visible, src.visible);
    take(dest.updateIntervalMs, src.updateIntervalMs);
    take(dest.label, src.label);
    take(dest.iconOn, src.iconOn);
    take(dest.iconOff, src.iconOff);
    take(dest.active, src.active);
    take(dest.enabled, src.enabled);
    take(dest.launcherResults, src.launcherResults);
    take(dest.uiTree, src.uiTree);
    take(dest.wantsSecondTicks, src.wantsSecondTicks);
    take(dest.needsFrameTick, src.needsFrameTick);
  }

  void mergeResult(ScriptResult& dest, const ScriptResult& src) {
    mergePatch(dest.patch, src.patch);
    if (src.patch.requestClose.has_value()) {
      dest.patch.requestClose = src.patch.requestClose;
    }
    dest.sideEffects.insert(dest.sideEffects.end(), src.sideEffects.begin(), src.sideEffects.end());
    dest.ok = dest.ok && src.ok;
    dest.timedOut = dest.timedOut || src.timedOut;
    if (!src.error.empty()) {
      dest.error = src.error;
    }
    if (src.hasOnIpcKnown) {
      dest.hasOnIpc = src.hasOnIpc;
      dest.hasOnIpcKnown = true;
    }
    if (src.modulePathsKnown) {
      dest.modulePathsKnown = true;
      dest.modulePaths = src.modulePaths;
    }
    dest.unhealthy = dest.unhealthy || src.unhealthy;
  }

} // namespace scripting
