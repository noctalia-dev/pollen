#pragma once

#include "notification/notification_manager.h"

#include <filesystem>
#include <string>
#include <utility>

namespace notify {

  inline NotificationManager*& instancePtr() {
    static NotificationManager* ptr = nullptr;
    return ptr;
  }

  inline void setInstance(NotificationManager* manager) { instancePtr() = manager; }

  inline NotificationManager* instance() { return instancePtr(); }

  // Make opening the file the default action and keep any feature-specific buttons after it.
  void addFileActions(NotificationRequest& request, const std::filesystem::path& path, const std::string& openGlyph);

  inline void error(std::string app, std::string title, std::string body) {
    if (auto* m = instancePtr()) {
      m->addInternal(std::move(app), std::move(title), std::move(body), Urgency::Critical);
    }
  }

  inline void info(std::string app, std::string title, std::string body) {
    if (auto* m = instancePtr()) {
      m->addInternal(std::move(app), std::move(title), std::move(body));
    }
  }

} // namespace notify
