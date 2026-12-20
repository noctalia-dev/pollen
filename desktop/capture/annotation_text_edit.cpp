#include "capture/annotation_text_edit.h"

#include "capture/annotation_raster.h"
#include "capture/annotation_surface.h"
#include "core/input/key_chord.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "shell/wayland/layer_surface.h"
#include "util/string_utils.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace capture {
  namespace {

    constexpr float kCaretWidth = 2.0F;

    void popUtf8(std::string& text) {
      while (!text.empty()) {
        const auto byte = static_cast<unsigned char>(text.back());
        text.pop_back();
        if ((byte & 0xC0U) != 0x80U) {
          return;
        }
      }
    }

  } // namespace

  AnnotationTextEdit::AnnotationTextEdit(FinishedCallback onFinished) : m_onFinished(std::move(onFinished)) {}

  void AnnotationTextEdit::begin(
      AnnotationSurface& surface, AnnotationDocument& document, std::size_t index, TextInputService* service
  ) {
    m_surface = &surface;
    m_document = &document;
    m_index = index;
    if (service != nullptr) {
      service->setFocusedClient(surface.layer().wlSurface(), this);
    }
  }

  void AnnotationTextEdit::commit() { finish(true); }

  void AnnotationTextEdit::cancel() { finish(false); }

  void AnnotationTextEdit::finish(bool keep) {
    if (!active()) {
      return;
    }
    AnnotationSurface& surface = *m_surface;
    AnnotationDocument& document = *m_document;
    Annotation* edited = keep ? document.active() : nullptr;
    const bool discard = edited == nullptr || edited->text.empty();

    clearInput();
    m_surface = nullptr;
    m_document = nullptr;
    if (discard) {
      document.discardInteraction();
    } else {
      surface.foldIntoCommitted(*edited);
      document.endInteraction();
    }
    surface.markCommittedCurrent(document.generation());
    m_onFinished(surface);
  }

  void AnnotationTextEdit::reset() {
    clearInput();
    m_surface = nullptr;
    m_document = nullptr;
  }

  void AnnotationTextEdit::clearInput() {
    m_preedit.clear();
    if (m_service != nullptr) {
      m_service->clearFocusedClient(this);
    }
  }

  void AnnotationTextEdit::syncInputState() {
    if (m_service != nullptr) {
      m_service->notifyClientStateChanged(this, TextInputChangeCause::Other);
    }
  }

  Annotation* AnnotationTextEdit::target() const { return m_document != nullptr ? m_document->active() : nullptr; }

  Annotation AnnotationTextEdit::preview(const Annotation& target) const {
    Annotation preview = target;
    preview.text += m_preedit;
    return preview;
  }

  AnnotationRect AnnotationTextEdit::caret(const Annotation& preview) const {
    if (m_preedit.empty() || m_preeditCursor < 0) {
      return measureTextCaret(preview, kCaretWidth);
    }
    const std::size_t offset = std::min(static_cast<std::size_t>(m_preeditCursor), m_preedit.size());
    return measureTextCaret(preview, kCaretWidth, preview.text.size() - m_preedit.size() + offset);
  }

  AnnotationTextEdit::Display AnnotationTextEdit::display(const Annotation& target) const {
    Display display;
    const Annotation* shown = &target;
    if (!m_preedit.empty()) {
      display.preview = preview(target);
      shown = &*display.preview;
    }
    if (m_preedit.empty() || m_preeditCursor >= 0) {
      display.caret = caret(*shown);
    }
    return display;
  }

  void AnnotationTextEdit::refresh(bool committedChanged) {
    if (committedChanged) {
      m_document->touch();
      m_surface->markCommittedCurrent(m_document->generation());
    }
    m_surface->queueActiveRedraw(std::nullopt);
    m_surface->layer().requestUpdateOnly();
  }

  bool AnnotationTextEdit::handleKey(const KeyboardEvent& event) {
    if (!active()) {
      return false;
    }
    // An IME composition owns editing keys until it commits or clears its preedit.
    if (!m_preedit.empty() || event.preedit) {
      return true;
    }
    if (KeySymbol::isEnter(event.sym)) {
      commit();
      return true;
    }
    if (KeybindMatcher::matches(KeybindAction::Cancel, event.sym, event.modifiers)) {
      cancel();
      return true;
    }

    Annotation* edited = target();
    if (edited == nullptr) {
      cancel();
      return true;
    }

    if (KeySymbol::isBackspace(event.sym)) {
      popUtf8(edited->text);
    } else if (isPlainPrintableKey(event.utf32, event.modifiers, event.preedit)) {
      edited->text += StringUtils::utf32ToUtf8(event.utf32);
    } else {
      // Every other key is swallowed so shortcuts cannot fire mid-word.
      return true;
    }
    refresh(true);
    syncInputState();
    return true;
  }

  void AnnotationTextEdit::restyle(double width, AnnotationColor color) {
    Annotation* edited = target();
    if (!active() || edited == nullptr || edited->tool != AnnotationTool::Text) {
      return;
    }
    edited->width = width;
    edited->stroke = color;
    refresh(true);
    syncInputState();
  }

  TextInputState AnnotationTextEdit::textInputState() const {
    if (!active()) {
      return {};
    }
    const Annotation& edited = m_document->annotations()[m_index];
    const AnnotationRect caretRect = caret(preview(edited));
    const AnnotationPoint position = m_surface->toSurface({.x = caretRect.x, .y = caretRect.y});
    const double zoom = m_surface->view().zoom;
    const auto cursor = static_cast<std::int32_t>(edited.text.size());
    return {
        .surroundingText = edited.text,
        .cursor = cursor,
        .anchor = cursor,
        .cursorRectX = static_cast<std::int32_t>(std::floor(position.x)),
        .cursorRectY = static_cast<std::int32_t>(std::floor(position.y)),
        .cursorRectWidth = static_cast<std::int32_t>(std::ceil(caretRect.width * zoom)),
        .cursorRectHeight = static_cast<std::int32_t>(std::ceil(caretRect.height * zoom)),
    };
  }

  void AnnotationTextEdit::textInputApplyEdit(const TextInputEdit& edit) {
    if (!active()) {
      return;
    }
    Annotation* edited = target();
    if (edited == nullptr) {
      return;
    }

    bool committedChanged = false;
    if (edit.hasDelete && edit.deleteBeforeLength != 0 && !edited->text.empty()) {
      const std::size_t bytes = std::min<std::size_t>(edit.deleteBeforeLength, edited->text.size());
      const std::size_t end = edited->text.size() - bytes;
      while (edited->text.size() > end) {
        popUtf8(edited->text);
      }
      committedChanged = true;
    }
    if (edit.hasCommitText && !edit.commitText.empty()) {
      edited->text += edit.commitText;
      committedChanged = true;
    }
    const std::string_view preedit = edit.hasPreedit ? std::string_view(edit.preeditText) : std::string_view{};
    const std::int32_t preeditCursor =
        preedit.empty() ? 0 : (edit.preeditCursorEnd >= 0 ? edit.preeditCursorEnd : edit.preeditCursorBegin);
    if (committedChanged || m_preedit != preedit || m_preeditCursor != preeditCursor) {
      m_preedit = preedit;
      m_preeditCursor = preeditCursor;
      refresh(committedChanged);
    }
    if (edit.submit && m_preedit.empty()) {
      commit();
    }
  }

  void AnnotationTextEdit::textInputResetPreedit() {
    if (!m_preedit.empty()) {
      m_preedit.clear();
      refresh(false);
    }
  }

  void AnnotationTextEdit::textInputActivated(TextInputService& service) { m_service = &service; }

  void AnnotationTextEdit::textInputDeactivated(TextInputService& service) {
    if (m_service == &service) {
      m_service = nullptr;
    }
  }

} // namespace capture
