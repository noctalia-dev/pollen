#include "notification/notifications.h"

#include "i18n/i18n.h"
#include "net/url_open.h"

namespace notify {
  void addFileActions(NotificationRequest& request, const std::filesystem::path& path, const std::string& openGlyph) {
    const auto open = i18n::tr("notifications.actions.open");
    request.actionIcons = true;
    request.actions.insert(
        request.actions.begin(),
        {"default", open, openGlyph, open, "folder-open", i18n::tr("notifications.actions.show-in-folder")}
    );
    request.actionHandler =
        [path, openGlyph, other = std::move(request.actionHandler)](const std::string& key, const std::string& token) {
          if (key == "default" || key == openGlyph) {
            (void)net::openFile(path, token);
          } else if (key == "folder-open") {
            (void)net::revealFile(path, token);
          } else if (other) {
            other(key, token);
          }
        };
  }
} // namespace notify
