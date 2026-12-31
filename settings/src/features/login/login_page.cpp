#include "features/login/login_page.h"

#include "app/config_sync.h"
#include "app/toast.h"
#include "core/log.h"
#include "features/login/display_sync.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/fonts.h"
#include "pollen-desktop-ipc/palette.h"
#include "ui/ui_parts.h"
#include "umbriel-ipc/client.h"

namespace pollen {
  namespace {
    using namespace parts;
    using login::State;
    namespace ipc = desktop::ipc;

    State enableSync(const std::string& family, double size, GCancellable* cancel) {
      const auto socket = ipc::socketPath();
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
      auto lock = ipc::lockAppearance(socket, deadline);
      auto palette = ipc::themePalette(socket, deadline);
      if (!lock || !palette || !ipc::parsePalette(*palette)) {
        return State::Failed;
      }
      login::Source source{
          .light = palette->at(ipc::kPaletteLight).get<bool>(),
          .family = family,
          .size = size,
          .panel = lock->panel,
          .rounding = lock->cornerRadiusScale,
          .time = lock->timeFormat,
          .date = lock->dateFormat,
          .colors = palette->at(ipc::kPaletteColors).get<std::map<std::string, std::string>>(),
          .wallpapers = std::move(lock->wallpapers)
      };
      source.wallpapers[""] = std::move(lock->defaultPath);
      auto displays = umbriel::ipc::outputs(umbriel::ipc::socketPath(), deadline);
      auto state = login::request(login::enable, &source, cancel);
      if (state == State::Mine && (!displays || !login::syncDisplays(*displays, cancel))) {
        return State::Displays;
      }
      return state;
    }
  } // namespace

  void LoginPage::start(const char* method) {
    if (m_job.pending()) {
      return;
    }
    const bool read = std::string_view(method) == login::status;
    const auto family = m_page.model.fontFamily(setting(ipc::fonts::id(ipc::fonts::family)));
    const double size = std::get<int>(m_page.model.get(ipc::fonts::id(ipc::fonts::size))) / 10.0;
    m_job.start(
        [method, family, size](GCancellable* cancel) {
          const auto result = std::string_view(method) == login::enable ? enableSync(family, size, cancel)
                                                                        : login::request(method, nullptr, cancel);
          // Also refresh previously enabled profiles on upgrade, independently of display layout support.
          if (result == State::Mine || result == State::Displays) {
            if (!login::syncLockOutput(cancel)) {
              logWarn("Could not publish the preferred login display");
            }
            if (!login::syncPointer(cancel)) {
              logWarn("Could not publish the login pointer");
            }
          }
          return result;
        },
        [this, read](State result) {
          if (result == State::Displays) {
            m_state = State::Mine;
          } else if (read || result == State::Mine || result == State::Off || result == State::Unavailable) {
            m_state = result;
          }
          if (!read) {
            const auto* key = result == State::Mine ? "settings.login.enabled"
                : result == State::Off              ? "settings.login.disabled"
                : result == State::Denied           ? "settings.login.denied"
                : result == State::Wallpaper        ? "settings.login.wallpaper"
                : result == State::Displays         ? "settings.login.displays"
                                                    : "settings.login.failed";
            m_page.toast.show(
                i18n::tr(key), result == State::Mine || result == State::Off ? Notice::Success : Notice::Warning
            );
          }
          if (m_page.navigation.location().page == "login") {
            m_page.requestBody(true);
          }
        }
    );
    if (!read) {
      m_page.requestBody(true);
    }
  }

  void LoginPage::build(Flex& content, bool refreshed, std::unique_ptr<Node> preferredDisplay) {
    if (!refreshed || !m_state) {
      start(login::status);
    }
    auto& group = optionGroup(content, i18n::tr("settings.navigation.groups.appearance"));
    group.addChild(std::move(preferredDisplay));
    const bool mine = m_state == State::Mine;
    const bool unavailable = m_state == State::Unavailable || m_state == State::Failed;
    const bool busy = m_job.pending();
    auto line = fieldRow(i18n::tr("settings.login.match"), i18n::tr("settings.login.description"));
    line->addChild(
        ui::toggle(
            {.checkedImmediate = mine,
             .enabled = !busy && !unavailable && (mine || m_page.config.canEditDesktop()),
             .onChange = [this](bool on) { start(on ? login::enable : login::disable); },
             .configure = [](Toggle& control) { control.setTabFocusKey("login.match"); }}
        )
    );
    group.addChild(std::move(line));
    if (unavailable || (!mine && !m_page.config.canEditDesktop())) {
      content.addChild(infoBox(i18n::tr(unavailable ? "settings.login.unavailable" : "settings.login.desktop")));
    }
    if (m_state == State::Other) {
      auto other = fieldRow(i18n::tr("settings.login.other"), i18n::tr("settings.login.replace"));
      auto reset =
          button(i18n::tr("settings.login.stop"), "restore", [this] { start(login::disable); }, ButtonVariant::Outline);
      reset->setEnabled(!busy);
      other->addChild(std::move(reset));
      group.addChild(std::move(other));
    }
    content.addChild(infoBox(i18n::tr("settings.login.shared")));
  }
} // namespace pollen
