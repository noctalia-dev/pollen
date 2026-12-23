#include "dialogs/picker_dialog.h"

#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "dialogs/dialog.h"
#include "ui/controls/color_picker.h"
#include "ui/controls/glyph_picker.h"
#include "ui/ui_parts.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace pollen {
  using namespace parts;
  using parts::text;

  namespace {
    constexpr int kZIndex = 101; // Above any other dialog.
    constexpr float kGlyphSize = 540;
  } // namespace

  PickerDialog::PickerDialog(PickerDialogHost host) : m_host(std::move(host)) {}

  void PickerDialog::open(Request request) {
    m_request = std::move(request);
    m_dirty = true;
    m_host.requestLayout();
  }

  void PickerDialog::close() {
    m_request.reset();
    m_dirty = true;
    m_host.requestLayout();
  }

  void PickerDialog::apply() {
    if (!m_apply->enabled()) {
      return;
    }
    const auto request = std::move(*m_request);
    close();
    if (const auto* glyph = std::get_if<GlyphRequest>(&request)) {
      glyph->apply(glyph->glyph);
    } else {
      const auto& color = std::get<ColorRequest>(request);
      color.apply(color.color);
    }
  }

  void PickerDialog::detach() {
    m_overlay = nullptr;
    m_dirty = isOpen();
  }

  InputArea* PickerDialog::addPicker(Flex& content, float width, ColorRequest& request) {
    auto picker = std::make_unique<ColorPicker>();
    picker->setPickerWidth(width);
    picker->setAlphaEnabled(request.alpha);
    picker->setColor(request.color);
    picker->setOnColorChanged([this](const Color& color) {
      if (m_request) {
        std::get<ColorRequest>(*m_request).color = color;
      }
    });
    auto* hex = picker->primaryInputArea();
    content.addChild(std::move(picker));
    return hex;
  }

  InputArea* PickerDialog::addPicker(Flex& content, GlyphRequest& request) {
    auto picker = std::make_unique<GlyphPicker>(GlyphPicker::Labels{
        .search = i18n::tr("settings.picker.glyph.search"),
        .allCategories = i18n::tr("settings.picker.glyph.all-categories"),
        .category = [](std::string_view id) { return i18n::tr("settings.picker.glyph.categories." + std::string(id)); },
    });
    picker->setFlexGrow(1);
    picker->setGlyph(request.glyph);
    request.glyph = picker->glyph(); // Empty for a code point, which the grid does not list.
    picker->setOnGlyphChanged([this](const std::string& glyph) {
      if (m_request) {
        std::get<GlyphRequest>(*m_request).glyph = glyph;
        m_apply->setEnabled(!glyph.empty());
      }
    });
    auto* search = picker->primaryInputArea();
    content.addChild(std::move(picker));
    return search;
  }

  void PickerDialog::sync(Node& root, Renderer& renderer) {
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
    constexpr float inset = Style::spaceLg;
    auto* color = std::get_if<ColorRequest>(&*m_request);
    auto* glyph = std::get_if<GlyphRequest>(&*m_request);
    const float width = glyph ? std::min(kGlyphSize, root.width() - 48) : 340;
    auto content = column(Style::spaceMd);
    content->setAlign(FlexAlign::Stretch);
    content->addChild(
        text(glyph ? glyph->title : color->title, Style::fontSizeTitle, ColorRole::OnSurface, FontWeight::SemiBold)
    );
    auto* first = glyph ? addPicker(*content, *glyph) : addPicker(*content, width - 2 * inset, *color);
    auto footer = row(Style::spaceSm);
    footer->addChild(ui::spacer());
    footer->addChild(
        button(i18n::tr("common.cancel"), "", [this] { close(); }, ButtonVariant::Outline, Style::controlHeight)
    );
    auto accept =
        button(i18n::tr("common.apply"), "check", [this] { apply(); }, ButtonVariant::Primary, Style::controlHeight);
    accept->setEnabled(!glyph || !glyph->glyph.empty());
    m_apply = accept.get();
    footer->addChild(std::move(accept));
    content->addChild(std::move(footer));

    LayoutConstraints constraints;
    constraints.setExactWidth(width - 2 * inset);
    const float height =
        glyph ? std::min(kGlyphSize, root.height() - 48) : content->measure(renderer, constraints).height + 2 * inset;
    content->setSize(width - 2 * inset, height - 2 * inset);
    auto dialog = dialogFrame(false, width, height);
    place(*dialog, std::move(content), inset, inset);
    m_overlay = presentDialog(root, std::move(dialog), kZIndex, [this] { close(); });
    m_host.dispatcher.setFocus(first);
  }

  bool PickerDialog::keyPressed(const KeyboardEvent& e) {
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
