#pragma once

#include <string>

namespace greeter::manager {
  inline constexpr int kVT = POLLEN_LOGIN_VT;
  int activeTerminal();

  // Keep the reservation open from the PAM conversation through session cleanup.
  class Terminal {
  public:
    Terminal() = default;
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;
    ~Terminal();
    bool reserve(int previous);
    int number() const { return m_number; }
    static bool activate(int from, int to);
    static void restore(int vt);

  private:
    int m_number = 0;
    int m_fd = -1;
  };
} // namespace greeter::manager
