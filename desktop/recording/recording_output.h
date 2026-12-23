#pragma once

#include "recording/recorder_service.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace recording {
  // A normal recording owns one reserved file. GSR assigns replay names itself,
  // so each replay session gets a private directory on the destination filesystem.
  class Output {
  public:
    Output() = default;
    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;
    ~Output();
    RecorderService::Result
    prepare(const pollen::desktop::RecordingConfig& config, std::string_view container, RecorderService::Mode mode);
    const std::string& path() const { return m_path; }
    bool started() const;
    bool saved() const;
    RecorderService::Outcome publishReplay(const std::filesystem::path& file) const;

  private:
    std::string m_path;
    std::string m_extension;
    std::string m_replayPattern;
    std::optional<std::filesystem::file_time_type> m_reservedAt;
    bool m_replay = false;
  };
} // namespace recording
