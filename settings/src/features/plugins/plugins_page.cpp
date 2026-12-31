#include "features/plugins/plugins_page.h"

#include "app/config_sync.h"
#include "app/toast.h"
#include "dialogs/dialogs.h"
#include "pollen-desktop-ipc/client.h"
#include "render/text/glyph_registry.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/segmented.h"
#include "ui/setting_controls.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace pollen {
  using namespace parts;
  using namespace std::chrono_literals;

  namespace {
    namespace wire = desktop::ipc::community;
    using wire::PluginAction;
    using wire::PluginStatus;
    using wire::State;
    using Clock = std::chrono::steady_clock;

    std::string sourceName(const PluginStatus& plugin) {
      if (plugin.official) {
        return i18n::tr("settings.plugins.official");
      }
      if (plugin.local) {
        return i18n::tr("settings.plugins.local");
      }
      return i18n::tr("settings.plugins.custom", "name", plugin.source);
    }

    auto pluginIcon(const PluginStatus& plugin) {
      auto tile = box(ColorRole::PrimaryContainer, 40, 40, Style::radiusLg);
      const auto glyph = GlyphRegistry::contains(plugin.icon) ? std::string_view(plugin.icon) : "puzzle";
      place(*tile, icon(glyph, 22, ColorRole::OnPrimaryContainer), 9, 9);
      return tile;
    }

    struct Status {
      std::string_view glyph, label;
      ColorRole role = ColorRole::OnSurfaceVariant;
    };

    Status status(const PluginStatus& plugin, bool unavailable, PluginAction pending) {
      if (pending != PluginAction::Invalid) {
        return {
            "clock",
            pending == PluginAction::Uninstall     ? "settings.plugins.uninstalling"
                : pending == PluginAction::Update  ? "settings.plugins.updating"
                : pending == PluginAction::Disable ? "settings.plugins.disabling"
                : plugin.materialized              ? "settings.plugins.enabling"
                                                   : "settings.plugins.installing",
            ColorRole::Primary
        };
      }
      if (unavailable) {
        return {"alert-circle", "settings.plugins.unavailable", ColorRole::Error};
      }
      if (!plugin.compatible) {
        return {"alert-circle", "settings.plugins.incompatible", ColorRole::Error};
      }
      if (plugin.updateAvailable) {
        return {"download", "settings.plugins.update-available", ColorRole::Primary};
      }
      if (plugin.enabled) {
        return {"circle-check", "settings.plugins.enabled", ColorRole::Primary};
      }
      if (plugin.materialized) {
        return {"power", "settings.plugins.disabled"};
      }
      return {"download", "settings.plugins.available"};
    }

    // Whether Desktop's new catalog shows that the action took effect.
    bool finished(PluginAction action, const PluginStatus* plugin) {
      const bool active = plugin && plugin->enabled;
      const bool present = plugin && plugin->materialized;
      switch (action) {
      case PluginAction::Enable:
        return active && present;
      case PluginAction::Update:
        return active && present && !plugin->updateAvailable;
      case PluginAction::Uninstall:
        return !active && !present;
      default:
        return !active;
      }
    }

    std::string_view successNotice(PluginAction action) {
      switch (action) {
      case PluginAction::Enable:
        return "settings.plugins.enabled-notice";
      case PluginAction::Update:
        return "settings.plugins.updated-notice";
      case PluginAction::Uninstall:
        return "settings.plugins.uninstalled-notice";
      default:
        return "settings.plugins.disabled-notice";
      }
    }

    bool hasBarWidget(const Model& model, const std::string& id) {
      return std::ranges::any_of(model.widgetTypes, [prefix = id + ":"](const auto& widget) {
        return widget.type.starts_with(prefix);
      });
    }

    std::string_view rejection(std::string_view error) {
      if (error == wire::kPluginCatalogChanged) {
        return "settings.plugins.changed";
      }
      if (error == wire::kPluginBusy) {
        return "settings.plugins.busy";
      }
      if (error == wire::kPluginUnavailable) {
        return "settings.plugins.no-longer-available";
      }
      if (error == wire::kPluginSaveFailed) {
        return "settings.plugins.save-failed";
      }
      if (error == wire::kPluginRemoveFailed) {
        return "settings.plugins.uninstall-failed";
      }
      if (error == wire::kInvalidPluginChange) {
        return "settings.plugins.invalid";
      }
      return {};
    }
  } // namespace

  PluginsPage::PluginsPage(PageHost page, SettingControls& controls) : m_page(std::move(page)), m_controls(controls) {}

  void PluginsPage::setVisible(bool visible) {
    if (m_visible == visible) {
      return;
    }
    m_visible = visible;
    if (!m_pending) {
      m_poll.stop();
      m_catalog.reset();
      m_rows.clear();
      m_reload = visible;
    }
  }

  void PluginsPage::load(std::optional<bool> refresh) {
    m_job.start(
        [refresh](GCancellable*) {
          return desktop::ipc::pluginCatalog(desktop::ipc::socketPath(), Clock::now() + 500ms, refresh);
        },
        [this](auto result) {
          if (!m_pending) {
            if (!m_visible) {
              return;
            }
            // An exit and re-entry or a new config can overtake the outstanding read.
            if (std::exchange(m_reload, false)) {
              load(false);
              return;
            }
          }
          if (result && result->state == State::Loading) {
            m_poll.start(250ms, [this] { load(std::nullopt); });
            return;
          }
          m_rows.clear();
          m_catalog.reset();
          if (result) {
            m_catalog = std::move(*result);
          }
          if (m_pending) {
            const bool confirmed = m_catalog && !m_catalog->catalogId.empty();
            bool success = false;
            if (confirmed) {
              const auto& plugins = m_catalog->plugins;
              const auto found = std::ranges::find(plugins, m_pending->id, &PluginStatus::id);
              success = finished(m_pending->action, found == plugins.end() ? nullptr : &*found);
            }
            const std::string_view message = !confirmed ? "settings.plugins.unconfirmed"
                : !success                              ? "settings.plugins.change-failed"
                                                        : successNotice(m_pending->action);
            m_page.toast.show(i18n::tr(message), success ? Notice::Success : Notice::Error);
            m_page.config.desktopChanged();
          }
          if (m_visible && m_catalog && !m_catalog->catalogId.empty() && !m_reload) {
            indexCatalog();
          }
          m_pending.reset();
          if (m_visible || m_sourceStatus) {
            m_page.requestBody(true);
          }
        }
    );
  }

  void PluginsPage::apply(const Change& change) {
    if (busy()
        || m_sourceCommit.pending()
        || !m_writable
        || !m_page.config.canEditDesktop()
        || !m_catalog
        || change.catalogId != m_catalog->catalogId) {
      m_page.toast.show(i18n::tr("settings.plugins.changed"), Notice::Warning);
      return;
    }
    m_pending = change;
    m_job.start(
        [change](GCancellable*) {
          return desktop::ipc::pluginChange(desktop::ipc::socketPath(), change, Clock::now() + 2s);
        },
        [this](desktop::ipc::Reply reply) {
          if (reply && *reply == true) {
            load(std::nullopt);
            return;
          }
          const auto reason = reply ? std::string_view{} : rejection(reply.error());
          m_page.toast.show(i18n::tr(reason.empty() ? "settings.plugins.unconfirmed" : reason), Notice::Error);
          m_pending.reset();
          m_page.config.desktopChanged();
          if (m_visible) {
            m_rows.clear();
            m_catalog.reset();
            m_reload = !reason.empty();
          }
          if (m_visible || m_sourceStatus) {
            m_page.requestBody(true);
          }
        }
    );
    m_page.dialogs.close();
    m_page.requestBody(true);
  }

  void PluginsPage::indexCatalog() {
    auto& plugins = m_catalog->plugins;
    const auto discovered = plugins.size();
    for (const auto& id : m_enabled) {
      // Desktop acknowledged removal before ConfigSync could read the new enabled list.
      if (m_pending
          && m_pending->id == id
          && (m_pending->action == Action::Disable || m_pending->action == Action::Uninstall)) {
        continue;
      }
      if (!std::ranges::contains(plugins, id, &PluginStatus::id)) {
        plugins.push_back({.id = id, .name = id, .description = i18n::tr("settings.plugins.missing"), .enabled = true});
      }
    }
    m_rows.reserve(plugins.size());
    for (std::size_t index = 0; index < plugins.size(); ++index) {
      const auto& p = plugins[index];
      const bool missing = index >= discovered;
      auto source = missing ? std::string{} : sourceName(p);
      auto search = StringUtils::normalizeForSearch(
          p.name + " " + p.id + " " + p.author + " " + p.description + " " + p.source + " " + source
      );
      m_rows.push_back({index, missing, std::move(source), StringUtils::normalizeForSearch(p.name), std::move(search)});
    }
    std::ranges::sort(m_rows, [&](const Row& a, const Row& b) {
      return a.sortName != b.sortName ? a.sortName < b.sortName : plugins[a.index].id < plugins[b.index].id;
    });
  }

  void PluginsPage::toolbar(Flex& content, bool wide) {
    auto controls = column(Style::spaceSm);
    auto line = row(Style::spaceMd);
    line->addChild(
        ui::input({
            .value = m_query,
            .placeholder = i18n::tr("settings.plugins.search"),
            .controlHeight = Style::controlHeight,
            .clearButtonEnabled = true,
            .flexGrow = 1,
            .onChange =
                [this](const std::string& query) {
                  m_query = query;
                  m_page.requestBody(true);
                },
            .configure = [](Input& input) { input.inputArea()->setTabFocusKey("plugin-search"); },
        })
    );
    if (!wide) {
      controls->addChild(std::move(line));
      line = row(Style::spaceSm);
    }
    line->addChild(
        ui::segmented({
            .options =
                std::vector<ui::SegmentedOption>{
                    {.label = i18n::tr("settings.plugins.all")}, {.label = i18n::tr("settings.plugins.installed")}
                },
            .selectedIndex = m_installed ? 1U : 0U,
            .fontSize = Style::fontSizeBody,
            .compact = true,
            .height = Style::controlHeight,
            .onChange =
                [this](std::size_t index) {
                  m_installed = index == 1;
                  m_page.requestBody(true);
                },
            .configure = [](Segmented& scope) { scope.focusArea()->setTabFocusKey("plugin-scope"); },
        })
    );
    if (!wide) {
      line->addChild(ui::spacer());
    }
    const bool retry =
        !busy() && (!m_catalog || m_catalog->state == State::Failed || !m_catalog->failedSources.empty());
    auto refresh = button(
        i18n::tr(retry ? "settings.window.retry" : "settings.plugins.refresh"), "refresh",
        [this] {
          if (!busy()) {
            load(true);
            m_page.requestBody(true);
          }
        },
        ButtonVariant::Outline
    );
    refresh->inputArea()->setTabFocusKey("plugin-refresh");
    refresh->setEnabled(!busy());
    line->addChild(std::move(refresh));
    controls->addChild(std::move(line));
    content.addChild(std::move(controls));
  }

  void PluginsPage::build(Flex& content) {
    const auto revision = m_page.config.desktop().pluginSourceRevision();
    const auto& ids = std::get<StringList>(m_page.model.get("plugins.enabled"));
    const bool offline = enabled(m_page.model, "shell.offline_mode");
    const bool writable = m_page.config.canEditDesktop();
    const bool sourcesChanged = m_sourceRevision != revision || m_offline != offline || m_writable != writable;
    if (sourcesChanged || m_enabled != ids) {
      m_sourceRevision = revision;
      m_enabled = ids;
      m_offline = offline;
      m_writable = writable;
      if (!m_pending || sourcesChanged) {
        m_reload = true;
      }
    }
    if (m_reload) {
      m_rows.clear();
      m_catalog.reset();
      if (!m_pending) {
        m_poll.stop();
        if (!m_job.pending()) {
          m_reload = false;
          load(false);
        }
      }
    }
    const bool wide = m_page.layout.width >= 705;
    toolbar(content, wide);
    if (m_offline || (m_catalog && m_catalog->state == State::Offline)) {
      content.addChild(infoBox(i18n::tr("settings.plugins.offline")));
    }
    if (busy() && (!m_pending || m_rows.empty())) {
      content.addChild(infoBox(i18n::tr("settings.plugins.loading")));
    } else if (!m_catalog || (m_catalog->state == State::Failed && m_catalog->failedSources.empty())) {
      content.addChild(infoBox(i18n::tr(m_catalog ? "settings.plugins.failed" : "settings.plugins.disconnected")));
    }
    if (!m_catalog) {
      return;
    }
    if (m_catalog->gitMissing) {
      content.addChild(infoBox(i18n::tr("settings.plugins.git-missing")));
    }
    if (!m_catalog->failedSources.empty()) {
      content.addChild(infoBox(
          i18n::tr("settings.plugins.failed-sources", "sources", StringUtils::join(m_catalog->failedSources, ", "))
      ));
    }
    const auto terms = StringUtils::splitWhitespace(StringUtils::normalizeForSearch(m_query));
    const float width = wide ? (m_page.layout.width - Style::spaceMd - 2) / 2 : m_page.layout.width - 2;
    std::unique_ptr<Flex> grid, band;
    bool any = false;
    for (const auto& entry : m_rows) {
      if (m_installed && !m_catalog->plugins[entry.index].materialized) {
        continue;
      }
      any = true;
      if (!std::ranges::all_of(terms, [&](const auto& term) { return entry.search.contains(term); })) {
        continue;
      }
      if (!grid) {
        grid = column(Style::spaceMd);
      }
      const bool second = band != nullptr;
      if (!band) {
        band = row(Style::spaceMd);
      }
      addCard(*band, entry, width);
      if (!wide || second) {
        grid->addChild(std::exchange(band, nullptr));
      }
    }
    if (band) {
      band->addChild(ui::column({.flexGrow = 1.0F}));
      grid->addChild(std::move(band));
    }
    if (grid) {
      content.addChild(std::move(grid));
    } else if (any) {
      auto empty = infoBox(i18n::tr("settings.plugins.no-matches"));
      empty->addChild(button(i18n::tr("settings.window.clear-search"), "x", [this] {
        m_query.clear();
        m_page.requestBody(true);
      }));
      content.addChild(std::move(empty));
    } else if (!busy() && m_catalog->state != State::Failed) {
      content.addChild(infoBox(i18n::tr(m_installed ? "settings.plugins.none-installed" : "settings.plugins.empty")));
    }
  }

  void PluginsPage::addCard(Flex& band, const Row& entry, float width) {
    const auto& p = m_catalog->plugins[entry.index];
    auto tile = card(Style::spaceLg, Style::spaceMd);
    tile->setFlexGrow(1);
    auto heading = row(Style::spaceMd);
    heading->addChild(pluginIcon(p));
    auto copy = column(Style::spaceXs);
    copy->setFlexGrow(1);
    const float inner = width - 2 * Style::spaceLg;
    const float maxTitle = inner - 40 - Style::spaceMd;
    auto title = text(p.name, Style::fontSizeTitle, ColorRole::OnSurface, FontWeight::SemiBold);
    title->setMaxWidth(maxTitle);
    title->setEllipsize(TextEllipsize::End);
    auto subtitle = text(
        p.version.empty() ? entry.source : p.version + " · " + entry.source, Style::fontSizeCaption,
        ColorRole::OnSurfaceVariant
    );
    subtitle->setMaxWidth(maxTitle);
    subtitle->setEllipsize(TextEllipsize::End);
    auto description = text(p.description, Style::fontSizeBody, ColorRole::OnSurfaceVariant, FontWeight::Normal, 2);
    description->setMaxWidth(inner);
    description->setEllipsize(TextEllipsize::End);
    auto footer = row(Style::spaceXs);
    const auto state =
        status(p, entry.unavailable, m_pending && m_pending->id == p.id ? m_pending->action : Action::Invalid);
    auto glyph = icon(state.glyph, Style::fontSizeTitle, state.role);
    auto label = text(i18n::tr(state.label), Style::fontSizeCaption, state.role, FontWeight::Medium);
    auto arrow = icon("chevron-right", Style::fontSizeTitle, ColorRole::OnSurfaceVariant);
    ActionOverlayOptions options{
        .style = kCardStyle,
        .parts = {
            {title.get()},
            {subtitle.get(), ColorRole::OnSurfaceVariant},
            {description.get(), ColorRole::OnSurfaceVariant},
            {glyph.get(), state.role},
            {label.get(), state.role},
            {arrow.get(), ColorRole::OnSurfaceVariant}
        }
    };
    copy->addChild(std::move(title));
    copy->addChild(std::move(subtitle));
    heading->addChild(std::move(copy));
    tile->addChild(std::move(heading));
    auto summary = column(0);
    summary->setMinHeight(Style::fontSizeBody * 2.7F);
    summary->addChild(std::move(description));
    tile->addChild(std::move(summary));
    footer->addChild(std::move(glyph));
    footer->addChild(std::move(label));
    footer->addChild(ui::spacer());
    footer->addChild(std::move(arrow));
    tile->addChild(std::move(footer));
    auto item = ui::actionItem(
        std::move(tile), [this, id = p.id, catalogId = m_catalog->catalogId] { openReview(id, catalogId); },
        std::move(options)
    );
    item->setTabFocusKey("plugin." + p.id);
    band.addChild(std::move(item));
  }

  void PluginsPage::openReview(const std::string& id, const std::string& catalogId) {
    // A refresh may finish while a read-only review is open. Never retarget its action.
    m_page.dialogs.open([this, id, catalogId] {
      return review(m_catalog && m_catalog->catalogId == catalogId ? id : std::string{});
    });
  }

  void PluginsPage::confirmUninstall(const std::string& id, const std::string& name) {
    const auto back = [this, id, catalogId = m_catalog->catalogId] { openReview(id, catalogId); };
    m_page.dialogs.open([this, name, back, change = Change{id, m_catalog->catalogId, Action::Uninstall}] {
      return Dialog{
          .title = i18n::tr("settings.plugins.uninstall-title", "name", name),
          .content =
              DraftContent{
                  .fill =
                      [this, back, change](ScrollView& view, Flex& footer) {
                        view.content()->addChild(infoBox(i18n::tr("settings.plugins.uninstall-hint")));
                        footer.addChild(ui::spacer());
                        footer.addChild(button(i18n::tr("common.cancel"), {}, back, ButtonVariant::Outline));
                        footer.addChild(button(
                            i18n::tr("settings.plugins.uninstall"), "trash", [this, change] { apply(change); },
                            ButtonVariant::Destructive
                        ));
                      }
              },
          .back = back,
      };
    });
  }

  void PluginsPage::openSettings(const std::string& id, std::function<void()> back) {
    const auto& types = m_page.model.pluginTypes;
    const auto type = std::ranges::find(types, id, &Model::WidgetType::type);
    if (type == types.end()) {
      return;
    }
    if (back) {
      back = [this, back = std::move(back)] {
        m_fields.reset();
        back();
      };
    }
    m_page.dialogs.open([this, id, title = type->label, icon = type->icon, back = std::move(back)] {
      return Dialog{
          .glyph = GlyphRegistry::contains(icon) ? icon : "puzzle",
          .title = title,
          .width = kFormWidth,
          .height = kFormHeight,
          .content = FormContent{.fill = [this, id](ScrollView& view) { fillSettings(*view.content(), id); }},
          .back = back,
          .onClose = [this] {
            m_controls.closeListPicker();
            m_fields.reset();
          },
      };
    });
  }

  void PluginsPage::fillSettings(Flex& body, const std::string& id) {
    // Rows retain references while the desktop can publish a new catalog.
    m_fields = widgetCatalog();
    std::vector<std::vector<const Setting*>> groups;
    for (const auto& field : *m_fields) {
      if (field.storage != Storage::Plugin || field.widgetType != id || !m_page.model.isVisible(field)) {
        continue;
      }
      auto group = std::ranges::find_if(groups, [&](const auto& rows) { return rows.front()->group == field.group; });
      (group == groups.end() ? groups.emplace_back() : *group).push_back(&field);
    }
    if (groups.empty()) {
      body.addChild(infoBox(i18n::tr("settings.controls.unavailable")));
      return;
    }
    for (const auto& rows : groups) {
      // Fields without a section need no heading.
      const auto& first = *rows.front();
      m_controls.addSettingRows(optionGroup(body, first.group == "content" ? "" : first.sectionLabel), rows);
    }
    if (hasBarWidget(m_page.model, id)) {
      body.addChild(infoBox(i18n::tr("settings.plugins.widget-settings")));
    }
  }

  Dialog PluginsPage::review(std::string id) {
    return {
        .title = i18n::tr("settings.plugins.details"),
        .height = kFormHeight,
        .content = DraftContent{.fill = [this, id = std::move(id)](ScrollView& view, Flex& footer) {
          auto& body = *view.content();
          const auto entry =
              std::ranges::find_if(m_rows, [&](const Row& item) { return m_catalog->plugins[item.index].id == id; });
          const auto addCancel = [&] {
            footer.addChild(ui::spacer());
            footer.addChild(
                button(i18n::tr("common.cancel"), {}, [this] { m_page.dialogs.close(); }, ButtonVariant::Outline)
            );
          };
          if (entry == m_rows.end()) {
            addCancel();
            body.addChild(infoBox(i18n::tr("settings.plugins.changed")));
            return;
          }
          const auto& p = m_catalog->plugins[entry->index];
          const bool idle = m_writable && !m_sourceCommit.pending() && !busy();
          // Local folders belong to the user, so Desktop only turns those plugins off.
          if (p.git && p.materialized) {
            auto uninstall = button(
                i18n::tr("settings.plugins.uninstall"), "trash",
                [this, id, name = p.name] { confirmUninstall(id, name); }, ButtonVariant::Ghost
            );
            uninstall->setEnabled(idle);
            footer.addChild(std::move(uninstall));
            footer.addChild(ui::spacer());
          } else {
            addCancel();
          }
          auto heading = row(Style::spaceMd);
          heading->addChild(pluginIcon(p));
          heading->addChild(copyBlock(
              p.name, p.author.empty() ? "" : i18n::tr("settings.plugins.by", "author", p.author), Style::fontSizeHeader
          ));
          body.addChild(std::move(heading));
          if (!p.description.empty()) {
            body.addChild(text(p.description, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Normal, 0));
          }
          auto metadata = card(Style::spaceMd);
          const auto detail = [&](std::string_view key, std::string_view value) {
            if (!value.empty()) {
              auto line = row(Style::spaceMd);
              auto label = text(i18n::tr(key), Style::fontSizeCaption, ColorRole::OnSurfaceVariant);
              label->setMinWidth(124);
              line->addChild(std::move(label));
              auto content = text(value, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium, 0);
              content->setFlexGrow(1);
              line->addChild(std::move(content));
              metadata->addChild(std::move(line));
            }
          };
          detail("settings.plugins.id", p.id);
          detail("settings.plugins.source", entry->source);
          detail(p.materialized ? "settings.plugins.installed-version" : "settings.plugins.version", p.version);
          if (p.updateAvailable) {
            detail("settings.plugins.available-version", p.availableVersion);
          } else if (!p.enabled && p.materialized && p.resolvedVersion != p.version) {
            detail("settings.plugins.target", p.resolvedVersion);
          }
          detail("settings.plugins.license", p.license);
          detail("settings.plugins.dependencies", StringUtils::join(p.dependencies, ", "));
          body.addChild(std::move(metadata));
          if (!entry->unavailable && !p.compatible) {
            body.addChild(infoBox(i18n::tr("settings.plugins.unsupported")));
          } else if (p.heldBack) {
            body.addChild(infoBox(
                i18n::tr(
                    "settings.plugins.held-back", "latest", p.latestVersion, "api", p.latestPluginApiVersion, "version",
                    p.resolvedVersion
                )
            ));
          }
          if (p.deprecated) {
            body.addChild(infoBox(i18n::tr("settings.plugins.deprecated")));
          }
          const bool configurable =
              p.enabled && std::ranges::contains(m_page.model.pluginTypes, id, &Model::WidgetType::type);
          const bool downloads = !p.git || (!m_offline && m_catalog->state != State::Offline && !m_catalog->gitMissing);
          if (p.enabled) {
            if (!configurable && hasBarWidget(m_page.model, id)) {
              body.addChild(infoBox(i18n::tr("settings.plugins.widget-settings")));
            }
            body.addChild(infoBox(i18n::tr("settings.plugins.retained")));
          }
          if (!downloads && (!p.enabled || p.updateAvailable)) {
            body.addChild(
                infoBox(i18n::tr(m_catalog->gitMissing ? "settings.plugins.git-missing" : "settings.plugins.offline"))
            );
          }
          if (!p.enabled && p.compatible) {
            body.addChild(infoBox(i18n::tr("settings.plugins.trust")));
          }
          if (p.enabled || (p.compatible && !entry->unavailable)) {
            auto action = button(
                i18n::tr(
                    p.enabled            ? "settings.plugins.disable"
                        : p.materialized ? "settings.plugins.enable"
                                         : "settings.plugins.install"
                ),
                p.enabled            ? "power"
                    : p.materialized ? "check"
                                     : "download",
                [this, change = Change{id, m_catalog->catalogId, p.enabled ? Action::Disable : Action::Enable}] {
                  apply(change);
                },
                configurable || p.updateAvailable ? ButtonVariant::Outline : ButtonVariant::Primary
            );
            action->setEnabled(idle && (p.enabled || downloads));
            footer.addChild(std::move(action));
          }
          if (configurable) {
            footer.addChild(button(
                i18n::tr("settings.plugins.settings"), "settings",
                [this, id, catalogId = m_catalog->catalogId] {
                  openSettings(id, [this, id, catalogId] { openReview(id, catalogId); });
                },
                p.updateAvailable ? ButtonVariant::Outline : ButtonVariant::Primary
            ));
          }
          if (p.updateAvailable) {
            auto update = button(
                i18n::tr("settings.plugins.update"), "download",
                [this, change = Change{id, m_catalog->catalogId, Action::Update}] { apply(change); },
                ButtonVariant::Primary
            );
            update->setEnabled(idle && downloads);
            footer.addChild(std::move(update));
          }
        }},
    };
  }
} // namespace pollen
