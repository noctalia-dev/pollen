#include "app/page/place_edit_controller.h"

#include "app/page/active_popup.h"
#include "app/page/dialog_dropdown.h"
#include "app/page/menu_controller.h"
#include "app/page/page_context.h"
#include "app/page/properties_controller.h"
#include "app/page/sidebar_controller.h"
#include "browser/browser_controller.h"
#include "config/settings.h"
#include "config/view_preference_writer.h"
#include "i18n/i18n.h"
#include "render/scene/input_dispatcher.h"
#include "ui/controls/input.h"
#include "ui/dialogs/name_dialog.h"
#include "ui/dialogs/place_icon_dialog.h"
#include "wayland/popup_surface.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace {
  constexpr int kEmptyTrashId = 7;
} // namespace

void PlaceEditController::openSeparatorMenu(std::size_t before, float x, float y) {
  if (m_page.choosing()) {
    return;
  }
  // The gap above or below the one this separator is drawn in, among the rows Places shows.
  const auto neighbor = [this, before](bool up) -> std::optional<std::size_t> {
    const luciole::SeparatorGaps gaps(m_pins);
    const auto gap = gaps.gap(before);
    const auto target = !gap ? std::nullopt : up ? gaps.previousShown(*gap) : gaps.nextShown(*gap);
    return target && gaps.free(*target) ? target : std::nullopt;
  };
  const bool titled = !m_pins.separatorHeading(before).empty();
  std::vector<ContextMenuControlEntry> entries{
      {.id = 2,
       .label = i18n::tr("actions.menu.move-up"),
       .enabled = m_pins.editable() && neighbor(true).has_value(),
       .glyph = "arrow-up"},
      {.id = 3,
       .label = i18n::tr("actions.menu.move-down"),
       .enabled = m_pins.editable() && neighbor(false).has_value(),
       .glyph = "arrow-down"},
      {.label = "", .separator = true},
      {.id = 4,
       .label = titled ? i18n::tr("actions.menu.rename-heading") : i18n::tr("actions.menu.add-heading"),
       .enabled = m_pins.editable(),
       .glyph = titled ? "pencil" : "heading"},
  };
  if (titled) {
    entries.push_back(
        {.id = 5,
         .label = i18n::tr("actions.menu.remove-heading"),
         .enabled = m_pins.editable(),
         .glyph = "heading-off"}
    );
  }
  entries.push_back({.label = "", .separator = true});
  entries.push_back(
      {.id = 1, .label = i18n::tr("actions.menu.remove-separator"), .enabled = m_pins.editable(), .glyph = "x"}
  );
  m_menus.showContextMenu(
      std::move(entries),
      [this, before, neighbor](int action) {
        if (!std::ranges::contains(m_pins.separators(), before)) {
          m_page.actionError(i18n::tr("actions.menu.separator-missing"));
          return;
        }
        if (action == 1) {
          m_pins.removeSeparator(before);
        } else if (action == 4) {
          openSeparatorHeading(before);
        } else if (action == 5) {
          m_pins.setSeparatorHeading(before, {});
        } else if (action == 2 || action == 3) {
          if (const auto target = neighbor(action == 2)) {
            m_pins.moveSeparatorTo(before, *target);
          }
        }
      },
      {x, y, 1, 1}
  );
}

void PlaceEditController::openMenu(const luciole::Bookmark& bookmark, float x, float y) {
  if (m_page.choosing()) {
    return;
  }
  std::vector<ContextMenuControlEntry> entries{
      {.id = 1, .label = i18n::tr("common.open"), .glyph = "folder-open"}, MenuController::openInEntry()
  };
  const bool pinned = m_pins.contains(bookmark.location);
  const auto show = [this, location = bookmark.location, pinned, x,
                     y](std::vector<ContextMenuControlEntry> menuEntries, std::function<void(int)> activate) {
    m_menus.showContextMenu(std::move(menuEntries), std::move(activate), {x, y, 1, 1});
    m_menus.attachOpenIn(1, [this, location, pinned] -> std::optional<luciole::Location> {
      if (pinned && !m_pins.contains(location)) {
        m_page.actionError(i18n::tr("actions.menu.pin-missing"));
        return std::nullopt;
      }
      return location;
    });
  };
  if (bookmark.location == luciole::Location::recent()) {
    entries.push_back({.label = "", .separator = true});
    entries.push_back({.id = 9, .label = i18n::tr("actions.menu.hide-recent"), .glyph = "eye-off"});
    show(std::move(entries), [this](int action) {
      if (action == 1) {
        m_page.browser().open(luciole::Location::recent());
      } else if (action == 9) {
        m_preferences.submit({{luciole::BrowserPreference::ShowRecent, false}});
      }
    });
    return;
  }
  if (bookmark.location == luciole::Location::network()) {
    entries.push_back({.label = "", .separator = true});
    entries.push_back({.id = 9, .label = i18n::tr("actions.menu.hide-network"), .glyph = "eye-off"});
    show(std::move(entries), [this](int action) {
      if (action == 1) {
        m_page.browser().open(luciole::Location::network());
      } else if (action == 9) {
        m_preferences.submit({{luciole::BrowserPreference::ShowNetwork, false}});
      }
    });
    return;
  }
  if (!pinned) {
    show(std::move(entries), [this, location = bookmark.location](int) { m_page.browser().open(location); });
    return;
  }
  const auto adjacent = [this, location = bookmark.location](bool previous) -> std::optional<std::size_t> {
    const auto& pins = m_pins.bookmarks();
    const auto found = std::ranges::find(pins, location, &luciole::Bookmark::location);
    if (found == pins.end()) {
      return std::nullopt;
    }
    const auto index = static_cast<std::size_t>(found - pins.begin());
    return previous ? (index > 0 ? std::optional(index - 1) : std::nullopt)
                    : (index + 1 < pins.size() ? std::optional(index + 1) : std::nullopt);
  };
  // The gap under this place, above the next row Places shows, if a separator can go there.
  const auto below = [this, location = bookmark.location] -> std::optional<std::size_t> {
    const auto& pins = m_pins.bookmarks();
    const auto found = std::ranges::find(pins, location, &luciole::Bookmark::location);
    if (found == pins.end()) {
      return std::nullopt;
    }
    const luciole::SeparatorGaps gaps(m_pins);
    const auto next = gaps.nextShown(static_cast<std::size_t>(found - pins.begin()));
    return next && gaps.free(*next) ? next : std::nullopt;
  };
  entries.push_back({.label = "", .separator = true});
  if (!bookmark.location.isTrash()) {
    entries.push_back(
        {.id = 2, .label = i18n::tr("actions.menu.unpin"), .enabled = m_pins.editable(), .glyph = "pinned-off"}
    );
    entries.push_back(
        {.id = 6, .label = i18n::tr("actions.menu.rename-place"), .enabled = m_pins.editable(), .glyph = "pencil"}
    );
    entries.push_back(
        {.id = 8, .label = i18n::tr("actions.menu.change-icon"), .enabled = m_pins.editable(), .glyph = "paint"}
    );
  }
  entries.push_back(
      {.id = 3,
       .label = i18n::tr("actions.menu.move-up"),
       .enabled = m_pins.editable() && adjacent(true).has_value(),
       .glyph = "arrow-up"}
  );
  entries.push_back(
      {.id = 4,
       .label = i18n::tr("actions.menu.move-down"),
       .enabled = m_pins.editable() && adjacent(false).has_value(),
       .glyph = "arrow-down"}
  );
  // A line under this row; the last row has nothing below it to separate.
  entries.push_back(
      {.id = 10,
       .label = i18n::tr("actions.menu.add-separator"),
       .enabled = m_pins.editable() && below().has_value(),
       .glyph = "separator"}
  );
  entries.push_back({.label = "", .separator = true});
  if (bookmark.location == luciole::Location::trash()) {
    entries.push_back(
        {.id = kEmptyTrashId,
         .label = i18n::tr("actions.menu.empty-trash"),
         .enabled = false,
         .glyph = "trash-x",
         .destructive = true}
    );
    entries.push_back({.label = "", .separator = true});
  }
  if (bookmark.location.isNative() && !bookmark.location.isTrash()) {
    entries.push_back({.id = 11, .label = i18n::tr("actions.app.disk-usage"), .glyph = "chart-pie"});
  }
  entries.push_back({.id = 5, .label = i18n::tr("common.properties"), .glyph = "info-circle"});
  show(entries, [this, bookmark, adjacent, below](int action) {
    if (!m_pins.contains(bookmark.location)) {
      m_page.actionError(i18n::tr("actions.menu.pin-missing"));
      return;
    }
    if (action == 1) {
      m_page.browser().open(bookmark.location);
    } else if (action == 2) {
      m_pins.remove(bookmark.location);
    } else if (action == kEmptyTrashId && bookmark.location == luciole::Location::trash()) {
      m_page.dispatchAction(luciole::BrowserAction::EmptyTrash);
    } else if (action == 6) {
      openRename(bookmark);
    } else if (action == 8) {
      openIconPicker(bookmark);
    } else if (action == 3 || action == 4) {
      if (const auto index = adjacent(action == 3)) {
        m_pins.move(bookmark.location, *index);
      }
    } else if (action == 10) {
      if (const auto target = below()) {
        m_pins.addSeparator(*target);
      }
    } else if (action == 11) {
      m_page.openDiskUsage(bookmark.location);
    } else if (action == 5) {
      luciole::DirectoryEntry entry{
          .place = bookmark.location,
          .name = bookmark.label,
          .type = luciole::FileType::Directory,
          .size = std::nullopt,
          .modifiedSeconds = std::nullopt
      };
      entry.setDisplayName(bookmark.label);
      m_properties.show({std::move(entry)}, true);
    }
  });
  if (bookmark.location == luciole::Location::trash() && m_menus.menu()) {
    enableEmptyTrash(std::move(entries));
  }
}

void PlaceEditController::enableEmptyTrash(std::vector<ContextMenuControlEntry> entries) {
  const auto generation = m_page.popups().content().generation();
  m_trashAvailability.query([this, generation, entries = std::move(entries)](auto count) mutable {
    if (generation != m_page.popups().content().generation() || !m_menus.menu() || !m_page.popups().surface()) {
      return;
    }
    const auto empty = std::ranges::find(entries, kEmptyTrashId, &ContextMenuControlEntry::id);
    empty->enabled = count
        && *count > 0
        && m_page.actionState(luciole::BrowserAction::EmptyTrash, m_page.actionRequest(false)).enabled;
    applyContextMenuIconPreference(entries, m_page.settings().contextMenuIcons);
    m_menus.menu()->setEntries(std::move(entries));
    m_page.popups().surface()->requestLayout();
  });
}

void PlaceEditController::openRename(const luciole::Bookmark& bookmark) {
  if (bookmark.location.isTrash()) {
    return;
  }
  const auto found = std::ranges::find(m_pins.bookmarks(), bookmark.location, &luciole::Bookmark::location);
  if (!m_pins.editable() || found == m_pins.bookmarks().end()) {
    m_page.actionError(i18n::tr("rename.place.unavailable"));
    return;
  }
  const auto current = *found; // NOLINT(performance-unnecessary-copy-initialization): own the editing snapshot.
  auto editor = std::make_unique<NameDialog>(
      m_page.popups().dialogWidth(DialogWidth::Small), i18n::tr("rename.place.title"), "pencil", current.label,
      i18n::tr("rename.place.hint"),
      [](const std::string& label) -> std::optional<std::string> {
        if (const auto error = luciole::bookmarkLabelProblem(label)) {
          return error;
        }
        if (label.find_first_not_of(' ') == std::string::npos) {
          return i18n::tr("rename.place.label-required");
        }
        return std::nullopt;
      },
      [this](std::string label) { submitRename(std::move(label)); }, [this] { m_page.popups().dismiss(); }
  );
  auto* control = editor.get();
  m_page.popups().showDialog(std::move(editor), DialogWidth::Small);
  if (m_page.popups().surface() != nullptr) {
    m_page.popups().content().bind(ActivePopup::Kind::PlaceRename, [this] {
      if (m_renameTarget) {
        m_sidebar.focusPlace(m_renameTarget->location);
      }
      m_nameEditor = nullptr;
      m_renameTarget.reset();
      m_pendingLabel.reset();
    });
    m_nameEditor = control;
    m_renameTarget = current;
    m_page.popups().dispatcher().setFocus(control->input()->inputArea());
    control->input()->selectAll();
  }
}

void PlaceEditController::openSeparatorHeading(std::size_t before) {
  if (!m_pins.editable()
      || before >= m_pins.bookmarks().size()
      || !std::ranges::contains(m_pins.separators(), before)) {
    m_page.actionError(i18n::tr("rename.heading.gone"));
    return;
  }
  const auto current = m_pins.separatorHeading(before);
  // The separator is known by the place it sits above, as Rename Place knows its place: rows renumber when
  // Places changes while the dialog is open, in another window or another application.
  const auto anchor = m_pins.bookmarks()[before].location;
  auto editor = std::make_unique<NameDialog>(
      m_page.popups().dialogWidth(DialogWidth::Small),
      current.empty() ? i18n::tr("rename.heading.add-title") : i18n::tr("rename.heading.rename-title"), "heading",
      current, i18n::tr("rename.heading.hint"),
      [](const std::string& label) { return luciole::separatorHeadingProblem(label); },
      [this, anchor](std::string label) {
        const auto& pins = m_pins.bookmarks();
        const auto found = std::ranges::find(pins, anchor, &luciole::Bookmark::location);
        const auto row = static_cast<std::size_t>(found - pins.begin());
        if (found == pins.end()
            || !std::ranges::contains(m_pins.separators(), row)
            || !m_pins.setSeparatorHeading(row, std::move(label))) {
          if (m_headingEditor != nullptr) {
            m_headingEditor->showError(
                m_pins.busy() ? i18n::tr("rename.place.saving") : i18n::tr("rename.heading.changed")
            );
          }
          return;
        }
        m_page.popups().dismiss();
      },
      [this] { m_page.popups().dismiss(); },
      current.empty() ? i18n::tr("rename.heading.add-confirm") : i18n::tr("common.rename"), i18n::tr("common.saving")
  );
  auto* control = editor.get();
  m_page.popups().showDialog(std::move(editor), DialogWidth::Small);
  if (m_page.popups().surface() != nullptr) {
    m_page.popups().content().bind(ActivePopup::Kind::SeparatorHeading, [this] { m_headingEditor = nullptr; });
    m_headingEditor = control;
    control->input()->setPlaceholder(i18n::tr("rename.heading.label"));
    m_page.popups().dispatcher().setFocus(control->input()->inputArea());
    control->input()->selectAll();
  }
}

void PlaceEditController::openIconPicker(const luciole::Bookmark& bookmark) {
  if (bookmark.location.isTrash() || !m_pins.editable()) {
    return;
  }
  const auto found = std::ranges::find(m_pins.bookmarks(), bookmark.location, &luciole::Bookmark::location);
  if (found == m_pins.bookmarks().end()) {
    return;
  }
  const auto knownPlace = std::ranges::find_if(m_pins.userPlaces(), [&](const auto& place) {
    return place.bookmark.location == found->location;
  });
  const std::string initialGlyph = !found->iconName.empty() ? found->iconName
      : knownPlace != m_pins.userPlaces().end()             ? knownPlace->glyphName
                                                            : "folder";
  auto picker = std::make_unique<PlaceIconDialog>(
      initialGlyph, [this](std::string name) { submitIcon(std::move(name)); }, [this] { m_page.popups().dismiss(); }
  );
  auto* control = picker.get();
  picker->setPopupContext(&m_page.dialogDropdown());
  m_page.popups().showDialog(std::move(picker), DialogWidth::Large);
  if (m_page.popups().surface() != nullptr) {
    m_page.popups().content().bind(ActivePopup::Kind::PlaceIcon, [this, location = found->location] {
      m_iconPicker = nullptr;
      m_iconTarget.reset();
      m_pendingIcon.reset();
      if (m_page.visible()) {
        m_sidebar.focusPlace(location);
      }
    });
    m_iconPicker = control;
    m_iconTarget = *found;
    m_page.popups().dispatcher().setFocus(control->initialFocusArea());
  }
}

void PlaceEditController::submitIcon(std::string iconName) {
  if (m_iconPicker == nullptr || !m_iconTarget) {
    return;
  }
  if (m_iconTarget->iconName == iconName) {
    m_page.popups().dismiss();
    return;
  }
  m_pendingIcon = std::move(iconName);
  m_iconPicker->setEnabled(false);
  if (!m_pins.setIcon(*m_iconTarget, *m_pendingIcon)) {
    m_pendingIcon.reset();
    m_iconPicker->setEnabled(true);
    const bool targetExists = !m_pins.busy() && refreshIconTarget();
    const std::string error = m_pins.busy() ? i18n::tr("rename.place.saving")
        : targetExists                      ? i18n::tr("rename.icon.place-changed")
                                            : i18n::tr("rename.place.gone");
    m_iconPicker->showError(error);
    m_page.actionError(error);
  }
}

bool PlaceEditController::refreshIconTarget() {
  const auto found = std::ranges::find(m_pins.bookmarks(), m_iconTarget->location, &luciole::Bookmark::location);
  if (found == m_pins.bookmarks().end()) {
    return false;
  }
  m_iconTarget = *found;
  return true;
}

void PlaceEditController::submitRename(std::string label) {
  if (m_nameEditor == nullptr || !m_renameTarget) {
    return;
  }
  m_pendingLabel = label;
  m_nameEditor->setSaving(true);
  if (!m_pins.rename(*m_renameTarget, std::move(label))) {
    m_pendingLabel.reset();
    m_nameEditor->setSaving(false);
    m_nameEditor->showError(m_pins.busy() ? i18n::tr("rename.place.saving") : i18n::tr("rename.place.changed"));
    return;
  }
  sync();
}

void PlaceEditController::sync() {
  if (m_pins.busy()) {
    return;
  }
  if (m_nameEditor != nullptr && m_pendingLabel && m_renameTarget) {
    const auto found = std::ranges::find(m_pins.bookmarks(), m_renameTarget->location, &luciole::Bookmark::location);
    if (found != m_pins.bookmarks().end() && found->label == *m_pendingLabel) {
      m_page.popups().dismiss();
    } else {
      m_nameEditor->setSaving(false);
      m_nameEditor->showError(
          m_pins.error().empty() ? i18n::tr("rename.place.changed") : i18n::tr("rename.place.save-failed")
      );
    }
    m_pendingLabel.reset();
  }
  if (m_iconPicker != nullptr && m_pendingIcon && m_iconTarget) {
    const auto found = std::ranges::find(m_pins.bookmarks(), m_iconTarget->location, &luciole::Bookmark::location);
    if (found != m_pins.bookmarks().end() && found->iconName == *m_pendingIcon) {
      m_page.popups().dismiss();
    } else {
      const bool targetExists = refreshIconTarget();
      m_iconPicker->setEnabled(true);
      const std::string error = !targetExists ? i18n::tr("rename.place.gone")
          : m_pins.error().empty()            ? i18n::tr("rename.icon.place-changed-retry")
                                              : i18n::tr("rename.icon.save-failed");
      m_iconPicker->showError(error);
      m_page.actionError(error);
    }
    m_pendingIcon.reset();
  }
}
