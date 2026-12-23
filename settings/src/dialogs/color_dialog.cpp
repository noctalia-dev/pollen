#include "dialogs/color_dialog.h"

#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "dialogs/dialog.h"
#include "ui/controls/color_picker.h"
#include "ui/ui_parts.h"
#include "wayland/wayland_seat.h"

#include <xkbcommon/xkbcommon-keysyms.h>

namespace pollen {
  using namespace parts;
  using parts::text;

  namespace {
    constexpr int kZIndex = 101; // Above any other dialog.
  }

  ColorDialog::ColorDialog(ColorDialogHost host) : m_host(std::move(host)) {}

  void ColorDialog::open(ColorRequest request) {
    m_request = std::move(request);
    m_dirty = true;
    m_host.requestLayout();
  }

  void ColorDialog::close() {
    m_request.reset();
    m_dirty = true;
    m_host.requestLayout();
  }

  void ColorDialog::apply() {
    const auto request = std::move(*m_request);
    close();
    request.apply(request.color);
  }

  void ColorDialog::detach() {
    m_overlay = nullptr;
    m_dirty = isOpen();
  }

  void ColorDialog::sync(Node& root, Renderer& renderer) {
    if (!m_dirty) {
      return;
    }
    m_dirty = false;
    m_host.closeDropdown();
    if (m_overlay) {
      m_host.dispatcher.setFocus(nullptr);
      root.removeChild(m_overlay);
      m_overlay = nullptr;
    }
    if (!m_request) {
      m_host.dispatcher.restoreTabFocus(std::exchange(m_previousFocus, {}));
      return;
    }
    if (!m_previousFocus.index && !m_previousFocus.key) {
      m_previousFocus = m_host.dispatcher.captureTabFocus();
    }
    constexpr float width = 340, inset = Style::spaceLg;
    auto content = column(Style::spaceMd);
    content->setAlign(FlexAlign::Stretch);
    content->addChild(text(m_request->title, Style::fontSizeTitle, ColorRole::OnSurface, FontWeight::SemiBold));
    auto picker = std::make_unique<ColorPicker>();
    picker->setPickerWidth(width - 2 * inset);
    picker->setAlphaEnabled(m_request->alpha);
    picker->setColor(m_request->color);
    picker->setOnColorChanged([this](const Color& color) {
      if (m_request) {
        m_request->color = color;
      }
    });
    auto* hex = picker->primaryInputArea();
    content->addChild(std::move(picker));
    auto footer = row(Style::spaceSm);
    footer->addChild(ui::spacer());
    footer->addChild(
        button(i18n::tr("common.cancel"), "", [this] { close(); }, ButtonVariant::Outline, Style::controlHeight)
    );
    footer->addChild(
        button(i18n::tr("common.apply"), "check", [this] { apply(); }, ButtonVariant::Primary, Style::controlHeight)
    );
    content->addChild(std::move(footer));

    LayoutConstraints constraints;
    constraints.setExactWidth(width - 2 * inset);
    const float height = content->measure(renderer, constraints).height + 2 * inset;
    content->setSize(width - 2 * inset, height - 2 * inset);
    auto dialog = dialogFrame(false, width, height);
    place(*dialog, std::move(content), inset, inset);
    m_overlay = presentDialog(root, std::move(dialog), kZIndex, [this] { close(); });
    m_host.dispatcher.setFocus(hex);
  }

  bool ColorDialog::keyPressed(const KeyboardEvent& e) {
    if (KeySymbol::isEscape(e.sym)) {
      close();
      return true;
    }
    if (KeySymbol::isTab(e.sym)) {
      if (m_overlay) {
        m_host.dispatcher.cycleTabFocusInSubtree(
            m_overlay, (e.modifiers & KeyMod::Shift) != 0 || e.sym == XKB_KEY_ISO_Left_Tab
        );
      }
      return true;
    }
    if (e.modifiers == KeyMod::Ctrl && KeySymbol::isEnter(e.sym)) {
      apply();
      return true;
    }
    return false;
  }
} // namespace pollen
