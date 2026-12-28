#pragma once

#include <csignal>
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
    static bool start(int watch, const volatile sig_atomic_t& cancelled);
    bool reserve(int previous);
    static bool claim(int vt);
    static void restoreCursor(int vt);
    static void release(int vt, int watch);
    int number() const { return m_number; }
    static bool activate(int from, int to);
    static void restore(int vt);

  private:
    int m_number = 0;
    int m_fd = -1;
  };
} // namespace greeter::manager
