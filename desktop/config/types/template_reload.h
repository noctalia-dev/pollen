#pragma once
#include <csignal>
#include <string>
#include <vector>

namespace pollen::desktop::theme {

  struct TemplateReload {
    std::string process;
    std::string signal;
    std::vector<std::string> command;

    bool operator==(const TemplateReload&) const = default;

    int signalNumber() const {
      if (signal == "SIGUSR1") {
        return SIGUSR1;
      }
      if (signal == "SIGUSR2") {
        return SIGUSR2;
      }
      if (signal == "SIGHUP") {
        return SIGHUP;
      }
      return 0;
    }
  };
} // namespace pollen::desktop::theme
