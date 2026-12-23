#pragma once

#include "render/text/text_font.h"
#include "scripting/ui/control_events.h"
#include "scripting/ui/controls/control_context.h"
#include "ui/palette.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

class Flex;
class Node;
class Renderer;
class DragDropController;

namespace ui {

  struct UiTreeNode;

  // Maps a declarative UiTreeNode tree onto a retained tree of lib/ui/controls/.
  // The single place plugin UI intent becomes controls: plugin code never sees a
  // Node. Diffs against the previous tree: children matched by `key` when set,
  // else by position+type; a matched control is updated in place, a mismatch
  // replaces the subtree. Mutates the scene graph, so callers must run it in the
  // Layout phase (e.g. from a doLayout hook).
  class UiTreeReconciler {
  public:
    UiTreeReconciler();
    ~UiTreeReconciler();

    UiTreeReconciler(const UiTreeReconciler&) = delete;
    UiTreeReconciler& operator=(const UiTreeReconciler&) = delete;

    void setCallbackSink(ControlEvents::Sink sink) { m_events.setSink(std::move(sink)); }
    void setPathResolver(decltype(ControlContext::pathResolver) resolver) {
      m_context.pathResolver = std::move(resolver);
    }
    void setFocusRequestSink(decltype(ControlContext::requestFocus) sink) { m_context.requestFocus = std::move(sink); }
    // Content scale multiplied into size-like props (gaps, sizes, radii).
    void setScale(float scale);
    // Additional multiplier applied only to text sizes.
    void setFontScale(float scale) { m_context.fontScale = scale; }
    // Host text defaults for label/glyph props the tree leaves unset, so
    // declarative text matches the host's imperative text (e.g. the bar's
    // per-widget font). The size is unscaled; setScale() and setFontScale() apply to it.
    void setTextDefaults(TextFont font) { m_context.defaultFont = std::move(font); }
    // Host colors for labels and glyphs whose tree nodes leave color unset.
    void setColorDefaults(const ColorSpec& labelColor, const ColorSpec& glyphColor) {
      m_context.defaultLabelColor = labelColor;
      m_context.defaultGlyphColor = glyphColor;
    }
    // Compact control chrome for space-tight hosts (bar widgets): buttons drop
    // the settings-tier min-height/padding and hug their content instead.
    void setCompactControls(bool compact) { m_context.compactControls = compact; }
    void setDragDropEnabled(bool enabled);
    void setDragDropOverlayRoot(Node* root);
    // Abort an in-progress drag (preview removed, source restored, no drop
    // callback) while keeping the retained tree and overlay wiring. For a host
    // that is about to discard or hide its tree without tearing the scene down.
    void cancelDragDrop();

    // Reconciles `tree` as the single child of `host`. Props are (re)applied on
    // every call; setters are change-checked, and the scale may differ between
    // passes. Returns true when the retained structure changed.
    bool reconcile(Flex& host, const UiTreeNode& tree, Renderer& renderer);

    // Drops all retained slot state. Call when the host tree was destroyed and
    // rebuilt out from under the reconciler (e.g. a panel whose scene is torn
    // down on close and recreated on the next open); the retained Node* would
    // otherwise dangle. The next reconcile() rebuilds from scratch.
    void reset();

  private:
    struct Slot;

    bool
    syncChildren(Node& parent, std::vector<Slot>& slots, const std::vector<UiTreeNode>& desired, Renderer& renderer);
    // Whether the retained control can take the node in place, without a rebuild.
    bool canReuse(const Slot& slot, const UiTreeNode& desired) const;
    // Whether the slot or one of its descendants holds `node`. False for a null node.
    static bool subtreeContains(const Slot& slot, const Node* node);
    // Scroll revealKey. Runs after the scroll's children reconcile, since the key
    // names one of them.
    void syncScrollReveal(Slot& slot, const UiTreeNode& desired);
    static const Slot* findKeyedSlot(const std::vector<Slot>& slots, const std::string& key);

    ControlEvents m_events;
    bool m_dragDropEnabled = false;
    std::unique_ptr<DragDropController> m_dragDropController;
    ControlContext m_context;
    std::vector<Slot> m_rootSlots;
  };

} // namespace ui
