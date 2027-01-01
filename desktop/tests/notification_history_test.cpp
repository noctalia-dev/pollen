#include "notification/notification_display_name.h"
#include "notification/notification_history_store.h"
#include "notification/notification_manager.h"
#include "security/secure_buffer.h"
#include "test_check.h"

#include <cstdint>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <string>

int main() {
  const auto web = notificationDisplayText({.summary = "Sender", .body = "web.example.org\r\n\r\nHello\n\nWorld"});
  TEST_CHECK(web.summary == "Sender");
  TEST_CHECK(web.site == "web.example.org");
  TEST_CHECK(web.body == "Hello\n\nWorld");
  TEST_CHECK(notificationDisplayText({.body = "web.example.org\nHello"}).site == "web.example.org");
  TEST_CHECK(notificationDisplayText({.body = "example.org\n\nHello"}).site == "example.org");
  TEST_CHECK(notificationDisplayText({.body = "report.pdf\nSaved to Downloads"}).site.empty());
  const auto titled = notificationDisplayText({.summary = "Sender\nhttps://example.org", .body = "Hello"});
  TEST_CHECK(titled.summary == "Sender");
  TEST_CHECK(titled.site == "https://example.org");
  TEST_CHECK(titled.body == "Hello");
  for (const auto* body :
       {"example.org", "web.example.org\n\n", "Please visit example.org\n\nHello", "1.2.3\nHello",
        "First line\n\nSecond line"}) {
    const auto text = notificationDisplayText({.summary = "Message", .body = body});
    TEST_CHECK(text.site.empty());
    TEST_CHECK(text.body == body);
  }

  NotificationManager manager;
  const auto group = [&](std::uint32_t id) {
    const auto* entry = manager.findHistoryEntry(id);
    TEST_CHECK(entry);
    return notificationGroupKey(entry->notification);
  };

  NotificationRequest message{
      .appName = "Vesktop",
      .summary = "Hello",
      .icon = "vesktop",
      .imageData = NotificationImageData{.width = 1, .height = 1, .rowStride = 4, .data = {255, 0, 0, 255}},
      .desktopEntry = "vesktop.desktop",
  };
  const auto first = manager.addOrReplace(message);
  // Two people can send the same text within the duplicate suppression window.
  message.imageData->data = {0, 0, 255, 255};
  const auto second = manager.addOrReplace(message);
  TEST_CHECK(first != second);
  TEST_CHECK(group(first) == group(second));
  TEST_CHECK(
      manager.findHistoryEntry(first)->notification.imageData
      != manager.findHistoryEntry(second)->notification.imageData
  );

  message.summary = "Another channel";
  message.icon = "different-fallback";
  const auto third = manager.addOrReplace(message);
  TEST_CHECK(group(second) == group(third));
  message.replacesId = third;
  message.imageData->data = {255, 0, 0, 255};
  TEST_CHECK(manager.addOrReplace(message) == third);
  TEST_CHECK(group(first) == group(third));

  // Avatars can also arrive as temporary files, remote URLs, or be absent altogether.
  for (const auto* icon : {"file:///tmp/avatar-1.png", "/tmp/avatar-2.png", "https://example.org/avatar.png", ""}) {
    const auto id = manager.addOrReplace(
        {.appName = "Vesktop",
         .summary = "Another person",
         .icon = icon,
         .iconIsAppIcon = true,
         .desktopEntry = "vesktop"}
    );
    TEST_CHECK(group(id) == group(first));
  }
  NotificationRequest mail{.appName = "Mail", .summary = "Plans", .icon = "mail", .iconIsAppIcon = true};
  const auto inbox = manager.addOrReplace(mail);
  mail.summary = "Receipt";
  TEST_CHECK(group(inbox) == group(manager.addOrReplace(mail)));
  mail.icon = "calendar";
  TEST_CHECK(group(inbox) != group(manager.addOrReplace(mail)));
  mail.icon = "mail";
  mail.appName = "Other";
  TEST_CHECK(group(inbox) != group(manager.addOrReplace(mail)));

  // Entries that arrive after the ids were collected must survive a bulk removal and stay reachable.
  NotificationManager cleared;
  const auto oldest = cleared.addOrReplace({.appName = "Mail", .summary = "One"});
  const auto older = cleared.addOrReplace({.appName = "Mail", .summary = "Two"});
  const auto arrival = cleared.addOrReplace({.appName = "Mail", .summary = "Three"});
  const auto serialBefore = cleared.changeSerial();
  cleared.removeHistoryEntries({oldest, older});
  TEST_CHECK(cleared.changeSerial() != serialBefore);
  TEST_CHECK(cleared.history().size() == 1);
  TEST_CHECK(cleared.findHistoryEntry(oldest) == nullptr);
  const auto* kept = cleared.findHistoryEntry(arrival);
  TEST_CHECK(kept && kept->notification.summary == "Three");

  // Restored history and live messages must agree even after preview compression.
  TEST_CHECK(security::initializeSecurityPrimitives());
  const auto key = security::SecureKey::generate();
  TEST_CHECK(key);
  auto dir = (std::filesystem::temp_directory_path() / "pollen-history-XXXXXX").string();
  TEST_CHECK(::mkdtemp(dir.data()));
  const auto path = std::filesystem::path(dir) / "history.enc";
  std::deque<NotificationHistoryEntry> restored;
  std::uint32_t next = 0;
  std::uint64_t serial = 0;
  TEST_CHECK(saveNotificationHistoryToFile(path, manager.history(), 100, manager.changeSerial(), *key));
  TEST_CHECK(loadNotificationHistoryFromFile(path, restored, next, serial, *key));
  TEST_CHECK(restored.size() == manager.history().size());
  TEST_CHECK(restored.front().notification.imageData);
  for (const auto& entry : restored) {
    TEST_CHECK(notificationGroupKey(entry.notification) == group(entry.notification.id));
  }
  std::filesystem::remove_all(dir);
}
