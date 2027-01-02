#pragma once

#include <functional>
#include <string_view>

namespace greeter {
  enum class Message {
    Secret,
    Visible,
    Info,
    Error,
    ScanInfo,
    ScanError,
    FaceInfo,
    FaceError,
    Expired,
    Failed,
    Success
  };
  // Views are valid only for the duration of the callback. Terminal messages end the attempt.
  using Conversation = std::function<void(Message, std::string_view)>;
} // namespace greeter
