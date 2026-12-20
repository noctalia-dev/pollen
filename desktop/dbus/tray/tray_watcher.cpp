#include "dbus/tray/tray_watcher.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "dbus/session_bus.h"

#include <unistd.h>

namespace {

  const sdbus::ServiceName kWatcherBusName{"org.kde.StatusNotifierWatcher"};
  const sdbus::ObjectPath kWatcherObjectPath{"/StatusNotifierWatcher"};
  constexpr auto kWatcherInterface = "org.kde.StatusNotifierWatcher";
  constexpr auto kDbusInterface = "org.freedesktop.DBus";
  constexpr auto kWatcherTimeout = std::chrono::milliseconds(1000);
  constexpr Logger kLog("tray");

} // namespace

TrayWatcher::TrayWatcher(SessionBus& bus, Hooks hooks) : m_bus(bus), m_hooks(std::move(hooks)) {}

TrayWatcher::~TrayWatcher() = default;

void TrayWatcher::start(sdbus::IProxy& dbus) {
  m_dbus = &dbus;
  if (externalWatcherHasOwner()) {
    startAsClient();
  } else {
    startAsOwner();
  }
}

void TrayWatcher::onOwnerChanged(const std::string& old_owner) {
  if (m_watcherRole == Role::Client) {
    if (!old_owner.empty()) {
      disconnectExternal();
    }
    DeferredCall::callLater([this] {
      if (m_watcherRole != Role::Client) {
        return;
      }
      if (externalWatcherHasOwner()) {
        connectToExternal();
        return;
      }
      try {
        startAsOwner();
      } catch (const sdbus::Error& e) {
        kLog.warn("tray failed to take over {}: {}", std::string{kWatcherBusName}, e.what());
        m_watcherObject.reset();
        m_watcherRole = Role::Client;
        m_hostRegistered = false;
      }
    });
  }
}

bool TrayWatcher::externalWatcherHasOwner() const {
  if (m_dbus == nullptr) {
    return false;
  }
  try {
    bool hasOwner = false;
    m_dbus->callMethod("NameHasOwner")
        .onInterface(kDbusInterface)
        .withTimeout(kWatcherTimeout)
        .withArguments(std::string(kWatcherBusName))
        .storeResultsTo(hasOwner);
    return hasOwner;
  } catch (const sdbus::Error& e) {
    kLog.debug("tray watcher NameHasOwner failed: {}", e.what());
    return false;
  }
}

void TrayWatcher::startAsOwner() {
  m_watcherRole = Role::Owner;
  m_hostRegistered = true;

  m_watcherObject = sdbus::createObject(m_bus.connection(), kWatcherObjectPath);

  auto regItem = sdbus::registerMethod("RegisterStatusNotifierItem").withInputParamNames("service");
  regItem.inputSignature = "s";
  regItem.callbackHandler = [this](sdbus::MethodCall msg) {
    std::string serviceOrPath;
    msg >> serviceOrPath;
    const char* sender = msg.getSender();
    msg.createReply().send();
    DeferredCall::callLater([this, serviceOrPath = std::move(serviceOrPath),
                             senderBusName = std::string(sender != nullptr ? sender : "")] {
      m_hooks.registerItem(serviceOrPath, senderBusName);
    });
  };

  m_watcherObject
      ->addVTable(
          std::move(regItem),

          sdbus::registerMethod("RegisterStatusNotifierHost")
              .withInputParamNames("service")
              .implementedAs([this](const std::string& host) { onRegisterHost(host); }),

          sdbus::registerMethod("GetRegisteredItems").withOutputParamNames("items").implementedAs([this] {
            return m_hooks.registeredItems();
          }),

          sdbus::registerProperty("RegisteredStatusNotifierItems").withGetter([this] {
            return m_hooks.registeredItems();
          }),
          sdbus::registerProperty("IsStatusNotifierHostRegistered").withGetter([this] { return m_hostRegistered; }),
          sdbus::registerProperty("ProtocolVersion").withGetter([] { return static_cast<std::int32_t>(0); }),

          sdbus::registerSignal("StatusNotifierItemRegistered").withParameters<std::string>("service"),
          sdbus::registerSignal("StatusNotifierItemUnregistered").withParameters<std::string>("service"),
          sdbus::registerSignal("StatusNotifierHostRegistered").withParameters<>()
      )
      .forInterface(kWatcherInterface);

  try {
    m_bus.connection().requestName(kWatcherBusName);
  } catch (const sdbus::Error& e) {
    // Only a genuine name race means another watcher owns the name now. Any other
    // failure such as a disconnected bus or a permission error must keep the
    // original startup failure path, or the tray stays enabled without a watcher.
    if (!externalWatcherHasOwner()) {
      kLog.warn("tray failed to claim {}: {}", std::string{kWatcherBusName}, e.what());
      throw;
    }
    kLog.debug("tray watcher claim lost to another owner, switching to client: {}", e.what());
    m_watcherObject.reset();
    startAsClient();
    return;
  }

  kLog.debug("tray watcher active on {}", std::string{kWatcherBusName});

  m_watcherObject->emitSignal("StatusNotifierHostRegistered").onInterface(kWatcherInterface);
  DeferredCall::callLater([this] { m_hooks.discoverItems(); });
  DeferredCall::callLater([this] { m_hooks.discoverItems(); });
}

void TrayWatcher::startAsClient() {
  m_watcherRole = Role::Client;
  m_hostRegistered = false;

  m_hostBusName = "org.kde.StatusNotifierHost-" + std::to_string(getpid());
  try {
    m_bus.connection().requestName(sdbus::ServiceName{m_hostBusName});
  } catch (const sdbus::Error& e) {
    kLog.debug("tray host bus name request failed: {}", e.what());
    m_hostBusName.clear();
  }

  kLog.debug("tray using external StatusNotifierWatcher");
  if (externalWatcherHasOwner()) {
    // Deferred so a watcher that is already running does not deliver its items
    // before the shell UI that consumes them has been initialized.
    DeferredCall::callLater([this] { connectToExternal(); });
  }
  DeferredCall::callLater([this] { m_hooks.discoverItems(); });
  DeferredCall::callLater([this] { m_hooks.discoverItems(); });
}

void TrayWatcher::connectToExternal() {
  if (m_externalWatcherConnected) {
    return;
  }

  try {
    m_watcherProxy = sdbus::createProxy(m_bus.connection(), kWatcherBusName, kWatcherObjectPath);

    // Both watcher calls are asynchronous with the default timeout: a busy watcher (kded6
    // loading modules at login) must neither stall the main loop nor fail the connection.
    // Pending calls are cancelled when m_watcherProxy is destroyed.
    if (!m_hostBusName.empty()) {
      m_watcherProxy->callMethodAsync("RegisterStatusNotifierHost")
          .onInterface(kWatcherInterface)
          .withArguments(m_hostBusName)
          .uponReplyInvoke([](std::optional<sdbus::Error> error) {
            if (error.has_value()) {
              kLog.debug("tray external watcher host registration failed: {}", error->what());
            }
          });
    }

    m_watcherProxy->uponSignal("StatusNotifierItemRegistered")
        .onInterface(kWatcherInterface)
        .call([this](const std::string& service) { m_hooks.itemRegistered(service); });

    m_watcherProxy->uponSignal("StatusNotifierItemUnregistered")
        .onInterface(kWatcherInterface)
        .call([this](const std::string& service) { m_hooks.itemUnregistered(service); });

    m_watcherProxy->getPropertyAsync("RegisteredStatusNotifierItems")
        .onInterface(kWatcherInterface)
        .uponReplyInvoke([this](std::optional<sdbus::Error> error, const sdbus::Variant& value) {
          if (error.has_value()) {
            kLog.debug("tray external watcher item list failed: {}", error->what());
            return;
          }
          try {
            const auto registered = value.get<std::vector<std::string>>();
            for (const auto& service : registered) {
              m_hooks.itemRegistered(service);
            }
            kLog.debug("tray external watcher reported {} items", registered.size());
          } catch (const sdbus::Error& e) {
            kLog.debug("tray external watcher item list malformed: {}", e.what());
          }
        });

    m_externalWatcherConnected = true;
    kLog.debug("tray connected to external watcher");
  } catch (const sdbus::Error& e) {
    kLog.debug("tray external watcher connect failed: {}", e.what());
    m_watcherProxy.reset();
    m_externalWatcherConnected = false;
  }
}

void TrayWatcher::disconnectExternal() {
  if (!m_externalWatcherConnected) {
    return;
  }

  m_hooks.removeAllItems();

  m_watcherProxy.reset();
  m_externalWatcherConnected = false;
  kLog.debug("tray disconnected from external watcher");
}

void TrayWatcher::notifyItemRegistered(const std::string& itemId) {
  if (m_watcherRole != Role::Owner || m_watcherObject == nullptr) {
    return;
  }
  m_watcherObject->emitSignal("StatusNotifierItemRegistered").onInterface(kWatcherInterface).withArguments(itemId);
  m_watcherObject->emitPropertiesChangedSignal(
      kWatcherInterface, std::vector<sdbus::PropertyName>{sdbus::PropertyName{"RegisteredStatusNotifierItems"}}
  );
}

void TrayWatcher::notifyItemUnregistered(const std::string& itemId) {
  if (m_watcherRole != Role::Owner || m_watcherObject == nullptr) {
    return;
  }
  m_watcherObject->emitSignal("StatusNotifierItemUnregistered").onInterface(kWatcherInterface).withArguments(itemId);
  m_watcherObject->emitPropertiesChangedSignal(
      kWatcherInterface, std::vector<sdbus::PropertyName>{sdbus::PropertyName{"RegisteredStatusNotifierItems"}}
  );
}

void TrayWatcher::onRegisterHost(const std::string& host) {
  if (m_watcherRole != Role::Owner || m_hostRegistered) {
    return;
  }
  m_hostRegistered = true;

  kLog.debug("host registered: {}", host);
  if (m_watcherObject != nullptr) {
    m_watcherObject->emitSignal("StatusNotifierHostRegistered").onInterface(kWatcherInterface);
    m_watcherObject->emitPropertiesChangedSignal(
        kWatcherInterface, std::vector<sdbus::PropertyName>{sdbus::PropertyName{"IsStatusNotifierHostRegistered"}}
    );
  }
  m_hooks.changed();
  DeferredCall::callLater([this] { m_hooks.discoverItems(); });
}
