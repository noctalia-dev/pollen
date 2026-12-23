#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace scripting {

  // Cuts streamed output into lines, dropping the line ending.
  class LineBuffer {
  public:
    template <typename Emit> void append(std::string_view chunk, const Emit& emit) {
      m_pending.append(chunk);
      std::size_t pos = 0;
      while ((pos = m_pending.find('\n')) != std::string::npos) {
        std::string line = m_pending.substr(0, pos);
        m_pending.erase(0, pos + 1);
        if (!line.empty() && line.back() == '\r') {
          line.pop_back();
        }
        emit(std::move(line));
      }
      if (m_pending.size() > kMaxLineBytes) {
        m_pending.clear(); // drop a pathological unbounded line
      }
    }

  private:
    // Protects against a source spewing one unbounded line with no newline.
    static constexpr std::size_t kMaxLineBytes = 64 * 1024;

    std::string m_pending;
  };

} // namespace scripting
