#include "system/process/application_scope.h"
#include "test_check.h"

#include <cstdint>
#include <map>
#include <sdbus-c++/sdbus-c++.h>
#include <string>
#include <unistd.h>
#include <vector>

int main() {
  using namespace process::app_scope;
  TEST_CHECK(
      inDesktopService("0::/user.slice/user-42.slice/user@42.service/session.slice/pollen-desktop.service\n", 42)
  );
  TEST_CHECK(inDesktopService("1:name=systemd:/user@42.service/pollen-desktop.service\n0::/\n", 42));
  TEST_CHECK(!inDesktopService("0::/user@43.service/session.slice/pollen-desktop.service", 42));
  TEST_CHECK(!inDesktopService("0::/user@42.service/app.slice/app-terminal.scope", 42));
  TEST_CHECK(!inDesktopService("0::/user@42.service/other.service\n1:cpu:/pollen-desktop.service", 42));
  TEST_CHECK(!inDesktopService("", 42));

  // The test owns the manager name on a private bus. No running systemd is required.
  constexpr auto interface = "org.freedesktop.systemd1.Manager";
  using Properties = std::vector<sdbus::Struct<std::string, sdbus::Variant>>;
  using Auxiliary = std::vector<sdbus::Struct<std::string, Properties>>;
  const auto pid = ::getpid();
  auto bus = sdbus::createSessionBusConnection();
  bus->requestName(sdbus::ServiceName{"org.freedesktop.systemd1"});
  auto manager = sdbus::createObject(*bus, sdbus::ObjectPath{"/org/freedesktop/systemd1"});
  unsigned int requests = 0;
  manager
      ->addVTable(
          sdbus::registerSignal("JobRemoved")
              .withParameters<std::uint32_t, sdbus::ObjectPath, std::string, std::string>(
                  "id", "path", "unit", "result"
              ),
          sdbus::registerMethod("StartTransientUnit")
              .implementedAs([&](const std::string& unit, const std::string& mode, const Properties& entries,
                                 const Auxiliary&) {
                std::map<std::string, sdbus::Variant> properties;
                for (const auto& entry : entries) {
                  properties.emplace(std::get<0>(entry), std::get<1>(entry));
                }
                TEST_CHECK(unit.ends_with(".scope") && mode == "fail");
                TEST_CHECK(properties.at("Slice").get<std::string>() == "app.slice");
                TEST_CHECK(
                    properties.at("PIDs").get<std::vector<std::uint32_t>>()
                    == std::vector{static_cast<std::uint32_t>(pid)}
                );
                TEST_CHECK(
                    properties.at("BindsTo").get<std::vector<std::string>>()
                    == std::vector<std::string>{"umbriel@pollen.service"}
                );
                TEST_CHECK(
                    properties.at("PartOf").get<std::vector<std::string>>()
                    == std::vector<std::string>{"umbriel-session.target"}
                );

                const sdbus::ObjectPath job{"/org/freedesktop/systemd1/job/2"};
                const bool success = ++requests == 1;
                // An unrelated job can complete before the manager replies with our job path.
                manager->emitSignal("JobRemoved")
                    .onInterface(interface)
                    .withArguments(
                        1U, sdbus::ObjectPath{"/org/freedesktop/systemd1/job/1"}, unit, success ? "failed" : "done"
                    );
                manager->emitSignal("JobRemoved")
                    .onInterface(interface)
                    .withArguments(2U, job, unit, success ? "done" : "failed");
                return job;
              })
      )
      .forInterface(interface);
  bus->enterEventLoopAsync();
  TEST_CHECK(start(pid));
  TEST_CHECK(!start(pid));
  bus->leaveEventLoop();
  TEST_CHECK(requests == 2);
}
