#include "features/time/time_section.h"

#include "core/deferred_call.h"
#include "ui/ui_parts.h"

#include <gio/gio.h>

namespace pollen {
  using namespace parts;
  namespace {
    using namespace timedate;

    auto line(std::string_view name, std::string_view detail) {
      auto result = row(Style::spaceMd);
      result->setPadding(Style::spaceMd);
      result->addChild(copyBlock(name, detail, Style::fontSizeBody));
      return result;
    }

    std::string message(Error error) {
      switch (error) {
      case Error::Denied:
        return i18n::tr("settings.time.denied");
      case Error::Unavailable:
        return i18n::tr("settings.time.unavailable");
      case Error::Failed:
        return i18n::tr("settings.time.failed");
      case Error::Changed:
        return i18n::tr("settings.time.changed");
      case Error::Date:
        return i18n::tr("settings.time.invalid-date");
      case Error::Time:
        return i18n::tr("settings.time.invalid-time");
      case Error::Zone:
        return i18n::tr("settings.time.invalid-zone");
      case Error::Skipped:
        return i18n::tr("settings.time.skipped");
      case Error::Ambiguous:
        return i18n::tr("settings.time.ambiguous");
      }
      return {};
    }

    std::string syncDescription(Sync sync) {
      switch (sync) {
      case Sync::Unavailable:
        return i18n::tr("settings.time.no-sync");
      case Sync::Manual:
        return i18n::tr("settings.time.manual");
      case Sync::Waiting:
        return i18n::tr("settings.time.waiting");
      case Sync::Synchronized:
        return i18n::tr("settings.time.synchronized");
      }
      return {};
    }

    std::string clockText(const State* state) {
      auto local = now(state ? state->zone : std::string{});
      return local ? local->date + "  ·  " + local->time + "  " + local->offset : std::string{};
    }
  } // namespace

  TimeSection::TimeSection(TimeHost host) : m_host(std::move(host)) {}
  TimeSection::~TimeSection() { cancel(); }

  void TimeSection::cancel() {
    if (m_cancel) {
      g_cancellable_cancel(m_cancel.get());
      m_worker.join();
      m_cancel.reset();
    }
  }

  void TimeSection::start(timedate::Request request) {
    if (m_saving) {
      return;
    }
    // A user action can supersede an in-flight status read, never a pending polkit prompt.
    cancel();
    m_saving = !std::holds_alternative<timedate::Inspect>(request);
    m_cancel.reset(g_cancellable_new(), g_object_unref);
    m_worker =
        std::jthread([this, request = std::move(request), cancel = m_cancel.get(), token = std::weak_ptr(m_cancel)] {
          auto result = timedate::run(request, cancel);
          DeferredCall::callLater([this, token, result = std::move(result)] mutable {
            if (!token.expired()) {
              finish(std::move(result));
            }
          });
        });
    if (m_saving) {
      m_host.requestBody();
    }
  }

  void TimeSection::finish(std::expected<timedate::Snapshot, timedate::Error> reply) {
    m_cancel.reset();
    const bool writing = std::exchange(m_saving, false);
    const auto previous = m_state;
    if (reply) {
      m_state = std::move(reply->state);
      if (reply->zones) {
        m_dirty |= m_zones != *reply->zones;
        m_zones = std::move(*reply->zones);
      }
    } else if (!writing || reply.error() == timedate::Error::Unavailable) {
      m_state = reply.error();
      m_zones.clear();
    }
    if (writing) {
      if (reply) {
        m_host.feedback(i18n::tr("settings.time.saved"), Notice::Success);
      } else {
        m_host.feedback(message(reply.error()), Notice::Error);
      }
    }
    m_dirty |= writing || previous != m_state || m_clock != clockText(std::get_if<timedate::State>(&m_state));
    if (m_dirty) {
      m_host.requestBody();
    }
  }

  void TimeSection::refresh() {
    if (!m_cancel) {
      start(timedate::Inspect{m_zones.empty()});
    }
  }

  void TimeSection::addControls(Flex& content) {
    m_dirty = false;
    const auto* state = std::get_if<timedate::State>(&m_state);
    auto& group = optionGroup(content, i18n::tr("settings.time.system"));
    m_clock = clockText(state);
    auto current = line(i18n::tr("settings.time.current"), m_clock);
    if (state && !state->automatic() && !m_saving) {
      current->addChild(button(
          i18n::tr("settings.time.edit"), "",
          [this, zone = state->zone] {
            if (auto local = timedate::now(zone)) {
              m_host.editTime({zone, local->date, local->time});
            } else {
              m_host.feedback(message(timedate::Error::Zone), Notice::Error);
            }
          },
          ButtonVariant::Outline
      ));
    }
    group.addChild(std::move(current));
    if (!state) {
      const bool loading = std::holds_alternative<std::monostate>(m_state);
      group.addChild(infoBox(i18n::tr(loading ? "settings.time.loading" : "settings.time.unavailable")));
      if (loading) {
        refresh();
      }
      return;
    }

    auto sync = line(i18n::tr("settings.time.automatic"), syncDescription(state->sync));
    sync->addChild(
        ui::toggle({
            .checkedImmediate = state->automatic(),
            .enabled = !m_saving && state->sync != timedate::Sync::Unavailable,
            .onChange = [this](bool value) { start(timedate::SetSync{value}); },
            .configure = [](Toggle& control) { control.setTabFocusKey("time.sync"); },
        })
    );
    group.addChild(std::move(sync));

    auto zone = line(i18n::tr("settings.time.zone"), timedate::zoneName(state->zone));
    auto change = button(i18n::tr("settings.time.change"), "world", m_host.chooseZone, ButtonVariant::Outline);
    change->setEnabled(!m_saving && !m_zones.empty());
    change->inputArea()->setTabFocusKey("time.zone");
    zone->addChild(std::move(change));
    group.addChild(std::move(zone));
    if (m_saving || m_zones.empty()) {
      group.addChild(infoBox(i18n::tr(m_saving ? "settings.time.saving" : "settings.time.no-zones")));
    }
  }

  void TimeSection::chooseZone(const std::string& zone) {
    const auto* state = std::get_if<timedate::State>(&m_state);
    m_host.closeEditor();
    if (state && zone != state->zone) {
      start(timedate::SetZone{zone});
    }
  }

  void TimeSection::buildEditor(Flex& content, timedate::SetTime& draft) {
    auto& group = optionGroup(content, {}, i18n::tr("settings.time.local", "zone", timedate::zoneName(draft.zone)));
    auto field = [&group](const char* title, const char* hint, std::string& value) {
      auto fieldRow = line(i18n::tr(title), i18n::tr(hint));
      auto input = ui::input({
          .value = value,
          .width = 180,
          .height = Style::controlHeight,
          .onChange = [&value](const std::string& text) { value = text; },
      });
      input->inputArea()->setTabFocusKey(title);
      fieldRow->addChild(std::move(input));
      group.addChild(std::move(fieldRow));
    };
    field("settings.time.date", "settings.time.date-hint", draft.date);
    field("settings.time.time", "settings.time.time-hint", draft.time);
  }

  void TimeSection::buildFooter(Flex& footer, const timedate::SetTime& draft) {
    footer.addChild(ui::spacer());
    footer.addChild(button(i18n::tr("common.cancel"), "", m_host.closeEditor, ButtonVariant::Outline));
    footer.addChild(button(
        i18n::tr("common.apply"), "check",
        [this, &draft] {
          if (auto parsed = timedate::timestamp(draft); !parsed) {
            m_host.feedback(message(parsed.error()), Notice::Error);
            return;
          }
          // Closing the modal destroys its draft.
          timedate::Request input = draft;
          m_host.closeEditor();
          start(std::move(input));
        },
        ButtonVariant::Primary
    ));
  }
} // namespace pollen
