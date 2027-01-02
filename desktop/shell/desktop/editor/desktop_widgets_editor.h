#pragma once

#include "core/files/file_chooser.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_dispatcher.h"
#include "shell/desktop/desktop_widget_factory.h"
#include "shell/dialogs/layer_popup_host.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select_dropdown_popup.h"
#include "ui/signal.h"
#include "wayland/layer_surface.h"

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace control_center {
  class HomeEditor;
}

class Bar;
class Box;
class Button;
class ConfigService;
class InputArea;
class RenderContext;
class Wallpaper;
class WallpaperNode;
class WaylandConnection;
struct KeyboardEvent;
struct PointerEvent;
struct WaylandOutput;
struct wl_output;
struct wl_surface;

class DesktopWidgetsEditor {
public:
  ~DesktopWidgetsEditor();
  void initialize(const DesktopWidgetServices& services);
  void setExitRequestedCallback(std::function<void(bool)> callback);

  enum class Mode { Desktop, Bars, ControlCenter };
  void setMode(Mode mode);
  void open(const DesktopWidgetsConfig& snapshot);
  const HomeLayoutEdits& homeEdits() const { return m_homeEdits; }
  const DesktopWidgetsConfig& snapshot() const noexcept { return m_snapshot; }
  const DesktopWidgetsConfig& original() const noexcept { return m_original; }
  void close();
  bool isOpen() const noexcept { return m_session != nullptr; }
  void showSaveError(std::string error);
  void refreshWidgets();

  bool onPointerEvent(const PointerEvent& event);
  void onKeyboardModifiers(std::uint32_t modifiers);
  bool onKeyboardEvent(const KeyboardEvent& event);
  std::optional<LayerPopupParentContext> popupParentContextForSurface(wl_surface* surface) const;
  std::optional<LayerPopupParentContext> fallbackPopupParentContext() const;
  void onOutputChange();
  void onSecondTick();
  bool wantsSecondTicks() const;
  void requestUpdate();
  void requestLayout();
  void requestRedraw();

  void applySettingChange(
      const std::string& profile, const std::string& id, const std::string& key, WidgetSettingValue value,
      bool rebuildInspector
  );
  void resetSelectedWidgetSettings();
  void choosePath(const std::string& key, FileChooser::Options options);
  void chooseColor(const std::string& key, const std::string& value);
  void chooseGlyph(const std::string& key, const std::string& value);

private:
  enum class DragMode : std::uint8_t { None, Move, Scale, Rotate, Lasso, ToolbarMove, InspectorMove };

  struct EditorWidgetView {
    std::unique_ptr<DesktopWidget> widget;
    InputArea* transformNode = nullptr;
    float canvasScale = 1.0F;
    float intrinsicWidth = 0.0F;
    float intrinsicHeight = 0.0F;
    float cx = 0.0F;
    float cy = 0.0F;
  };

  struct SelectionBorder {
    Node* transform = nullptr;
    Box* shadow = nullptr;
    Box* border = nullptr;
    void build(Node& root);
    void position(const EditorWidgetView& view);
  };

  enum class ToolbarMenu { Closed, Profiles, Create, Duplicate, Rename, Delete, More };

  struct OverlaySurface {
    static constexpr float kEdgeClearance = 68.0F;
    ~OverlaySurface();
    void clearScene();
    void syncWallpaper(const DesktopWidgetsEditor& editor);
    void rebuild(DesktopWidgetsEditor& editor);
    void buildSelection(DesktopWidgetsEditor& editor);
    void buildToolbar(DesktopWidgetsEditor& editor);
    void buildBarLabels(DesktopWidgetsEditor& editor);
    void setToolbarMenu(ToolbarMenu menu);
    bool wantsSecondTicks() const;

    std::string outputName;
    wl_output* output = nullptr;
    std::unique_ptr<LayerSurface> surface;
    AnimationManager animations;
    InputDispatcher inputDispatcher;
    std::unique_ptr<SelectDropdownPopup> selectPopup;
    ScrollViewState inspectorScroll;
    // Selecting a widget rebuilds its input area between clicks.
    std::string lastClickedWidget;
    std::uint32_t lastClickTime = 0;
    float lastClickX = 0.0F;
    float lastClickY = 0.0F;
    std::unique_ptr<Node> sceneRoot;
    std::unique_ptr<control_center::HomeEditor> home;
    bool sceneRebuildRequested = true;
    Box* wallpaperFill = nullptr;
    WallpaperNode* wallpaper = nullptr;
    std::unordered_map<std::string, EditorWidgetView> views;
    std::unordered_map<std::string, SelectionBorder> borders;
    Node* selectionFrame = nullptr;
    Box* rotationRing = nullptr;
    Box* rotationRingShadow = nullptr;
    InputArea* rotateArea = nullptr;
    std::array<Box*, 4> scaleHandles{};
    std::array<Box*, 4> scaleHandleShadows{};
    std::array<InputArea*, 4> scaleAreas{};
    Box* lassoBox = nullptr;
    Node* toolbar = nullptr;
    ToolbarMenu toolbarMenu = ToolbarMenu::Closed;
    InputArea* profileNameFocus = nullptr;
    float toolbarX = 0.0F;
    float toolbarY = 0.0F;
    bool toolbarMoved = false;
    Node* inspector = nullptr;
    Button* inspectorReset = nullptr;
    float inspectorX = 0.0F;
    float inspectorY = 0.0F;
    bool inspectorMoved = false;
    std::string inspectorWidgetId;
    std::string addWidgetType = "clock";
  };

  // The draft stays untouched until the drop, even when the target output changes mid-gesture.
  struct DragState {
    struct Member {
      DesktopWidgetState preview;
      float cx, cy, width, height, canvasScale;
    };
    DragMode mode = DragMode::None;
    std::string surfaceOutputName;
    float startSceneX = 0.0F;
    float startSceneY = 0.0F;
    float initialX = 0.0F;
    float initialY = 0.0F;
    bool lassoAdditive = false;
    std::string widgetId;
    std::size_t corner = 0;
    std::unordered_map<std::string, Member> members;

    const DesktopWidgetState& displayed(const DesktopWidgetState& state) const;
    void transform(DesktopWidgetsEditor& editor, const WaylandOutput& output, OverlaySurface& target, float x, float y);
    void selectLasso(DesktopWidgetsEditor& editor, OverlaySurface& target) const;
  };

  void syncEditing(bool open);
  void syncSurfaces();
  void createSurface(const WaylandOutput& output);
  void activateOutput(wl_output* output);
  void prepareFrame(OverlaySurface& surface, bool needsUpdate, bool needsLayout);
  void setUpWidget(OverlaySurface& surface, DesktopWidget& widget, const DesktopWidgetState& state);
  void applyViewState(EditorWidgetView& view, const DesktopWidgetState& state);
  void updateSelectionVisuals(OverlaySurface& surface);
  void addWidget(const std::string& outputName, const std::string& type);
  // The widget as the config files define it, or null for one added in the editor.
  const DesktopWidgetState* fileWidget(const std::string& name, const std::string& id) const;
  void removeSelectedWidget();
  void resetSelectedWidget();
  void toggleSelectedWidgetEnabled();
  void reorderSelectedWidget(bool front);
  void flipSelectedWidgets(bool horizontal);
  void cloneSelectedWidgets();
  void copySelectedWidgets();
  void pasteWidgets();
  void startToolbarDrag(const std::string& outputName);
  void startInspectorDrag(const std::string& outputName);
  void clampToolbarPosition(OverlaySurface& surface, float toolbarWidth, float toolbarHeight);
  void clampInspectorPosition(OverlaySurface& surface, float inspectorWidth, float inspectorHeight);
  void buildInspector(OverlaySurface& surface, Node& root, const DesktopWidgetState& selectedState);
  void buildProfileControls(OverlaySurface& surface, Node& menu);
  void buildWidgetChooser(OverlaySurface& surface, Node& menu);
  void buildPlacementControls(OverlaySurface& surface, Node& parent, const DesktopWidgetState& state);
  void openFileChooser(FileChooser::Options options, std::function<void(FileChooser::Result)> callback);
  void deferEditorMutation(std::function<void()> action);
  void requestExit(bool discard = false);
  void startDrag(DragMode mode, const std::string& widgetId, std::size_t corner = 0);
  void startLassoDrag(const std::string& outputName);
  void updateDrag();
  void finishDrag();
  OverlaySurface* findSurface(wl_surface* surface);
  const OverlaySurface* findSurface(wl_surface* surface) const;
  std::optional<LayerPopupParentContext> overlayPopupParentContext(const OverlaySurface& surface) const;
  OverlaySurface* findSurface(const std::string& outputName);
  OverlaySurface* findSurfaceForWidget(const std::string& widgetId);
  EditorWidgetView* findView(const std::string& id);
  DesktopWidgetState* findWidgetState(const std::string& id);
  const DesktopWidgetState* findWidgetState(const std::string& id) const;
  bool shouldSnap() const;
  float widgetContentScale() const;
  std::string nextWidgetId() const;
  float duplicateOffset() const;
  struct WidgetCopy {
    DesktopWidgetState state;
    float width, height;
  };
  std::vector<WidgetCopy> selectedWidgetTemplates();
  void insertWidgetCopies(std::vector<WidgetCopy> templates, float offset, const WaylandOutput* target);
  bool isWidgetSelected(const std::string& id) const;
  void clearSelection();
  void setSingleSelection(const std::string& id);
  void handleWidgetPress(const std::string& id);

  FileChooser m_fileChooser;
  bool m_choosingFile = false;
  WaylandConnection* m_wayland = nullptr;
  ConfigService* m_config = nullptr;
  RenderContext* m_renderContext = nullptr;
  Wallpaper* m_wallpaper = nullptr;
  Bar* m_bar = nullptr;
  ControlCenterPanel* m_controlCenter = nullptr;
  Mode m_mode = Mode::Desktop;
  HomeLayoutEdits m_homeEdits;
  std::function<void(bool)> m_setDesktopEditing;
  Signal<>::ScopedConnection m_wallpaperConnection;
  std::unique_ptr<DesktopWidgetFactory> m_factory;
  std::function<void(bool)> m_exitRequestedCallback;
  DesktopWidgetsConfig m_base;
  DesktopWidgetsConfig m_original;
  DesktopWidgetsConfig m_snapshot;
  std::optional<std::string> m_saveError;
  std::vector<std::unique_ptr<OverlaySurface>> m_surfaces;
  wl_output* m_activeOutput = nullptr;
  std::string m_selectedWidgetId;
  std::unordered_set<std::string> m_selectedWidgetIds;
  std::vector<WidgetCopy> m_widgetClipboard;
  std::size_t m_pasteCount = 0;
  DragState m_drag;
  bool m_shiftHeld = false;
  bool m_ctrlHeld = false;
  bool m_altHeld = false;
  float m_currentEventSceneX = 0.0F;
  float m_currentEventSceneY = 0.0F;
  bool m_inspectorOpen = false;
  std::shared_ptr<void> m_session;
};
