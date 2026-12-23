#include "app/toast.h"

#include "ui/controls/scroll_view.h"
#include "ui/ui_parts.h"

#include <algorithm>
#include <chrono>

namespace pollen {
  using namespace parts;
  using parts::text;

  namespace {
    std::unique_ptr<Glyph> noticeIcon(Notice kind) {
      switch (kind) {
      case Notice::Info:
        return icon("info-circle");
      case Notice::Success:
        return icon("toast-notice");
      case Notice::Warning:
        return icon("toast-warning", Style::fontSizeHeader, ColorRole::Error);
      case Notice::Error:
        return icon("toast-error", Style::fontSizeHeader, ColorRole::Error);
      }
      return nullptr;
    }
  } // namespace

  Toast::Toast(std::function<void()> changed) : m_changed(std::move(changed)) {}

  void Toast::show(std::string message, Notice kind, std::function<void()> undo) {
    m_message = std::move(message);
    m_kind = kind;
    m_undo = std::move(undo);
    m_timer.start(std::chrono::milliseconds(m_undo ? 8000 : 3200), [this] { clear(); });
    m_changed();
  }

  void Toast::clear() {
    m_timer.stop();
    m_message.clear();
    m_undo = nullptr;
    m_changed();
  }

  void Toast::sync(Node& root, Renderer& renderer, float pageWidth, const ScrollView* form) {
    if (m_node) {
      root.removeChild(m_node);
      m_node = nullptr;
    }
    if (m_message.empty()) {
      return;
    }
    auto toast = row(Style::spaceSm);
    toast->setHitTestVisible(m_undo != nullptr);
    if (form) {
      toast->setZIndex(101); // Above the dialog.
    }
    toast->setPadding(Style::spaceMd, Style::spaceLg);
    toast->setStyleRadius(10);
    toast->setFill(colorSpecFromRole(ColorRole::SurfaceContainerHigh));
    toast->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
    toast->addChild(noticeIcon(m_kind));
    auto label = text(m_message, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium, 3);
    const float maximum = std::min(450.F, form ? root.width() - 80 : pageWidth - 40);
    label->setMaxWidth(maximum - (m_undo ? 140 : 60));
    toast->addChild(std::move(label));
    if (m_undo) {
      auto revert = button(
          i18n::tr("settings.window.undo"), {},
          [this] {
            const auto undo = std::move(m_undo);
            clear();
            undo();
          },
          ButtonVariant::Outline, Style::controlHeightSm
      );
      revert->inputArea()->setTabFocusKey("undo");
      toast->addChild(std::move(revert));
    }
    toast->layout(renderer);
    const float x = form ? (root.width() - toast->width()) * .5F : root.width() - toast->width() - 22;
    const float bottom = form ? (root.height() + form->height()) * .5F - 12 : root.height() - 22;
    const float y = bottom - toast->height();
    m_node = place(root, std::move(toast), x, y);
  }
} // namespace pollen
