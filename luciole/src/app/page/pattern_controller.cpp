#include "app/page/pattern_controller.h"

#include "app/page/page_context.h"
#include "browser/browser_controller.h"
#include "browser/selection_tools.h"
#include "i18n/i18n.h"
#include "ui/controls/input.h"
#include "ui/controls/virtual_grid_view.h"
#include "ui/dialogs/name_dialog.h"

#include <memory>
#include <utility>

void PatternController::open(const luciole::ActionRequest& request) {
  auto editor = std::make_unique<NameDialog>(
      m_page.popups().dialogWidth(DialogWidth::Small), i18n::tr("view.select-pattern.title"), "cursor-text", m_pattern,
      i18n::tr("view.select-pattern.hint"), luciole::selectionPatternProblem,
      [this, request](std::string pattern) {
        const auto state = m_page.actionState(luciole::BrowserAction::SelectPattern, request);
        if (!state.enabled) {
          m_editor->showError(i18n::tr(state.reasonKey));
          return;
        }
        if (const auto error = m_page.browser().model().selectPattern(pattern)) {
          m_editor->showError(*error);
          return;
        }
        m_pattern = std::move(pattern);
        m_page.popups().dismiss();
        m_page.dispatcher().setFocus(m_page.fileList()->focusArea());
      },
      [this] { m_page.popups().dismiss(); }, i18n::tr("view.select-pattern.confirm"),
      i18n::tr("view.select-pattern.progress")
  );
  auto* control = editor.get();
  control->input()->setPlaceholder(i18n::tr("view.select-pattern.field"));
  m_page.popups().showDialog(std::move(editor), DialogWidth::Small);
  if (m_page.popups().surface()) {
    m_page.popups().content().bind(ActivePopup::Kind::PatternSelection, [this] { m_editor = nullptr; });
    m_editor = control;
    m_page.popups().dispatcher().setFocus(control->input()->inputArea());
    control->input()->selectAll();
  }
}
