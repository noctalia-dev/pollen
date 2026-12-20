#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

// ddcutil subprocess client and output parsers (used by BrightnessService).
namespace brightness::ddc {

  inline constexpr std::chrono::milliseconds kDetectTimeout{15000};
  inline constexpr std::chrono::milliseconds kQueryTimeout{10000};
  inline constexpr std::chrono::milliseconds kSetTimeout{8000};

  struct CommandResult {
    bool launched = false;
    bool timedOut = false;
    bool cancelled = false;
    int exitCode = -1;
    std::string output;
  };

  struct Candidate {
    std::string connectorName;
    std::string label;
    int bus = -1;
    int currentRaw = -1;
    int maxRaw = 100;
    std::uint64_t writeEpoch = 0;
  };

  struct DetectResult {
    std::vector<Candidate> candidates;
    std::set<std::pair<std::string, int>> reportedDisplays;
  };

  struct DetectJob {
    std::uint64_t generation = 0;
    std::uint64_t discoveryEpoch = 0;
    std::chrono::steady_clock::time_point dueAt;
    std::vector<std::string> ignoreMmids;
    std::set<std::string> connectors;
    std::map<int, std::string> pinnedConnectors;
    std::set<std::pair<std::string, int>> controlledDisplays;
    std::map<std::pair<std::string, int>, std::uint64_t> writeEpochs;
    std::shared_ptr<std::atomic<bool>> cancel;
  };

  std::optional<int> parseI2cBus(std::string_view line);
  std::optional<std::pair<int, int>> parseVcpBrightness(const std::string& output);
  std::vector<std::string> baseArgs(int bus);
  CommandResult runCommandCapture(
      const std::vector<std::string>& args, std::chrono::milliseconds timeout,
      const std::shared_ptr<std::atomic<bool>>& cancel
  );
  std::optional<std::pair<int, int>> queryBrightness(
      int bus, std::chrono::milliseconds timeout, std::string* detailOut,
      const std::shared_ptr<std::atomic<bool>>& cancel
  );
  DetectResult detectDisplays(std::chrono::milliseconds timeout, const DetectJob& job, std::string* detailOut);

} // namespace brightness::ddc
