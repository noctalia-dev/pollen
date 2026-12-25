#pragma once

#include "ui/controls/flex.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>

class Button;
class Label;
class Separator;
class SplitButton;

namespace ui {
  struct SplitButtonProps {
    SplitButton** out = nullptr;
    std::string glyph;
    float scale = 1.0F;
    bool showLabels = true;
    std::string detailTooltip;
    std::function<void()> onClick;
    std::function<void()> onRightClick;
    std::function<void()> onDetails;
  };

  // The trailing half that opens details, with its divider. Place it after a main control of the same height.
  struct SplitDetailsProps {
    Button** out = nullptr;
    Separator** divider = nullptr;
    float scale = 1.0F;
    float height = 0.0F;
    std::string tooltip;
    std::function<void()> onClick;
  };
  [[nodiscard]] std::unique_ptr<Button> splitDetails(SplitDetailsProps props);
  // Call after laying out a row of that width, to join both halves without a seam.
  void joinSplit(Renderer& renderer, Node& main, Button& details, Separator& divider, float width);
} // namespace ui

// The detail action stays usable even when the main action is unavailable.
class SplitButton final : public Flex {
public:
  explicit SplitButton(ui::SplitButtonProps props);

  Button& action() const noexcept { return *m_action; }
  Button* details() const noexcept { return m_details; }
  void setLabels(std::string_view title, std::string_view status);
  void setDetailsVisible(bool visible);
  void setState(bool enabled, bool selected, float surfaceOpacity = 1.0F);

private:
  void doLayout(Renderer& renderer) override;
  void doArrange(Renderer& renderer, const LayoutRect& rect) override;

  Separator* m_divider = nullptr;
  float m_scale = 1.0F;
  Button* m_action = nullptr;
  Button* m_details = nullptr;
  Label* m_title = nullptr;
  Label* m_status = nullptr;
};
