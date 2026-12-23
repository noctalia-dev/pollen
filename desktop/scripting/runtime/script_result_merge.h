#pragma once

#include "scripting/script_runtime_types.h"

namespace scripting {

  // Overwrites the fields `src` sets. One-shot requests (launcherQuery, requestClose) are not carried over.
  void mergePatch(ScriptPatch& dest, const ScriptPatch& src);

  // Folds a later call's result into `dest`, so several calls report as one. A close request carries over, but a
  // launcher query does not: provider scripts also load on a hot reload, which must not replace what the user is
  // typing.
  void mergeResult(ScriptResult& dest, const ScriptResult& src);

} // namespace scripting
