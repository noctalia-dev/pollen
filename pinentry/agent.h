#pragma once

#include <assuan.h>
#include <optional>
#include <string_view>

namespace pollen::pinentry {
  // A single prompt owns the agent pipe until it replies or is dismissed.
  class Agent {
  public:
    explicit Agent(assuan_context_t context);
    ~Agent();
    Agent(const Agent&) = delete;
    Agent& operator=(const Agent&) = delete;

    bool disconnected() const { return m_disconnected; }
    bool checking() const { return m_checking; }
    void checkQuality(std::string_view secret);
    std::optional<int> takeScore();
    gpg_error_t sendSecret(std::string_view secret, bool repeated);

  private:
    void watch();
    void receive();
    static gpg_error_t qualityReply(void* data, gpg_error_t error, unsigned char* buffer, std::size_t length);

    assuan_context_t m_context;
    unsigned int m_source = 0;
    bool m_disconnected = false;
    bool m_checking = false;
    std::optional<int> m_score;
  };
} // namespace pollen::pinentry
