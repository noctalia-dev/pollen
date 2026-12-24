#include "dialogs/dialog.h"

#include "ui/action_overlay.h"
#include "ui/ui_parts.h"

namespace pollen {
  using namespace parts;
  using parts::text;

  bool Dialog::editsDraft() const { return back || std::holds_alternative<DraftContent>(content); }

  bool Dialog::editor() const { return editsDraft() || std::holds_alternative<FormContent>(content); }

  std::unique_ptr<Box> dialogFrame(bool editor, float width, float height) {
    auto dialog = box(editor ? ColorRole::Surface : ColorRole::SurfaceContainerLow, width, height, Style::radiusXl);
    dialog->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
    return dialog;
  }

  Box* presentDialog(Node& root, std::unique_ptr<Box> dialog, int zIndex, std::function<void()> dismiss) {
    const float width = root.width(), height = root.height();
    const float x = (width - dialog->width()) * .5F, y = (height - dialog->height()) * .5F;
    auto overlay = box(ColorRole::Scrim, width, height);
    overlay->setFill(colorSpecFromRole(ColorRole::Scrim, .5F));
    overlay->setZIndex(zIndex);
    place(
        *overlay,
        ui::inputArea(
            {.width = width, .height = height, .onClick = [dismiss = std::move(dismiss)](const auto&) { dismiss(); }}
        ),
        0, 0
    );
    // Keeps clicks on empty parts of the dialog from dismissing it.
    place(
        *overlay, ui::inputArea({.width = dialog->width(), .height = dialog->height(), .onClick = [](const auto&) {}}),
        x, y
    );
    place(*overlay, std::move(dialog), x, y);
    return place(root, std::move(overlay), 0, 0);
  }

  void addSaveActions(
      Flex& footer, std::string_view label, std::string_view hint, std::function<void()> save,
      std::function<void()> cancel
  ) {
    footer.addChild(ui::spacer());
    footer.addChild(
        button(i18n::tr("common.cancel"), "", std::move(cancel), ButtonVariant::Outline, Style::controlHeight)
    );
    const bool enabled = static_cast<bool>(save);
    auto apply = button(label, "check", std::move(save), ButtonVariant::Primary, Style::controlHeight);
    apply->setEnabled(enabled);
    apply->setTooltip(hint);
    footer.addChild(std::move(apply));
  }

  std::unique_ptr<ui::ActionItem> optionItem(
      std::string_view title, std::string_view subtitle, std::function<void()> choose, std::string_view tooltip,
      std::unique_ptr<Node> leading
  ) {
    auto content = ui::column({.align = FlexAlign::Stretch, .gap = Style::spaceXs, .styleRadius = Style::radiusMd});
    content->setPadding(Style::spaceSm, leading ? 0 : kOptionInset);
    auto label = text(
        title, Style::fontSizeBody, ColorRole::OnSurface, subtitle.empty() ? FontWeight::Medium : FontWeight::SemiBold,
        0
    );
    auto* name = label.get();
    content->addChild(std::move(label));
    Label* detail = nullptr;
    if (!subtitle.empty()) {
      auto sub = text(subtitle, Style::fontSizeCaption);
      detail = sub.get();
      content->addChild(std::move(sub));
    }
    if (leading) {
      auto line = row(Style::spaceMd);
      line->setPadding(0, kOptionInset);
      line->setStyleRadius(Style::radiusMd);
      line->addChild(std::move(leading));
      content->setFlexGrow(1);
      line->addChild(std::move(content));
      content = std::move(line);
    }
    auto item = ui::actionItem(
        std::move(content), std::move(choose), {.style = {}, .parts = {{name}, {detail, ColorRole::OnSurfaceVariant}}}
    );
    if (!tooltip.empty()) {
      item->setTooltip(std::string(tooltip));
    }
    return item;
  }
} // namespace pollen
