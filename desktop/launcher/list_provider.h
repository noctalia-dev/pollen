#pragma once

#include "config/config_types.h"
#include "launcher/launcher_provider.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class ClipboardService;

// One custom launcher list ([shell.launcher.lists.<id>]). Runs `list.items` lazily, on
// the first query of each launcher session (so a show_in_search list runs it in every
// session where the user types), splits stdout into newline-separated items and
// fuzzy-filters them. On pick: runs `list.onPick` (with {item}/{query} substituted)
// or, when unset, copies the item to the clipboard.
//
// The listing command runs on a worker thread (never the main loop, which would
// deadlock IPC/DBus commands like `notify-send` or `pollen-msg`). Its stdout is
// parsed even on non-zero exit, so error messages still show up in the launcher.
class ListProvider : public LauncherProvider {
public:
  ListProvider(LauncherListConfig list, ClipboardService* clipboard);
  ~ListProvider() override;

  std::string_view defaultPrefix() const override { return m_prefix; }
  std::string_view id() const override { return m_id; }
  std::string displayName() const override;
  std::string_view defaultGlyphName() const override { return m_glyph; }
  bool trackUsage() const override { return true; }
  bool supportsAutoPaste() const override { return !m_list.onPick.has_value(); }
  bool defaultIncludeInGlobalSearch() const override { return m_list.showInSearch; }
  bool isLoading() const override { return m_loading && !m_loaded; }

  void setResultsChangedCallback(std::function<void()> callback) override { m_onResultsChanged = std::move(callback); }

  std::vector<LauncherResult> query(std::string_view text) const override;

  bool activate(const LauncherResult& result) override;

  void reset() override;

private:
  struct Line {
    std::string raw;        // exact line; the {item} value and result id
    std::string title;      // text before the first tab
    std::string subtitle;   // text after the first tab (empty if none)
    std::string searchable; // lowercased title + " " + subtitle
  };

  void ensureLoaded() const;
  static Line parseLine(std::string&& raw);
  static std::vector<Line> parseLines(std::string_view out);

  LauncherListConfig m_list;
  std::string m_id;     // "list." + list id
  std::string m_prefix; // trigger or empty
  std::string m_glyph;  // glyph or "terminal"
  ClipboardService* m_clipboard = nullptr;
  std::function<void()> m_onResultsChanged;
  // False once the provider is destroyed, so pending callbacks can bail out.
  std::shared_ptr<std::atomic<bool>> m_alive;
  // Cancels an in-flight listing command (and its process group) on reset/destruction.
  mutable std::shared_ptr<std::atomic<bool>> m_cancel;
  mutable std::vector<Line> m_lines;
  mutable bool m_loaded = false;
  mutable bool m_loading = false;
  // Bumped on reset() so a stale run can't publish into a newer session.
  mutable std::uint64_t m_generation = 0;
};
