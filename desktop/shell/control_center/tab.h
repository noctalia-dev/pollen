#pragma once

#include "core/ui_phase.h"
#include "ui/style.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

class Button;
class Collapsible;
class Flex;
class Label;
class Node;
class Renderer;
class ScrollView;
class Slider;
class Spinner;
class Toggle;
struct UPowerDeviceInfo;

namespace ui {
  struct LabelProps;
}

namespace control_center {

  // Shared logical sizes. Each host applies its content scale once.
  inline constexpr float kBaseWidth = 700.0F;
  // Bluetooth and Network list short names, so they use a narrower view.
  inline constexpr float kConnectionsWidth = kBaseWidth - 3 * Style::controlHeightLg;
  // Side gutter of every view, on top of the panel padding.
  inline constexpr float kViewInset = Style::spaceXs;
  inline constexpr float kCompactTextGap = Style::spaceXs * 0.5F;
  inline constexpr float kActionGlyphSize = Style::baseGlyphSize * 1.25F;
  inline constexpr float kRowGlyphSize = Style::controlHeightLg * 0.5F;
  inline constexpr float kBadgeFontSize = Style::fontSizeMini * 0.9F;
  inline constexpr float kLevelLabelWidth = Style::fontSizeBody * 3.25F;
  inline constexpr float kSliderThumbSize = Style::sliderThumbSize * 0.75F;
  inline constexpr float kSliderTrackHeight = Style::sliderTrackHeight * 2.0F / 3.0F;
  inline constexpr float kMinPanelHeight = Style::controlHeightLg * 6;

  std::string deviceDisplayName(const UPowerDeviceInfo& info);
  std::unique_ptr<Button>
  iconButton(float scale, std::string glyph, std::function<void()> action, Button** out = nullptr);
  std::unique_ptr<Flex> levelLabels(float scale, ui::LabelProps title, ui::LabelProps subtitle);
  std::unique_ptr<Label> levelPercent(float scale, Label** out);
  std::unique_ptr<Slider> levelSlider(
      float scale, Slider** out, double maximum, std::function<void(double)> onChange,
      std::function<void()> onDragEnd = {}
  );
  void configureHeaderButton(Button& button, float scale);
  void applySectionCardStyle(Flex& card, float scale = 1.0F, float fillOpacity = 1.0F);
  Label* addTitle(Flex& parent, const std::string& text, float scale = 1.0F);

  // Card header row: a card-title-styled label (flexGrow) ready for trailing
  // controls appended by the caller. Used for titled group cards.
  std::unique_ptr<Flex> makeCardHeaderRow(const std::string& title, float scale = 1.0F);

  struct RadioControls {
    Toggle* power = nullptr;
    Spinner* spinner = nullptr;
    Button* rescan = nullptr;

    std::unique_ptr<Flex>
    create(float scale, bool powered, std::function<void(bool)> onChange, std::function<void()> onScan);
    void sync(bool powered, bool enabled, bool scanning);
  };

  // Shared list layout for Bluetooth devices and Wi-Fi networks.
  inline constexpr float kDisclosureWidth = Style::fontSizeBody + Style::spaceXs;
  std::unique_ptr<Flex> makeConnectionGroup(std::unique_ptr<Flex> header, float scale);
  void applyExpandableRowStyle(Collapsible& row, float scale);
  std::unique_ptr<Flex> makeExpandableRowHeader(float scale);
  std::unique_ptr<Flex> makeExpandableRowBody(float scale);
  // One body line: caption label on the left, control on the right.
  std::unique_ptr<Flex> makeExpandableRowDetail(const std::string& label, std::unique_ptr<Node> control, float scale);
  std::unique_ptr<Button>
  makeRowActionButton(std::string text, float scale, std::function<void()> onClick, Button** out = nullptr);
  std::unique_ptr<Flex> makeForgetRow(float scale, std::function<void()> onForget);

  struct EmptyState {
    const char* glyph;
    std::string title;
    std::string detail;
    std::string action;
    std::function<void()> onAction;
  };
  // Centered icon and message for a list without rows, with an optional button.
  std::unique_ptr<Flex> makeEmptyState(EmptyState state, float scale);

} // namespace control_center

class Tab {
public:
  virtual ~Tab() = default;

  // Creates and returns the tab's root Flex container.
  // The returned node is owned by the caller (added to m_tabBodies).
  // Implementations may cache a raw pointer to it for later use.
  virtual std::unique_ptr<Flex> create() = 0;

  // Optional trailing header actions shown in the shared control-center header
  // while this tab is active.
  virtual std::unique_ptr<Flex> createHeaderActions();

  // The host can fit a list to its measured rows while keeping the surrounding controls in place.
  virtual const ScrollView* sizingScroll() const noexcept { return nullptr; }
  virtual float scrollContentHeight() const noexcept;

  // Called by ControlCenterPanel::layout() with the available content dimensions.
  void layout(Renderer& renderer, float contentWidth, float bodyHeight) {
    UiPhaseScope layoutPhase(UiPhase::Layout);
    doLayout(renderer, contentWidth, bodyHeight);
  }

  // Called by ControlCenterPanel::update() every frame.
  void update(Renderer& renderer) {
    UiPhaseScope updatePhase(UiPhase::Update);
    doUpdate(renderer);
  }

  // Called every Wayland frame callback with elapsed milliseconds. Default is a no-op.
  // Tabs override this to advance per-frame animations independently of data arrival.
  // Runs with the panel's render target current, so GPU uploads are allowed.
  virtual void onFrameTick(float deltaMs, Renderer& renderer) {
    (void)deltaMs;
    (void)renderer;
  }

  // Called when the tab becomes visible or hidden.
  virtual void setActive(bool active) { (void)active; }

  // Called when the panel closes. Null out all raw pointers to freed nodes.
  virtual void onClose() {}

  // Allows a tab to close transient UI (menus/popovers) when external empty
  // chrome areas are clicked.
  virtual bool dismissTransientUi() { return false; }

  // Key presses offered to the active tab before panel-level navigation; return true to consume.
  virtual bool handleKey(std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit) {
    (void)sym;
    (void)modifiers;
    (void)pressed;
    (void)preedit;
    return false;
  }

  void setContentScale(float scale) noexcept { m_contentScale = scale; }
  void setPanelCardOpacity(float opacity) noexcept {
    const float clamped = std::clamp(opacity, 0.0F, 1.0F);
    if (m_panelCardOpacity == clamped) {
      return;
    }
    m_panelCardOpacity = clamped;
    onPanelCardOpacityChanged(clamped);
  }

protected:
  float contentScale() const noexcept { return m_contentScale; }
  float panelCardOpacity() const noexcept { return m_panelCardOpacity; }
  float scaled(float value) const noexcept { return value * m_contentScale; }
  virtual void onPanelCardOpacityChanged(float opacity) { (void)opacity; }
  virtual void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
    (void)renderer;
    (void)contentWidth;
    (void)bodyHeight;
  }
  virtual void doUpdate(Renderer& renderer) { (void)renderer; }

private:
  float m_contentScale = 1.0F;
  float m_panelCardOpacity = 1.0F;
};
