#include "launcher/list_provider.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "launcher/fuzzy_match.h"
#include "shell/wayland/clipboard_service.h"
#include "system/process/process.h"
#include "util/string_utils.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace {

  constexpr Logger kLog("launcher-list");

  constexpr std::chrono::milliseconds kCommandTimeout{2000};
  constexpr std::size_t kMaxOutputBytes = 256 * 1024;
  constexpr std::size_t kMaxResults = 200;

  constexpr double kTypedScore = 2048.0;

  void substituteToken(std::string& tmpl, std::string_view token, std::string_view value) {
    for (std::size_t pos = tmpl.find(token); pos != std::string::npos; pos = tmpl.find(token, pos + value.size())) {
      tmpl.replace(pos, token.size(), value);
    }
  }

  // Values are shell-quoted: items come from the list command's output, not trusted config.
  std::string substitutePickTokens(std::string tmpl, std::string_view item, std::string_view query) {
    substituteToken(tmpl, "{item}", StringUtils::shellQuote(item));
    substituteToken(tmpl, "{query}", StringUtils::shellQuote(query));
    return tmpl;
  }

} // namespace

ListProvider::Line ListProvider::parseLine(std::string&& raw) {
  Line line;
  if (const auto tab = raw.find('\t'); tab != std::string::npos) {
    line.title = raw.substr(0, tab);
    line.subtitle = raw.substr(tab + 1);
  } else {
    line.title = raw;
  }
  line.searchable = StringUtils::toLower(line.title + " " + line.subtitle);
  line.raw = std::move(raw);
  return line;
}

std::vector<ListProvider::Line> ListProvider::parseLines(std::string_view out) {
  std::vector<Line> lines;
  std::size_t begin = 0;
  for (std::size_t i = 0; i <= out.size(); ++i) {
    if (i < out.size() && out[i] != '\n') {
      continue;
    }
    std::size_t end = i;
    if (end > begin && out[end - 1] == '\r') {
      --end;
    }
    if (end > begin) {
      lines.push_back(parseLine(std::string(out.substr(begin, end - begin))));
    }
    begin = i + 1;
  }
  return lines;
}

ListProvider::ListProvider(LauncherListConfig list, ClipboardService* clipboard)
    : m_list(std::move(list)), m_clipboard(clipboard) {
  m_id = "list.";
  m_id += m_list.id;
  m_prefix = m_list.trigger.value_or("");
  m_glyph = m_list.glyph.value_or("terminal");
  m_alive = std::make_shared<std::atomic<bool>>(true);
  m_cancel = std::make_shared<std::atomic<bool>>(false);
}

ListProvider::~ListProvider() {
  if (m_cancel) {
    m_cancel->store(true, std::memory_order_relaxed);
  }
  if (m_alive) {
    m_alive->store(false, std::memory_order_relaxed);
  }
}

std::string ListProvider::displayName() const { return m_list.name.value_or(m_list.id); }

void ListProvider::ensureLoaded() const {
  if (m_loaded || m_loading) {
    return;
  }

  if (m_list.items.empty()) {
    m_loaded = true;
    return;
  }

  m_loading = true;

  std::string listId = m_list.id;
  auto alive = m_alive;
  const auto cancel = m_cancel;
  if (!cancel) {
    m_loading = false;
    m_loaded = true;
    return;
  }
  const std::uint64_t generation = m_generation;

  process::RunOptions options;
  options.timeout = kCommandTimeout;
  options.maxOutputBytes = kMaxOutputBytes;
  options.cancel = cancel;

  const bool launched = process::runAsync(
      m_list.items,
      process::RunCallbacks{
          .onExit =
              [this, alive = std::move(alive), generation,
               listId = std::move(listId)](process::RunResult result) mutable {
                // Worker thread: `this` may be gone, so only forward state to the
                // deferred callback below (main loop), which checks m_alive.
                std::vector<Line> lines = parseLines(result.out);
                // Partial stdout from a timed-out run is never published.
                if (result.timedOut) {
                  lines.clear();
                }
                if (result.timedOut || (!result && lines.empty())) {
                  kLog.warn("[{}] command failed (exit {})", listId, result.exitCode);
                }
                DeferredCall::callLater([this, alive = std::move(alive), generation, lines = std::move(lines)] mutable {
                  if (!alive || !alive->load(std::memory_order_relaxed) || generation != m_generation) {
                    return;
                  }
                  m_lines = std::move(lines);
                  m_loading = false;
                  m_loaded = true;
                  if (m_onResultsChanged) {
                    m_onResultsChanged();
                  }
                });
              }
      },
      options
  );

  if (!launched) {
    m_loading = false;
    m_loaded = true;
  }
}

void ListProvider::reset() {
  if (m_cancel) {
    m_cancel->store(true, std::memory_order_relaxed);
  }
  m_cancel = std::make_shared<std::atomic<bool>>(false);
  ++m_generation;
  m_lines.clear();
  m_loading = false;
  m_loaded = false;
}

std::vector<LauncherResult> ListProvider::query(std::string_view text) const {
  ensureLoaded();
  const std::string rawQuery = StringUtils::trim(text);
  if (m_lines.empty() && (!m_list.allowTyped || rawQuery.empty())) {
    return {};
  }

  auto makeResult = [this, &rawQuery](const Line& line, double score) {
    LauncherResult r;
    r.id = line.raw;
    r.title = line.title;
    r.subtitle = line.subtitle;
    r.glyphName = m_glyph;
    r.query = rawQuery;
    r.score = score;
    return r;
  };
  auto makeTypedResult = [this, &rawQuery] {
    LauncherResult r;
    r.id = rawQuery;
    r.title = rawQuery;
    r.glyphName = m_glyph;
    r.query = rawQuery;
    r.score = kTypedScore;
    return r;
  };
  auto appendTypedResult = [this, &rawQuery, &makeTypedResult](std::vector<LauncherResult>& results) {
    if (!m_list.allowTyped || rawQuery.empty()) {
      return;
    }
    const auto duplicate =
        std::ranges::any_of(results, [&rawQuery](const LauncherResult& result) { return result.id == rawQuery; });
    if (!duplicate) {
      results.push_back(makeTypedResult());
    }
  };

  const std::string query = StringUtils::toLower(rawQuery);
  if (query.empty()) {
    const auto limit = std::min(m_lines.size(), kMaxResults);
    std::vector<LauncherResult> results;
    results.reserve(limit);
    for (std::size_t i = 0; i < limit; ++i) {
      results.push_back(makeResult(m_lines[i], 0.0));
    }
    return results;
  }

  std::vector<std::pair<double, const Line*>> scored;
  scored.reserve(m_lines.size());
  for (const auto& line : m_lines) {
    const double s = FuzzyMatch::score(query, line.searchable);
    if (FuzzyMatch::isMatch(s)) {
      scored.emplace_back(s, &line);
    }
  }
  if (scored.empty()) {
    std::vector<LauncherResult> results;
    appendTypedResult(results);
    return results;
  }

  const auto limit = std::min(scored.size(), kMaxResults);
  std::partial_sort(
      scored.begin(), scored.begin() + static_cast<std::ptrdiff_t>(limit), scored.end(),
      [](const auto& a, const auto& b) { return a.first > b.first; }
  );

  std::vector<LauncherResult> results;
  results.reserve(limit);
  for (std::size_t i = 0; i < limit; ++i) {
    results.push_back(makeResult(*scored[i].second, scored[i].first));
  }
  appendTypedResult(results);
  return results;
}

bool ListProvider::activate(const LauncherResult& result) {
  if (!result.providerId.empty() && result.providerId != m_id) {
    return false;
  }
  // Only activate lines this provider actually produced.
  for (const auto& line : m_lines) {
    if (line.raw != result.id) {
      continue;
    }
    if (m_list.onPick.has_value() && !m_list.onPick->empty()) {
      const std::string command = substitutePickTokens(*m_list.onPick, line.raw, result.query.value_or(""));
      return process::launchApplicationCommand(command);
    }
    return m_clipboard != nullptr && m_clipboard->copyText(line.raw);
  }
  if (m_list.allowTyped && result.query.has_value() && result.id == *result.query && !result.id.empty()) {
    if (m_list.onPick.has_value() && !m_list.onPick->empty()) {
      const std::string command = substitutePickTokens(*m_list.onPick, result.id, *result.query);
      return process::launchApplicationCommand(command);
    }
    return m_clipboard != nullptr && m_clipboard->copyText(result.id);
  }
  return false;
}
