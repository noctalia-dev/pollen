#include "app/page/reveal_controller.h"

#include "app/page/page_context.h"
#include "browser/browser_controller.h"
#include "core/deferred_call.h"
#include "fs/background_job.h"
#include "fs/link_target.h"
#include "ui/controls/virtual_grid_view.h"

#include <algorithm>
#include <utility>

void RevealController::show(std::vector<luciole::Location> items, bool properties) {
  m_targets = std::move(items);
  m_scannedGeneration.reset();
  m_properties = properties;
  m_page.focusFileList();
}

void RevealController::onReload(std::vector<luciole::Location> targets) {
  m_targets = std::move(targets);
  m_scannedGeneration.reset();
}

void RevealController::showContaining(const luciole::Location& location) {
  const auto parent = location.parent();
  if (!parent) {
    return;
  }
  m_page.browser().open(*parent);
  show({location}, false);
}

void RevealController::showLinkTarget(const luciole::Location& link) {
  const auto context = m_page.browser().contextSerial();
  const std::weak_ptr<int> lifetime = m_lifetime;
  luciole::runJob<luciole::Location>(
      [link] { return luciole::linkTarget(link); },
      [this, lifetime, context](luciole::JobResult<luciole::Location> result) {
        // Navigating away meanwhile cancels the jump.
        if (lifetime.expired() || context != m_page.browser().contextSerial()) {
          return;
        }
        if (result) {
          showContaining(*result);
        } else {
          m_page.actionError(result.error().message);
        }
      }
  );
}

void RevealController::sync() {
  const auto& model = m_page.browser().model();
  const auto& snapshot = model.snapshot();
  if (m_targets.empty() || snapshot.status == luciole::DirectoryStatus::Loading) {
    return;
  }
  const bool treeLoading = m_page.browser().treeLoading();
  if (treeLoading && m_scannedGeneration == snapshot.generation) {
    return;
  }
  m_scannedGeneration = snapshot.generation;
  std::vector<luciole::EntryId> ids;
  for (const auto id : model.rows()) {
    if (const auto location = model.location(id); location && std::ranges::contains(m_targets, *location)) {
      ids.push_back(id);
    }
  }
  if (ids.size() < m_targets.size() && treeLoading) {
    return;
  }
  m_targets.clear();
  m_scannedGeneration.reset();
  const bool properties = std::exchange(m_properties, false);
  if (!ids.empty() && m_page.browser().model().replaceSelection(ids)) {
    const auto found = std::ranges::find(model.rows(), ids.front());
    if (found != model.rows().end()) {
      m_page.fileList()->scrollToIndex(static_cast<std::size_t>(found - model.rows().begin()));
    }
    if (properties) {
      const std::weak_ptr<int> lifetime = m_lifetime;
      DeferredCall::callLater([this, lifetime] {
        if (!lifetime.expired()) {
          m_page.dispatchAction(luciole::BrowserAction::Properties);
        }
      });
    }
  }
}
