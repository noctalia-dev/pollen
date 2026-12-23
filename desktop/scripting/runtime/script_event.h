#pragma once

#include "scripting/script_arg.h"
#include "scripting/script_runtime_types.h"
#include "system/process/process.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <variant>

namespace scripting {

  // The Luau callback an asynchronous result belongs to. `hostId` tells a result for the
  // current host from one that outlived a reload.
  struct ScriptCallbackTarget {
    std::uint64_t hostId = 0;
    int callbackRef = 0;
  };

  struct ReloadEvent {
    std::string chunkName;
    std::string source;
    // nullopt keeps the owner's context from the latest call.
    std::optional<ScriptSnapshot> snapshot;
  };

  struct StopEvent {
    // SIGINT/SIGTERM for signal-driven process shutdown, otherwise 0.
    int signal = 0;
    // Identifies why the runtime is being destroyed.
    ScriptExitReason reason = ScriptExitReason::Reload;
  };

  // One periodic update().
  struct UpdateEvent {
    ScriptSnapshot snapshot;
  };

  // Calls a global of the script by name.
  struct CallEvent {
    std::string functionName;
    // Pushed in order.
    ScriptArgs args;
    ScriptSnapshot snapshot;
    // When set, a newer call with the same key supersedes this one while it is still
    // queued (only the latest payload matters, e.g. onAudioSpectrum frames). IPC and
    // other callbacks leave this unset so every event is delivered.
    std::optional<std::string> coalesceKey;
    // When true, this event may be dropped to make room once the queue is full
    // (state-echo callbacks such as onHover, where a missed edge is harmless).
    bool droppable = false;
    UiSession session = UiSession::None;
  };

  // A notification button click: calls the entry's onAction global by name, so it survives a hot reload. Unlike a
  // CallEvent it keeps the owner's snapshot context and only adds the activation token.
  struct NotificationActionEvent {
    std::string functionName;
    ScriptArgs args;
    std::string activationToken;
  };

  struct SettingsChangedEvent {
    // The new seeded settings snapshot to swap in, or nullopt when only a shell config
    // value read via getSetting changed.
    std::optional<ScriptSettings> newSettings;
  };

  struct CommandResultEvent {
    ScriptCallbackTarget target;
    process::RunResult result;
  };

  struct FileResultEvent {
    ScriptCallbackTarget target;
    bool ok = false;
    std::string data;
    std::string error;
  };

  struct ProcessMatchResultEvent {
    ScriptCallbackTarget target;
    bool matched = false;
  };

  struct HttpResultEvent {
    ScriptCallbackTarget target;
    bool ok = false;
    int status = 0;
    std::string body;
    bool isDownload = false;
  };

  struct SoundLoadResultEvent {
    ScriptCallbackTarget target;
    bool ok = false;
    std::string error;
  };

  struct ColorPickerResultEvent {
    ScriptCallbackTarget target;
    // nullopt on cancellation.
    std::optional<std::string> color;
  };

  struct UmbrielActionResultEvent {
    ScriptCallbackTarget target;
    // nullopt when the action was accepted.
    std::optional<std::string> error;
  };

  struct StateWatchEvent {
    ScriptCallbackTarget target;
    // The changed value as JSON.
    std::string json;
  };

  struct IdleWatchEvent {
    ScriptCallbackTarget target;
    // True on idled, false on resumed.
    bool idle = false;
  };

  struct NightLightWatchEvent {
    ScriptCallbackTarget target;
    ScriptNightLightState state;
  };

  struct CompositorEvent {
    ScriptCallbackTarget target;
    std::string name;
    // Null for "reset".
    std::shared_ptr<const nlohmann::json> data;
  };

  struct StreamLineEvent {
    ScriptCallbackTarget target;
    std::string line;
  };

  // The process of a stream ended, and every line it wrote is queued ahead of this.
  struct StreamExitEvent {
    ScriptCallbackTarget target;
  };

  // For HTTP streams the callback ref is the stream key.
  struct HttpStreamLineEvent {
    ScriptCallbackTarget target;
    std::string line;
  };

  struct HttpStreamClosedEvent {
    ScriptCallbackTarget target;
    bool ok = false;
    int status = 0;
  };

  using ScriptEventPayload = std::variant<
      UpdateEvent, ReloadEvent, StopEvent, CallEvent, NotificationActionEvent, SettingsChangedEvent, CommandResultEvent,
      FileResultEvent, ProcessMatchResultEvent, HttpResultEvent, SoundLoadResultEvent, ColorPickerResultEvent,
      UmbrielActionResultEvent, StateWatchEvent, IdleWatchEvent, NightLightWatchEvent, CompositorEvent, StreamLineEvent,
      StreamExitEvent, HttpStreamLineEvent, HttpStreamClosedEvent>;

  struct ScriptEvent {
    // The load this event belongs to. Results of an older load are dropped.
    std::uint64_t generation = 0;
    ScriptEventPayload payload;
  };

  // Queues an event for the runtime it was made for, from any thread. Returns false when that runtime refused the
  // event. A runtime that is already gone needs nothing, so it counts as delivered.
  using ScriptEventSink = std::function<bool(ScriptEventPayload)>;

} // namespace scripting
