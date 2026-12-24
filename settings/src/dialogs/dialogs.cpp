#include "dialogs/dialogs.h"

#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "render/scene/input_dispatcher.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui/scroll_into_view.h"
#include "ui/ui_parts.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <limits>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace pollen {
  using namespace parts;
  using parts::text;

  namespace {
    constexpr int kZIndex = 100;
    constexpr float kHeaderTop = 12;
    constexpr float kBodyTop = Style::spaceMd + Style::controlHeightLg + Style::spaceSm;
    constexpr float kFooterHeight = 72;
    constexpr float kSearchTop = 62, kOptionsTop = 110;
  } // namespace

  Dialogs::Dialogs(DialogsHost host) : m_host(std::move(host)) {}

  void Dialogs::open(Describe describe, std::string focus, float optionsScroll) {
    if (!m_dialog) {
      m_host.dispatcher.stashTabFocus();
      m_host.dispatcher.setFocus(nullptr);
      m_scroll = 0;
    }
    // An editor keeps its place for the way back from an option list.
    rememberScroll();
    m_body = nullptr;
    m_optionsScroll = optionsScroll;
    m_query.clear();
    m_describe = std::move(describe);
    m_dialog = m_describe();
    rebuild(std::move(focus));
  }

  void Dialogs::openPicker(std::function<Dialog(std::function<void()>)> describe, std::string focus) {
    if (!m_dialog) {
      open([this, describe = std::move(describe)] { return describe([this] { close(); }); });
      return;
    }
    auto back = [this, parent = m_describe, focus = std::move(focus)] { open(parent, focus); };
    open([describe = std::move(describe), back, onClose = m_dialog->onClose] {
      auto picker = describe(back);
      picker.back = back;
      picker.onClose = onClose;
      return picker;
    });
  }

  void Dialogs::rebuild() {
    m_dirty = true;
    m_host.requestLayout();
  }

  void Dialogs::rebuild(std::string focus) {
    m_focus = std::move(focus);
    rebuild();
  }

  void Dialogs::refreshOptions() {
    m_optionsDirty = true;
    m_host.requestLayout();
  }

  void Dialogs::close() {
    if (!m_dialog) {
      return;
    }
    m_host.dispatcher.setFocus(nullptr);
    // The description can own the draft, which onClose and the caller may still use.
    const auto dialog = std::exchange(m_dialog, std::nullopt);
    const auto describe = std::exchange(m_describe, {});
    m_search = nullptr;
    m_body = nullptr;
    if (dialog->onClose) {
      dialog->onClose();
    }
    if (dialog->editsDraft()) {
      m_host.draftClosed();
    }
    rebuild();
  }

  void Dialogs::rememberScroll() {
    if (m_body) {
      (m_search ? m_optionsScroll : m_scroll) = m_body->scrollOffset();
    }
  }

  void Dialogs::forgetNodes() {
    m_overlay = nullptr;
    m_search = nullptr;
    m_body = nullptr;
  }

  void Dialogs::detach() {
    if (m_dialog && m_dialog->beforeRebuild) {
      m_dialog->beforeRebuild();
    }
    rememberScroll();
    forgetNodes();
    m_dirty = isOpen();
  }

  void Dialogs::sync(Node& root, Renderer& renderer) {
    if (m_dirty) {
      build(root, renderer);
    } else if (m_optionsDirty && m_body) {
      fillOptions(std::get<OptionContent>(m_dialog->content));
    }
  }

  void Dialogs::focusSearch() {
    if (m_search && m_host.dispatcher.focusedArea() == nullptr) {
      m_host.dispatcher.setFocus(m_search->inputArea());
    }
  }

  float Dialogs::inset() const { return m_dialog->editor() ? 22 : 16; }

  void Dialogs::build(Node& root, Renderer& renderer) {
    m_host.closeDropdown();
    rememberScroll();
    if (m_overlay) {
      m_host.dispatcher.setFocus(nullptr);
      if (m_dialog && m_dialog->beforeRebuild) {
        m_dialog->beforeRebuild();
      }
      root.removeChild(m_overlay);
    }
    forgetNodes();
    m_dirty = false;
    m_optionsDirty = false;
    if (!m_dialog) {
      m_host.dispatcher.restoreStashedTabFocus();
      return;
    }
    m_dialog = m_describe();
    auto frame = dialogFrame(
        m_dialog->editor(), std::min(root.width() - 48, m_dialog->width), std::min(root.height() - 48, m_dialog->height)
    );
    place(*frame, header(frame->width() - 2 * inset()), inset(), kHeaderTop);
    if (const auto* options = std::get_if<OptionContent>(&m_dialog->content)) {
      addOptions(*frame, *options, renderer);
    } else {
      if (const auto* draft = std::get_if<DraftContent>(&m_dialog->content)) {
        addDraft(*frame, *draft, renderer);
      } else if (const auto* form = std::get_if<FormContent>(&m_dialog->content)) {
        addBody(*frame, Style::spaceLg);
        form->fill(*m_body);
      } else {
        std::get<FixedContent>(m_dialog->content).build(*frame);
      }
    }
    m_overlay = presentDialog(root, std::move(frame), kZIndex, [this] {
      if (m_dialog && !m_dialog->cancel) {
        close();
      }
    });
    if (!m_search || !m_focus.empty()) {
      m_host.dispatcher.restoreTabFocus({.index = {}, .key = m_focus});
    }
    // The key may belong to a control outside the option list.
    if (m_search && findEnclosingScrollView(m_host.dispatcher.focusedArea()) != m_body) {
      m_host.dispatcher.setFocus(m_search->inputArea());
    }
  }

  std::unique_ptr<Flex> Dialogs::header(float width) {
    auto line = row(Style::spaceSm);
    line->setSize(width, Style::controlHeightLg);
    if (m_dialog->back) {
      auto back = button("", "arrow-left", m_dialog->back, ButtonVariant::Ghost, Style::controlHeight);
      back->setTooltip(i18n::tr("settings.window.back"));
      line->addChild(std::move(back));
    }
    if (!m_dialog->glyph.empty()) {
      line->addChild(icon(m_dialog->glyph, Style::fontSizeHeader));
    }
    auto title = text(m_dialog->title, Style::fontSizeHeader, ColorRole::OnSurface, FontWeight::SemiBold);
    title->setFlexGrow(1);
    title->setEllipsize(TextEllipsize::End);
    if (m_dialog->addActions) {
      title->setTooltip(m_dialog->title);
    }
    line->addChild(std::move(title));
    if (m_dialog->addActions) {
      m_dialog->addActions(*line);
    }
    if (!m_dialog->cancel) {
      auto exit = button("", "x", [this] { close(); }, ButtonVariant::Ghost, Style::controlHeight);
      exit->setTooltip(i18n::tr("common.close"));
      line->addChild(std::move(exit));
    }
    return line;
  }

  void Dialogs::addBody(Box& dialog, float bottom) {
    auto scroll = ui::scrollView(
        {.scrollbarVisible = true,
         .viewportPaddingH = 0,
         .viewportPaddingV = 0,
         .width = dialog.width() - 2 * inset(),
         .height = dialog.height() - kBodyTop - bottom}
    );
    scroll->setReserveScrollbarGutter(true);
    scroll->content()->setAlign(FlexAlign::Stretch);
    scroll->content()->setGap(Style::spaceMd);
    scroll->requestScrollToOffset(m_scroll);
    m_body = place(dialog, std::move(scroll), inset(), kBodyTop);
  }

  void Dialogs::addDraft(Box& dialog, const DraftContent& draft, Renderer& renderer) {
    addBody(dialog, kFooterHeight);
    auto footer = row(Style::spaceSm);
    draft.fill(*m_body, *footer);
    const float width = m_body->width();
    LayoutConstraints constraints;
    constraints.setExactWidth(m_body->contentViewportWidth(true));
    const float height = std::min(m_body->height(), m_body->content()->measure(renderer, constraints).height);
    m_body->setSize(width, height);
    dialog.setSize(dialog.width(), kBodyTop + height + kFooterHeight);
    footer->setSize(width, Style::controlHeightLg);
    place(dialog, dividerLine(width), inset(), dialog.height() - 64);
    place(dialog, std::move(footer), inset(), dialog.height() - 54);
  }

  void Dialogs::addOptions(Box& dialog, const OptionContent& options, Renderer& renderer) {
    const float width = dialog.width() - 2 * inset();
    const float bottom = inset() - Style::spaceXs;
    auto line = row(Style::spaceSm);
    line->setSize(width, Style::controlHeight);
    line->addChild(
        ui::input({
            .out = &m_search,
            .value = m_query,
            .placeholder = options.placeholder,
            .controlHeight = Style::controlHeight,
            .clearButtonEnabled = true,
            .flexGrow = 1,
            .onChange =
                [this, batch = options.batch](const std::string& query) {
                  m_query = query;
                  m_limit = batch.value_or(std::numeric_limits<std::size_t>::max());
                  refreshOptions();
                },
            .onSubmit = [submit = options.submit](const std::string& query) { submit(query); },
            .configure = [](Input& field) { field.setSubmitOnEnter(true); },
        })
    );
    if (options.addFilter) {
      options.addFilter(*line);
    }
    place(dialog, std::move(line), inset(), kSearchTop);
    auto list = ui::scrollView({
        .scrollbarVisible = true,
        .viewportPaddingH = 0,
        .height = dialog.height() - kOptionsTop - bottom,
    });
    list->setReserveScrollbarGutter(true);
    list->content()->setAlign(FlexAlign::Stretch);
    list->content()->setGap(options.gap);
    // The scrollbar sits in the dialog's margin, so the rows are as wide as the search field.
    const float gutter = list->scrollbarGutter();
    const float listWidth = width + gutter;
    list->setSize(listWidth, list->height());
    m_body = place(dialog, std::move(list), inset() - (Style::rtl() ? gutter : 0), kOptionsTop);
    m_limit = options.batch.value_or(std::numeric_limits<std::size_t>::max());
    fillOptions(options);
    m_body->requestScrollToOffset(m_optionsScroll);
    LayoutConstraints constraints;
    constraints.setExactWidth(m_body->contentViewportWidth(true));
    const float content = m_body->content()->measure(renderer, constraints).height + 2 * m_body->viewportPaddingV();
    const float height = std::min(m_body->height(), content);
    m_body->setSize(listWidth, height);
    dialog.setSize(dialog.width(), kOptionsTop + height + bottom);
  }

  void Dialogs::fillOptions(const OptionContent& options) {
    m_optionsDirty = false;
    auto& list = *m_body->content();
    while (!list.children().empty()) {
      list.removeChild(list.children().back().get());
    }
    const auto matches = options.fill(list, m_query, m_limit);
    if (matches == 0) {
      auto message = column(0);
      message->setPadding(0, kOptionInset);
      message->addChild(text(options.empty, Style::fontSizeBody, ColorRole::OnSurfaceVariant));
      list.addChild(std::move(message));
    } else if (options.batch && matches > m_limit) {
      list.addChild(button(
          i18n::tr("settings.search.more"), "chevron-down",
          [this, batch = *options.batch] {
            m_limit += batch;
            refreshOptions();
          },
          ButtonVariant::Outline
      ));
    }
    // Showing more keeps the place in the list. A new query starts at the top.
    const bool extended = options.batch && m_limit > *options.batch;
    m_body->requestScrollToOffset(extended ? m_body->scrollOffset() : 0);
  }

  bool Dialogs::keyPressed(const KeyboardEvent& e) {
    if (!m_dialog) {
      return false;
    }
    // Copied, because the handler can close or replace the dialog it belongs to.
    const auto run = [](const std::function<void()> action) { // NOLINT(performance-unnecessary-value-param)
      action();
      return true;
    };
    const bool escape = KeySymbol::isEscape(e.sym);
    if (m_dialog->back && (escape || ((e.modifiers & KeyMod::Alt) && KeySymbol::isLeft(e.sym)))) {
      return run(m_dialog->back);
    }
    if (escape) {
      return run(m_dialog->cancel ? m_dialog->cancel : [this] { close(); });
    }
    auto& dispatcher = m_host.dispatcher;
    if (m_search && m_body && e.modifiers == 0 && (KeySymbol::isDown(e.sym) || KeySymbol::isUp(e.sym))) {
      auto* focus = dispatcher.focusedArea();
      if (focus == m_search->inputArea() || findEnclosingScrollView(focus) == m_body) {
        dispatcher.cycleTabFocusInSubtree(m_body->content(), KeySymbol::isUp(e.sym));
        return true;
      }
    }
    if (KeySymbol::isTab(e.sym)) {
      if (m_overlay) {
        dispatcher.cycleTabFocusInSubtree(
            m_overlay, (e.modifiers & KeyMod::Shift) != 0 || e.sym == XKB_KEY_ISO_Left_Tab
        );
      }
      return true;
    }
    if (m_search && (e.modifiers & KeyMod::Ctrl) && (e.sym == XKB_KEY_f || e.sym == XKB_KEY_l)) {
      dispatcher.setFocus(m_search->inputArea());
      m_search->selectAll();
      return true;
    }
    if (m_dialog->submit && e.modifiers == KeyMod::Ctrl && KeySymbol::isEnter(e.sym)) {
      return run(m_dialog->submit);
    }
    return false;
  }
} // namespace pollen
