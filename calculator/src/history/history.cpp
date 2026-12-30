#include "history.h"

#include <algorithm>
#include <cerrno>
#include <fstream>
#include <glib.h>
#include <nlohmann/json.hpp>
#include <unistd.h>

namespace calc {
  namespace {
    constexpr std::size_t kLimit = 100;
    using Json = nlohmann::json;

    struct SaveContext {
      Json& item;
      void operator()(std::monostate) const {}
      void operator()(Angle angle) const { item["angle"] = angle == Angle::Degrees ? "deg" : "rad"; }
      void operator()(programmer::Format format) const {
        item["word"] = {{"base", format.base}, {"bits", format.bits}, {"signed", format.isSigned}};
      }
    };

    bool valid(const std::string& field) { return !field.empty() && field.size() <= 4096 && !field.contains('\0'); }
  } // namespace

  History::History(const std::filesystem::path& directory) {
    if (!directory.empty()) {
      m_file = directory / "history.json";
      load();
    }
  }

  void History::load() {
    std::error_code ec;
    if (!std::filesystem::exists(m_file, ec)) {
      m_failed = static_cast<bool>(ec);
      return;
    }
    m_remember = true;
    m_failed = true;
    if (!std::filesystem::is_regular_file(m_file, ec) || std::filesystem::file_size(m_file, ec) > 8 * 1024 * 1024) {
      return;
    }
    std::ifstream file(m_file);
    const auto data = Json::parse(file, nullptr, false);
    if (!data.is_array() || data.size() > kLimit) {
      return;
    }
    std::deque<Entry> entries;
    try {
      for (const auto& item : data) {
        Entry entry{
            item.at("expression").get<std::string>(),
            {item.at("result").get<std::string>(), item.at("approximate").get<bool>(),
             item.at("recall").get<std::string>()}
        };
        if (!valid(entry.expression) || !valid(entry.answer.text) || !valid(entry.answer.recall)) {
          return;
        }
        if (const auto angle = item.find("angle"); angle != item.end()) {
          if (*angle == "deg") {
            entry.context = Angle::Degrees;
          } else if (*angle == "rad") {
            entry.context = Angle::Radians;
          } else {
            return;
          }
        }
        if (const auto word = item.find("word"); word != item.end()) {
          const auto& base = word->at("base");
          const auto& bits = word->at("bits");
          // An entry can only describe one mode (calculator-history).
          if (item.contains("angle")
              || !base.is_number_integer()
              || !bits.is_number_integer()
              || !std::ranges::any_of(programmer::widths, [&](auto n) { return bits == n; })
              || !std::ranges::any_of(programmer::bases, [&](const auto& option) { return base == option.value; })) {
            return;
          }
          entry.context = programmer::Format{base.get<int>(), bits.get<unsigned>(), word->at("signed").get<bool>()};
        }
        entries.push_back(std::move(entry));
      }
    } catch (const Json::exception&) {
      return;
    }
    m_entries = std::move(entries);
    m_failed = false;
  }

  bool History::save() const {
    if (m_file.empty() || g_mkdir_with_parents(m_file.parent_path().c_str(), 0700) != 0) {
      return false;
    }
    auto data = Json::array();
    for (const auto& [expression, answer, context] : m_entries) {
      data.push_back(
          {{"expression", expression},
           {"result", answer.text},
           {"approximate", answer.approximate},
           {"recall", answer.recall}}
      );
      std::visit(SaveContext{data.back()}, context);
    }
    const auto bytes = data.dump();
    return g_file_set_contents_full(
               m_file.c_str(), bytes.data(), static_cast<gssize>(bytes.size()), G_FILE_SET_CONTENTS_CONSISTENT, 0600,
               nullptr
           )
        != FALSE;
  }

  void History::add(Entry entry) {
    // Read edits from other windows before appending. Never resurrect cleared or disabled history.
    if (m_remember && !m_failed) {
      History current(m_file.parent_path());
      if (!current.remember()) {
        m_remember = false;
      } else if (!current.failed()) {
        m_entries = std::move(current.m_entries);
      }
      m_failed = current.failed();
    }
    m_entries.push_front(std::move(entry));
    if (m_entries.size() > kLimit) {
      m_entries.pop_back();
    }
    if (m_remember && !m_failed) {
      m_failed = !save();
    }
  }

  void History::clear() {
    m_entries.clear();
    if (m_remember) {
      std::error_code ec;
      m_remember = std::filesystem::exists(m_file, ec);
      m_failed = ec || (m_remember && !save());
    }
  }

  void History::setRemember(bool enabled) {
    if (enabled == m_remember) {
      return;
    }
    if (enabled) {
      m_failed = !save();
    } else {
      m_failed = ::unlink(m_file.c_str()) != 0 && errno != ENOENT;
    }
    if (!m_failed) {
      m_remember = enabled;
    }
  }
} // namespace calc
