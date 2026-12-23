#pragma once

#include <memory>

class CalendarService;
class SecretCollectionProbe;
class SessionBus;

namespace sdbus {
  class IProxy;
}

namespace security {
  class StorageKeyProvider;
}

// Reopens the encrypted storage and the calendar credentials once the secret service can serve them.
//
// gnome-keyring / kwalletd usually claim org.freedesktop.secrets a moment after Pollen Desktop starts,
// so the first credential lookups report "no provider". The bus name is watched to re-drive the
// consumers that gave up once an owner appears.
//
// The provider may also be present but its collection still locked at startup (PAM holds the password
// but only opens the store on first request; or a fingerprint/autologin session unlocks it a few
// seconds later). The collection set is watched to re-drive consumers once the default collection is
// actually unlocked, so a lookup that lost the startup race recovers without restarting Pollen Desktop.
class SecretServiceWatch {
public:
  SecretServiceWatch(SessionBus& bus, security::StorageKeyProvider& storageKey, CalendarService& calendar);
  ~SecretServiceWatch();

  SecretServiceWatch(const SecretServiceWatch&) = delete;
  SecretServiceWatch& operator=(const SecretServiceWatch&) = delete;

  // Gives each consumer that gave up one attempt per provider appearance or collection unlock.
  void retryConsumers(bool defaultCollectionUnlocked = false);

private:
  void watchBusName();
  void watchCollections();
  void onCollectionChanged();

  SessionBus& m_bus;
  security::StorageKeyProvider& m_storageKey;
  CalendarService& m_calendar;
  std::unique_ptr<sdbus::IProxy> m_busNameWatch;
  std::unique_ptr<sdbus::IProxy> m_collectionWatch;
  std::unique_ptr<SecretCollectionProbe> m_collectionProbe;
  bool m_owned = false;
  bool m_storageKeyRetried = false;
  bool m_calendarRetried = false;
};
