#pragma once

namespace pollen::desktop::ipc::calendar {
  inline constexpr auto page = "calendar";

  inline constexpr auto enabled = "enabled";
  inline constexpr auto offline = "offline";
  inline constexpr auto revision = "revision";
  inline constexpr auto accounts = "accounts";
  inline constexpr auto operation = "operation";
  inline constexpr auto token = "token";
  inline constexpr auto result = "result";

  inline constexpr auto id = "id";
  inline constexpr auto type = "type";
  inline constexpr auto provider = "provider";
  inline constexpr auto name = "name";
  inline constexpr auto color = "color";
  inline constexpr auto username = "username";
  inline constexpr auto serverUrl = "server_url";
  inline constexpr auto path = "path";
  inline constexpr auto calendars = "calendars";
  inline constexpr auto fileCredentials = "file_credentials";
  inline constexpr auto managedEndpoint = "managed_endpoint";
  inline constexpr auto removable = "removable";
  inline constexpr auto status = "status";
  inline constexpr auto action = "action";
  inline constexpr auto connect = "connect";
  inline constexpr auto sources = "sources";
  inline constexpr auto defaultSelected = "default_selected";
  inline constexpr auto selected = "selected";

  inline constexpr auto create = "create";
  inline constexpr auto fields = "fields";
  inline constexpr auto password = "password";
  inline constexpr auto activationToken = "activation_token";

  inline constexpr auto google = "google";
  inline constexpr auto caldav = "caldav";
  inline constexpr auto icloud = "icloud";
  inline constexpr auto custom = "custom";
  inline constexpr auto ics = "ics";
  inline constexpr auto vdir = "vdir";

  inline constexpr auto edit = "edit";
  inline constexpr auto retry = "retry";
  inline constexpr auto reconnect = "reconnect";
  inline constexpr auto idle = "idle";
  inline constexpr auto pending = "pending";
  inline constexpr auto success = "success";
  inline constexpr auto failed = "failed";

  inline constexpr auto invalidId = "invalid-id";
  inline constexpr auto duplicateId = "duplicate-id";
  inline constexpr auto invalidField = "invalid-field";
  inline constexpr auto invalidUrl = "invalid-url";
  inline constexpr auto invalidPath = "invalid-path";
  inline constexpr auto invalidSelection = "invalid-selection";
  inline constexpr auto notRemovable = "not-removable";
  inline constexpr auto stale = "stale";
  inline constexpr auto busy = "busy";
  inline constexpr auto paused = "paused";
  inline constexpr auto missingCredential = "missing-credential";
  inline constexpr auto unavailable = "unavailable";
  inline constexpr auto cancelled = "cancelled";
  inline constexpr auto locked = "locked";
  inline constexpr auto backendError = "backend-error";
  inline constexpr auto fileError = "file-error";
  inline constexpr auto configError = "config-error";
  inline constexpr auto cleanupError = "cleanup-error";
} // namespace pollen::desktop::ipc::calendar
