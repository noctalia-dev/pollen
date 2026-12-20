#pragma once

#include "capture/annotation_document.h"
#include "ui/text_input_client.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

struct KeyboardEvent;
class TextInputService;

namespace capture {

  class AnnotationSurface;

  // The caret on a Text annotation being typed: keys and input-method edits change its text, the
  // preedit shows inline until it commits, and Return, Escape or a commit from the overlay end it.
  // The annotation lives in the document as its open interaction.
  class AnnotationTextEdit final : public TextInputClient {
  public:
    // The edit ended and the document interaction is closed; the overlay ends the gesture and
    // repaints the active layer.
    using FinishedCallback = std::function<void(AnnotationSurface& surface)>;

    explicit AnnotationTextEdit(FinishedCallback onFinished);

    // Starts editing the annotation at `index`, the document's open interaction.
    void begin(AnnotationSurface& surface, AnnotationDocument& document, std::size_t index, TextInputService* service);
    [[nodiscard]] bool active() const noexcept { return m_surface != nullptr; }
    [[nodiscard]] AnnotationSurface* surface() const noexcept { return m_surface; }

    // Keeps the text unless it is empty. A no-op without an edit, so anything that needs the caret
    // gone first (a toolbar click: the open interaction counts as a gesture, and gestures block
    // tool switching) can call it unconditionally.
    void commit();
    void cancel();
    // Forgets the edit without touching the document, for a surface teardown.
    void reset();
    [[nodiscard]] bool handleKey(const KeyboardEvent& event);
    // Restyling mid-edit retargets the text under the caret, so S/M/L and the swatches read as
    // acting on what is on screen instead of only on the next annotation.
    void restyle(double width, AnnotationColor color);
    // Tells the input method that the caret moved on screen.
    void syncInputState();

    // What the active layer shows for the edited annotation: the preedit spliced in, and the caret
    // while it is visible.
    struct Display {
      std::optional<Annotation> preview;
      std::optional<AnnotationRect> caret;
    };
    [[nodiscard]] Display display(const Annotation& target) const;

  private:
    TextInputState textInputState() const override;
    void textInputApplyEdit(const TextInputEdit& edit) override;
    void textInputResetPreedit() override;
    void textInputActivated(TextInputService& service) override;
    void textInputDeactivated(TextInputService& service) override;

    void finish(bool keep);
    void clearInput();
    void refresh(bool committedChanged);
    [[nodiscard]] Annotation* target() const;
    [[nodiscard]] Annotation preview(const Annotation& target) const;
    [[nodiscard]] AnnotationRect caret(const Annotation& preview) const;

    FinishedCallback m_onFinished;
    AnnotationSurface* m_surface = nullptr;
    AnnotationDocument* m_document = nullptr;
    std::size_t m_index = 0;
    TextInputService* m_service = nullptr;
    std::string m_preedit;
    std::int32_t m_preeditCursor = 0;
  };

} // namespace capture
