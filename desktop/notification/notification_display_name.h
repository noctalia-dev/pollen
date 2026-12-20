#pragma once

#include <string>

struct Notification;

struct NotificationDisplayText {
  std::string summary;
  std::string site;
  std::string body;
};

NotificationDisplayText notificationDisplayText(const Notification& notification);

// Best-effort human-readable app label for notification UI (toast, history, control center).
std::string notificationDisplayAppName(const Notification& notification);

// A group represents the app, while each message keeps its own avatar or preview.
std::string notificationGroupKey(const Notification& notification);
std::string notificationGroupIcon(const Notification& notification);
