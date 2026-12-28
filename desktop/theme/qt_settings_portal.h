#pragma once

#include <memory>
#include <string>

namespace sdbus {
  class IConnection;
  class IObject;
} // namespace sdbus

namespace pollen::desktop::theme {
  // The Settings portal merges this key with those from the GTK backend.
  class QtSettingsPortal {
  public:
    explicit QtSettingsPortal(sdbus::IConnection& connection);
    ~QtSettingsPortal();
    void publish(std::string scheme, bool changed);

  private:
    std::string m_scheme;
    std::unique_ptr<sdbus::IObject> m_object;
  };
} // namespace pollen::desktop::theme
