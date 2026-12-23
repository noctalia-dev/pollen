#include "dbus/secret/secret_service_watch.h"

#include "calendar/calendar_service.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "dbus/secret/secret_collection_probe.h"
#include "dbus/session_bus.h"
#include "security/storage_key_provider.h"

#include <string>

namespace {
  constexpr Logger kLog("app");
} // namespace

SecretServiceWatch::SecretServiceWatch(
    SessionBus& bus, security::StorageKeyProvider& storageKey, CalendarService& calendar
)
    : m_bus(bus), m_storageKey(storageKey), m_calendar(calendar) {
  watchBusName();
  watchCollections();
}

SecretServiceWatch::~SecretServiceWatch() = default;

void SecretServiceWatch::watchBusName() {
  m_busNameWatch = sdbus::createProxy(
      m_bus.connection(), sdbus::ServiceName{"org.freedesktop.DBus"}, sdbus::ObjectPath{"/org/freedesktop/DBus"}
  );
  m_busNameWatch->uponSignal("NameOwnerChanged")
      .onInterface("org.freedesktop.DBus")
      .call([this](const std::string& name, const std::string& /*oldOwner*/, const std::string& newOwner) {
        if (name != secret_service::kBusName) {
          return;
        }
        if (m_collectionProbe != nullptr) {
          m_collectionProbe->invalidate();
        }
        m_owned = !newOwner.empty();
        if (!m_owned) {
          return;
        }
        // A provider that just showed up is a fresh chance for every consumer that gave up.
        m_storageKeyRetried = false;
        m_calendarRetried = false;
        kLog.info("secret service provider appeared on {}", secret_service::kBusName);
        DeferredCall::callLater([this] {
          const bool retryWillProbeCollection = m_storageKey.state() == security::StorageKeyState::DeniedOrLocked;
          retryConsumers();
          if (!retryWillProbeCollection) {
            onCollectionChanged();
          }
        });
      });

  // The provider may have claimed the name between our first lookup and this watch. Consumers are
  // still opening at this point, so their change callbacks drive the actual retry.
  try {
    bool hasOwner = false;
    m_busNameWatch->callMethod("NameHasOwner")
        .onInterface("org.freedesktop.DBus")
        .withArguments(std::string{secret_service::kBusName})
        .storeResultsTo(hasOwner);
    m_owned = hasOwner;
  } catch (const sdbus::Error& e) {
    kLog.debug("secret service NameHasOwner failed: {}", e.what());
  }
}

void SecretServiceWatch::watchCollections() {
  try {
    m_collectionWatch = sdbus::createProxy(
        m_bus.connection(), sdbus::ServiceName{secret_service::kBusName}, sdbus::ObjectPath{secret_service::kObjectPath}
    );
    m_collectionProbe = std::make_unique<SecretCollectionProbe>(m_bus, [this](bool unlocked) {
      if (!unlocked || !m_owned) {
        return;
      }
      // Reachable and unlocked now: give every consumer that gave up at startup a fresh attempt. The
      // follow-up lookup reads the unlocked collection without raising a prompt.
      m_storageKeyRetried = false;
      m_calendarRetried = false;
      kLog.info("secret service default collection unlocked; reopening consumers");
      retryConsumers(true);
    });
    // A collection appearing or changing is our cue that the default one may have just unlocked.
    const auto onCollectionEvent = [this](const sdbus::ObjectPath& /*collection*/) {
      DeferredCall::callLater([this] { onCollectionChanged(); });
    };
    m_collectionWatch->uponSignal("CollectionChanged").onInterface(secret_service::kInterface).call(onCollectionEvent);
    m_collectionWatch->uponSignal("CollectionCreated").onInterface(secret_service::kInterface).call(onCollectionEvent);
    // The collection can unlock during startup before this watch exists (the first lookup then
    // loses that race), and that transition emits no further signal. Check the current state once
    // so a consumer that already gave up is re-driven immediately.
    DeferredCall::callLater([this] { onCollectionChanged(); });
  } catch (const sdbus::Error& e) {
    kLog.debug("secret service collection watch setup failed: {}", e.what());
    m_collectionProbe.reset();
    m_collectionWatch.reset();
  }
}

void SecretServiceWatch::onCollectionChanged() {
  if (!m_owned || m_collectionProbe == nullptr) {
    return;
  }
  m_collectionProbe->request();
}

void SecretServiceWatch::retryConsumers(bool defaultCollectionUnlocked) {
  if (!m_owned) {
    return;
  }
  // A locked storage key is only worth reopening once the collection is actually unlocked: a lookup
  // then reads silently, whereas retrying while still locked would raise a second keyring prompt.
  const security::StorageKeyState storageKeyState = m_storageKey.state();
  if (!m_storageKeyRetried
      && (storageKeyState == security::StorageKeyState::Unavailable
          || (storageKeyState == security::StorageKeyState::DeniedOrLocked && defaultCollectionUnlocked))) {
    m_storageKeyRetried = true;
    kLog.info("secret service is running; reopening encrypted storage");
    DeferredCall::callLater([this] { m_storageKey.retry(); });
  } else if (!m_storageKeyRetried && storageKeyState == security::StorageKeyState::DeniedOrLocked) {
    onCollectionChanged();
  }
  const calendar::CredentialState calendarCredentialState = m_calendar.credentialState();
  const bool calendarRetryNeeded = calendarCredentialState == calendar::CredentialState::Unavailable
      || calendarCredentialState == calendar::CredentialState::DeniedOrLocked
      || m_calendar.hasMissingRefreshTokens();
  if (!m_calendarRetried && calendarRetryNeeded) {
    m_calendarRetried = true;
    kLog.info("secret service is running; reopening calendar credentials");
    DeferredCall::callLater([this] { m_calendar.reopenCredentials(); });
  }
}
