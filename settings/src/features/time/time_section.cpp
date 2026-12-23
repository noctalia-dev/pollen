#include "features/time/time_section.h"

#include "ui/controls/scroll_view.h"
#include "ui/ui_parts.h"

#include <gio/gio.h>
#include <ranges>

namespace pollen {
  using namespace parts;
  namespace {
    using namespace timedate;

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

  void TimeSection::start(timedate::Request request) {
    if (m_saving) {
      return;
    }
    // A user action can supersede an in-flight status read, never a pending polkit prompt.
    m_saving = !std::holds_alternative<timedate::Inspect>(request);
    m_job.start(
        [request = std::move(request)](GCancellable* cancel) { return timedate::run(request, cancel); },
        [this](auto result) { finish(std::move(result)); }
    );
    if (m_saving) {
      m_host.requestBody();
    }
  }

  void TimeSection::finish(std::expected<timedate::Snapshot, timedate::Error> reply) {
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
    if (!m_job.pending()) {
      start(timedate::Inspect{m_zones.empty()});
    }
  }

  void TimeSection::addControls(Flex& content) {
    m_dirty = false;
    const auto* state = std::get_if<timedate::State>(&m_state);
    auto& group = optionGroup(content, i18n::tr("settings.time.system"));
    m_clock = clockText(state);
    auto current = fieldRow(i18n::tr("settings.time.current"), m_clock);
    if (state && !state->automatic() && !m_saving) {
      current->addChild(button(
          i18n::tr("settings.time.edit"), "",
          [this, zone = state->zone] {
            if (auto local = timedate::now(zone)) {
              const auto draft = std::make_shared<timedate::SetTime>(zone, local->date, local->time);
              m_host.dialogs.open([this, draft] { return timeDialog(*draft); }, "settings.time.date");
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

    auto sync = fieldRow(i18n::tr("settings.time.automatic"), syncDescription(state->sync));
    sync->addChild(
        ui::toggle({
            .checkedImmediate = state->automatic(),
            .enabled = !m_saving && state->sync != timedate::Sync::Unavailable,
            .onChange = [this](bool value) { start(timedate::SetSync{value}); },
            .configure = [](Toggle& control) { control.setTabFocusKey("time.sync"); },
        })
    );
    group.addChild(std::move(sync));

    auto zone = fieldRow(i18n::tr("settings.time.zone"), timedate::zoneName(state->zone));
    auto change = button(
        i18n::tr("settings.time.change"), "world", [this] { m_host.dialogs.open([this] { return zoneDialog(); }); },
        ButtonVariant::Outline
    );
    change->setEnabled(!m_saving && !m_zones.empty());
    change->inputArea()->setTabFocusKey("time.zone");
    zone->addChild(std::move(change));
    group.addChild(std::move(zone));
    if (m_saving || m_zones.empty()) {
      group.addChild(infoBox(i18n::tr(m_saving ? "settings.time.saving" : "settings.time.no-zones")));
    }
  }

  Dialog TimeSection::zoneDialog() {
    return {
        .glyph = "world",
        .title = i18n::tr("settings.time.choose-zone"),
        .content = OptionContent{
            .placeholder = i18n::tr("settings.time.search"),
            .empty = i18n::tr("settings.search.empty"),
            .fill =
                [this](Flex& list, std::string_view query, std::size_t limit) {
                  const auto matches = timedate::matches(m_zones, query);
                  for (const auto& zone : matches | std::views::take(limit)) {
                    const auto local = timedate::now(zone);
                    const auto detail = local ? local->time + "  ·  " + local->offset : std::string{};
                    list.addChild(optionItem(timedate::zoneName(zone), detail, [this, zone] { chooseZone(zone); }));
                  }
                  return matches.size();
                },
            .submit =
                [this](std::string_view query) {
                  if (const auto matches = timedate::matches(m_zones, query); matches.size() == 1) {
                    chooseZone(matches.front());
                  }
                },
            .batch = 32,
        },
    };
  }

  void TimeSection::chooseZone(const std::string& zone) {
    const auto* state = std::get_if<timedate::State>(&m_state);
    m_host.dialogs.close();
    if (state && zone != state->zone) {
      start(timedate::SetZone{zone});
    }
  }

  Dialog TimeSection::timeDialog(timedate::SetTime& draft) {
    return {
        .glyph = "clock",
        .title = i18n::tr("settings.time.edit"),
        .width = kFormWidth,
        .height = kFormHeight,
        .content = DraftContent{
            .fill = [this, &draft](ScrollView& body, Flex& footer) {
              auto& group = optionGroup(
                  *body.content(), {}, i18n::tr("settings.time.local", "zone", timedate::zoneName(draft.zone))
              );
              textField(group, "settings.time.date", draft.date, 180, i18n::tr("settings.time.date-hint"));
              textField(group, "settings.time.time", draft.time, 180, i18n::tr("settings.time.time-hint"));
              footer.addChild(ui::spacer());
              footer.addChild(
                  button(i18n::tr("common.cancel"), "", [this] { m_host.dialogs.close(); }, ButtonVariant::Outline)
              );
              footer.addChild(
                  button(i18n::tr("common.apply"), "check", [this, &draft] { apply(draft); }, ButtonVariant::Primary)
              );
            },
        },
    };
  }

  void TimeSection::apply(const timedate::SetTime& draft) {
    if (auto parsed = timedate::timestamp(draft); !parsed) {
      m_host.feedback(message(parsed.error()), Notice::Error);
      return;
    }
    // Closing the dialog destroys its draft.
    timedate::Request input = draft;
    m_host.dialogs.close();
    start(std::move(input));
  }
} // namespace pollen
