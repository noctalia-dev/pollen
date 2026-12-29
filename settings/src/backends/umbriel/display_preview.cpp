#include "backends/umbriel/display_preview.h"

#include "backends/umbriel/document.h"
#include "core/log.h"
#include "umbriel-ipc/client.h"

#include <algorithm>

namespace pollen::umbriel {
  std::expected<std::chrono::milliseconds, DisplayPreview::Error> DisplayPreview::begin(Model& model) {
    const auto fail = [](std::string_view error) {
      logError("Umbriel display preview: {}", error);
      return std::unexpected(Error::Failed);
    };
    if (!m_store.writable() || !model.displayDirty() || model.displayPreviewing() || m_id) {
      return fail("Display preview unavailable");
    }
    if (model.displayLayout().empty()) {
      return std::unexpected(Error::NoDisplay);
    }
    auto snapshot = Store::read(true);
    if (!snapshot) {
      return fail(snapshot.error());
    }
    auto& layers = snapshot->layers;
    auto& overrides = layers.at("overrides");
    if (!m_store.matchesDisplays(*snapshot)) {
      return std::unexpected(Error::Outdated);
    }
    if (layers.at("runtime_overrides").contains("output")) {
      return std::unexpected(Error::RuntimeConflict);
    }

    // Workspace edits also use [output]. Send only the display draft, including resets to automatic values.
    auto before = Json::object();
    if (auto it = overrides.find("output"); it != overrides.end()) {
      before["output"] = std::move(*it);
    }
    auto after = before;
    if (auto result = writeOutputs(model, model.displays(), before); !result) {
      return fail(result.error());
    }
    if (auto result = writeOutputs(model, model.displayDraft(), after); !result) {
      return fail(result.error());
    }
    auto set = Json::object(), unset = Json::array();
    if (auto result = changes(before, after, before, set, unset); !result) {
      return fail(result.error());
    }
    const auto until = writeDeadline();
    auto preview = ipc::previewOutputs(snapshot->socket, set, unset, until);
    if (!preview) {
      if (preview.error() == "unknown command: output-preview") {
        return std::unexpected(Error::Unsupported);
      }
      if (preview.error() == "an output preview is already active") {
        return std::unexpected(Error::Busy);
      }
      if (preview.error() == "at least one display must remain on") {
        return std::unexpected(Error::NoDisplay);
      }
      if (preview.error() == "failed to apply the output preview") {
        return std::unexpected(Error::Rejected);
      }
      if (preview.error() == "failed to restore the previous output layout") {
        return std::unexpected(Error::RollbackFailed);
      }
      if (std::chrono::steady_clock::now() >= until) {
        return std::unexpected(Error::TimedOut);
      }
      return fail(preview.error());
    }
    m_socket = std::move(snapshot->socket);
    m_before = std::move(snapshot->feedback).value_or(DisplayFeedback{});
    m_id = preview->id;
    model.beginDisplayPreview();
    return preview->timeout;
  }

  DisplayFeedback DisplayPreview::feedback(const Model& model) const {
    if (!active()) {
      return {};
    }
    auto issues = readDisplayFeedback(m_socket);
    std::erase_if(issues, [&](const DisplayIssue& issue) {
      return !issue.affectsPreview(model, std::ranges::contains(m_before, issue));
    });
    return issues;
  }

  Result DisplayPreview::keep(Model& model, Json* confirmed) {
    if (!model.displayPreviewing() || !m_id) {
      return std::unexpected("No display preview to keep");
    }
    if (auto result = ipc::confirmOutputs(m_socket, *m_id, writeDeadline()); !result) {
      return std::unexpected(result.error());
    }
    m_id.reset();
    model.keepDisplays();

    // A second drag can start before the next background refresh. Rebase on the actual
    // positions, modes and overrides, including any automatic choices made by Umbriel.
    auto snapshot = Store::read(true, confirmed);
    if (!snapshot) {
      logWarn("Cannot refresh confirmed displays: {}", snapshot.error());
    } else if (auto updated = m_store.refresh(model, std::move(*snapshot)); !updated) {
      logWarn("Cannot refresh confirmed displays: {}", updated.error());
    }
    return {};
  }

  Result DisplayPreview::cancel() {
    if (!m_id) {
      return {};
    }
    auto result = ipc::revertOutputs(m_socket, *m_id, writeDeadline());
    m_id.reset();
    // Timeout, hotplug and reload can all end a preview before the dialog closes.
    if (!result && result.error() != "unknown output preview") {
      return std::unexpected(result.error());
    }
    return {};
  }
} // namespace pollen::umbriel
