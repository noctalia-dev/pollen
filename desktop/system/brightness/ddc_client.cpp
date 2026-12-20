#include "system/brightness/ddc_client.h"

#include "core/log.h"
#include "system/process/process.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>

namespace {

  constexpr Logger kLog("brightness");

  std::optional<int> parseTrailingInteger(std::string_view input) {
    std::size_t end = input.size();
    while (end > 0 && !std::isdigit(static_cast<unsigned char>(input[end - 1]))) {
      --end;
    }
    if (end == 0) {
      return std::nullopt;
    }

    std::size_t start = end;
    while (start > 0 && std::isdigit(static_cast<unsigned char>(input[start - 1])) != 0) {
      --start;
    }
    if (start == end) {
      return std::nullopt;
    }

    int value = 0;
    const auto result = std::from_chars(input.data() + start, input.data() + end, value);
    if (result.ec != std::errc{} || result.ptr != input.data() + end) {
      return std::nullopt;
    }
    return value;
  }

  std::string normalizeConnectorName(std::string_view raw) {
    std::string connector = StringUtils::trim(raw);
    if (connector.starts_with("card")) {
      const auto dash = connector.find('-');
      if (dash != std::string::npos) {
        connector = connector.substr(dash + 1);
      }
    }
    return connector;
  }

  std::vector<std::string> detectArgs(const std::vector<std::string>& ignoreMmids) {
    std::vector<std::string> args{"ddcutil", "--noconfig"};
    for (const auto& mmid : ignoreMmids) {
      args.emplace_back("--ignore-mmid");
      args.push_back(mmid);
    }
    args.emplace_back("detect");
    return args;
  }

} // namespace

namespace brightness::ddc {

  std::optional<int> parseI2cBus(std::string_view line) {
    const std::size_t pathPos = line.find("/dev/i2c-");
    if (pathPos != std::string::npos) {
      return parseTrailingInteger(line.substr(pathPos));
    }
    return parseTrailingInteger(line);
  }

  std::optional<std::pair<int, int>> parseVcpBrightness(const std::string& output) {
    std::size_t start = 0;
    while (start <= output.size()) {
      const std::size_t end = output.find('\n', start);
      const std::string line = output.substr(start, end == std::string::npos ? output.size() - start : end - start);
      const std::string lower = StringUtils::toLower(line);
      const std::size_t currentPos = lower.find("current value");
      const std::size_t maxPos = lower.find("max value");
      if (currentPos == std::string::npos || maxPos == std::string::npos || maxPos <= currentPos) {
        if (end == std::string::npos) {
          break;
        }
        start = end + 1;
        continue;
      }

      const auto current = parseTrailingInteger(line.substr(currentPos, maxPos - currentPos));
      const auto max = parseTrailingInteger(line.substr(maxPos));
      if (current.has_value() && max.has_value() && *max > 0) {
        return std::pair<int, int>{*current, *max};
      }

      if (end == std::string::npos) {
        break;
      }
      start = end + 1;
    }
    return std::nullopt;
  }

  std::vector<std::string> baseArgs(int bus) {
    return {"ddcutil", "--noconfig", "--enable-dynamic-sleep", "--sleep-multiplier",
            "0.1",     "--bus",      std::to_string(bus)};
  }

  CommandResult runCommandCapture(
      const std::vector<std::string>& args, std::chrono::milliseconds timeout,
      const std::shared_ptr<std::atomic<bool>>& cancel
  ) {
    if (cancel->load(std::memory_order_relaxed)) {
      return {.cancelled = true};
    }

    process::RunOptions options;
    options.timeout = timeout;
    options.cancel = cancel;
    process::RunResult runResult = process::runSync(args, options);

    std::string output = std::move(runResult.out);
    if (!runResult.err.empty()) {
      if (!output.empty()) {
        output += '\n';
      }
      output += runResult.err;
    }

    const bool cancelled = cancel->load(std::memory_order_relaxed);
    return {
        .launched = runResult.exitCode >= 0,
        .timedOut = runResult.timedOut && !cancelled,
        .cancelled = cancelled,
        .exitCode = runResult.exitCode,
        .output = std::move(output),
    };
  }

  std::optional<std::pair<int, int>> queryBrightness(
      int bus, std::chrono::milliseconds timeout, std::string* detailOut,
      const std::shared_ptr<std::atomic<bool>>& cancel
  ) {
    auto args = baseArgs(bus);
    args.emplace_back("getvcp");
    args.emplace_back("10");

    const CommandResult result = runCommandCapture(args, timeout, cancel);
    if (detailOut != nullptr) {
      *detailOut = result.output;
    }
    if (!result.launched || result.timedOut || result.cancelled || result.exitCode != 0) {
      return std::nullopt;
    }
    return parseVcpBrightness(result.output);
  }

  DetectResult detectDisplays(std::chrono::milliseconds timeout, const DetectJob& job, std::string* detailOut) {
    const auto& cancel = job.cancel;
    auto args = detectArgs(job.ignoreMmids);
    const CommandResult detectResult = runCommandCapture(args, timeout, cancel);
    if (detailOut != nullptr) {
      *detailOut = detectResult.output;
    }
    if (detectResult.cancelled) {
      return {};
    }
    if (!detectResult.launched) {
      kLog.warn("ddcutil detect could not be launched");
      return {};
    }
    if (detectResult.timedOut) {
      kLog.warn("ddcutil detect timed out after {}ms", timeout.count());
      return {};
    }
    if (detectResult.exitCode != 0) {
      kLog.warn(
          "ddcutil detect failed with exit code {}: {}", detectResult.exitCode, StringUtils::trim(detectResult.output)
      );
      return {};
    }

    DetectResult result;
    Candidate current;
    bool inDisplay = false;

    auto flushCurrent = [&] {
      if (cancel->load(std::memory_order_relaxed)) {
        current = Candidate{};
        return;
      }
      if (inDisplay && current.bus >= 0 && !current.connectorName.empty()) {
        std::string connector = current.connectorName;
        if (const auto pin = job.pinnedConnectors.find(current.bus); pin != job.pinnedConnectors.end()) {
          connector = pin->second;
        } else if (std::ranges::any_of(job.pinnedConnectors, [&connector](const auto& entry) {
                     return entry.second == connector;
                   })) {
          current = Candidate{};
          return;
        }
        if (!job.connectors.contains(connector)) {
          current = Candidate{};
          return;
        }
        result.reportedDisplays.emplace(connector, current.bus);
        if (job.controlledDisplays.contains({connector, current.bus})) {
          current = Candidate{};
          return;
        }
        if (const auto epoch = job.writeEpochs.find({connector, current.bus}); epoch != job.writeEpochs.end()) {
          current.writeEpoch = epoch->second;
        }
        std::string getvcpDetail;
        const auto brightness = queryBrightness(current.bus, kQueryTimeout, &getvcpDetail, cancel);
        if (brightness.has_value()) {
          current.currentRaw = brightness->first;
          current.maxRaw = brightness->second;
        } else if (!cancel->load(std::memory_order_relaxed)) {
          kLog.warn(
              "ddcutil: skipping bus {} because brightness query failed: {}", current.bus,
              StringUtils::trim(getvcpDetail)
          );
        }
        if (current.currentRaw >= 0 && current.maxRaw > 0) {
          result.candidates.push_back(current);
        }
      }
      current = Candidate{};
    };

    std::size_t start = 0;
    while (start <= detectResult.output.size()) {
      const std::size_t end = detectResult.output.find('\n', start);
      const std::string line = StringUtils::trim(
          detectResult.output.substr(start, end == std::string::npos ? detectResult.output.size() - start : end - start)
      );
      if (line.starts_with("Display ")) {
        flushCurrent();
        inDisplay = !line.starts_with("Display not found");
      } else if (line.starts_with("Invalid display") || line.starts_with("DDC_disabled")) {
        flushCurrent();
        inDisplay = false;
      } else if (line.starts_with("I2C bus:")) {
        if (const auto bus = parseI2cBus(line); bus.has_value()) {
          current.bus = *bus;
        }
      } else if (line.starts_with("DRM connector:")) {
        current.connectorName = normalizeConnectorName(line.substr(std::strlen("DRM connector:")));
      } else if (line.starts_with("DRM_connector:")) {
        current.connectorName = normalizeConnectorName(line.substr(std::strlen("DRM_connector:")));
      } else if (line.starts_with("Monitor:")) {
        current.label = StringUtils::trim(line.substr(std::strlen("Monitor:")));
      } else if (line.starts_with("Model:") && current.label.empty()) {
        current.label = StringUtils::trim(line.substr(std::strlen("Model:")));
      }

      if (end == std::string::npos) {
        break;
      }
      start = end + 1;
    }

    flushCurrent();
    if (cancel->load(std::memory_order_relaxed)) {
      return {};
    }
    kLog.info("ddcutil detect parsed {} candidate display(s)", result.candidates.size());
    return result;
  }

} // namespace brightness::ddc
