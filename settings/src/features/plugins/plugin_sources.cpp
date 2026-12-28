#include "app/config_sync.h"
#include "app/toast.h"
#include "backends/config_document.h"
#include "dialogs/dialogs.h"
#include "features/plugins/plugins_page.h"
#include "pollen-desktop-ipc/client.h"
#include "ui/controls/input.h"
#include "ui/controls/picker_field.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/segmented.h"
#include "ui/picker_field.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace pollen {
  using namespace parts;
  using parts::text;
  using namespace std::chrono_literals;

  namespace {
    namespace wire = desktop::ipc::community;
    using wire::PluginSource;
    using wire::State;
    using Clock = std::chrono::steady_clock;

    std::string_view sourceError(std::string_view error) {
      if (error == wire::kInvalidSource) {
        return "settings.plugins.source-invalid";
      }
      if (error == wire::kDuplicateSource) {
        return "settings.plugins.source-duplicate";
      }
      if (error == wire::kSourceOffline) {
        return "settings.plugins.offline";
      }
      if (error == wire::kSourceUnavailable) {
        return "settings.plugins.source-unavailable";
      }
      if (error == wire::kSourceChanged) {
        return "settings.plugins.source-changed";
      }
      if (error == wire::kSourceSaveFailed) {
        return "settings.plugins.source-save-failed";
      }
      if (error == wire::kSourceCleanupFailed) {
        return "settings.plugins.source-cleanup-failed";
      }
      if (error == wire::kPluginBusy) {
        return "settings.plugins.busy";
      }
      return {};
    }

    std::string displayLocation(const PluginSource& source) {
      if (source.kind == wire::kSourcePath) {
        return source.location;
      }
      // Handwritten sources can contain secrets that the Add form does not accept.
      g_autoptr(GUri) uri = g_uri_parse(source.location.c_str(), G_URI_FLAGS_ENCODED, nullptr);
      if (!uri || !g_uri_get_host(uri)) {
        return i18n::tr("settings.plugins.source-hidden");
      }
      g_autofree char* safe = g_uri_to_string_partial(
          uri, static_cast<GUriHideFlags>(G_URI_HIDE_USERINFO | G_URI_HIDE_QUERY | G_URI_HIDE_FRAGMENT)
      );
      return safe;
    }

    auto sourceHeading(const PluginSource& source) {
      const bool git = source.kind == wire::kSourceGit;
      auto line = row(Style::spaceMd);
      auto tile = box(ColorRole::PrimaryContainer, 40, 40, Style::radiusLg);
      place(*tile, icon(git ? "git-branch" : "folder", 22, ColorRole::OnPrimaryContainer), 9, 9);
      line->addChild(std::move(tile));
      line->addChild(
          copyBlock(source.name, i18n::tr(git ? "settings.plugins.source-git" : "settings.plugins.source-path"))
      );
      return line;
    }

    auto sourceLocation(const PluginSource& source) {
      auto label =
          text(displayLocation(source), Style::fontSizeBody, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
      label->setUseMarkup(false);
      return label;
    }
  } // namespace

  bool PluginsPage::canEditSources() const {
    return m_sourceStatus && m_page.config.canEditDesktop() && !m_pending && !m_sourceCommit.pending();
  }

  void PluginsPage::setSourcesVisible(bool visible) {
    if (!visible) {
      m_sourceStatus.reset();
    }
  }

  void PluginsPage::loadSourceStatus(std::optional<bool> refresh) {
    auto& status = *m_sourceStatus;
    status.poll.stop();
    status.error.clear();
    status.job.start(
        [refresh](GCancellable*) {
          return desktop::ipc::pluginCatalog(desktop::ipc::socketPath(), Clock::now() + 500ms, refresh);
        },
        [this](auto result) {
          auto& current = *m_sourceStatus;
          if (result && result->state == State::Loading) {
            current.poll.start(250ms, [this] { loadSourceStatus(std::nullopt); });
            return;
          }
          if (!result) {
            current.error = i18n::tr("settings.plugins.disconnected");
          } else if (!result->failedSources.empty()) {
            current.error =
                i18n::tr("settings.plugins.failed-sources", "sources", StringUtils::join(result->failedSources, ", "));
          } else if (result->gitMissing) {
            current.error = i18n::tr("settings.plugins.git-missing");
          } else if (result->state == State::Failed) {
            current.error = i18n::tr("settings.plugins.failed");
          }
          m_page.requestBody(true);
        }
    );
  }

  void PluginsPage::buildSources(Flex& content) {
    const auto& store = m_page.config.desktop();
    const bool offline = enabled(m_page.model, "shell.offline_mode");
    if (!m_sourceStatus
        || m_sourceStatus->revision != store.pluginSourceRevision()
        || m_sourceStatus->offline != offline) {
      auto& status = m_sourceStatus.emplace();
      status.revision = store.pluginSourceRevision();
      status.offline = offline;
      loadSourceStatus(false);
    }
    auto heading = row();
    if (m_page.navigation.highlight() == "plugins.source") {
      m_page.layout.highlight = heading.get();
    }
    heading->addChild(sectionTitle(setting("plugins.source").title()));
    heading->addChild(ui::spacer());
    auto add = addButton(i18n::tr("settings.plugins.source-add"), [this] { openSource(std::nullopt); });
    add->inputArea()->setTabFocusKey("plugin-source.add");
    add->setEnabled(canEditSources());
    heading->addChild(std::move(add));
    content.addChild(std::move(heading));
    if (offline) {
      content.addChild(infoBox(i18n::tr("settings.plugins.offline")));
    }
    if (!m_sourceStatus->error.empty()) {
      auto line = row();
      auto error = infoBox(m_sourceStatus->error);
      error->setFlexGrow(1);
      line->addChild(std::move(error));
      line->addChild(button(
          i18n::tr("settings.window.retry"), "refresh",
          [this] {
            loadSourceStatus(true);
            m_page.requestBody(true);
          },
          ButtonVariant::Outline
      ));
      content.addChild(std::move(line));
    } else if (m_sourceStatus->job.pending() || m_sourceStatus->poll.active()) {
      content.addChild(infoBox(i18n::tr("settings.plugins.loading")));
    }
    const auto& sources = store.pluginSources();
    if (sources.empty()) {
      content.addChild(infoBox(i18n::tr("settings.plugins.source-empty")));
      return;
    }
    auto list = column(Style::spaceMd);
    for (const auto& record : sources) {
      const auto* sourceName = lookup(record, "name").get_ptr<const std::string*>();
      if (!sourceName || sourceName->empty()) {
        continue;
      }
      const auto* kind = lookup(record, "kind").get_ptr<const std::string*>();
      const auto* location = lookup(record, "location").get_ptr<const std::string*>();
      PluginSource source{
          *sourceName, kind ? *kind : wire::kSourceGit, location ? *location : "", lookup(record, "enabled") != false
      };
      auto entry = card(Style::spaceMd);
      auto line = sourceHeading(source);
      auto toggle = ui::toggle(
          {.checkedImmediate = source.enabled,
           .enabled = canEditSources(),
           .onChange = [this, name = source.name](bool checked) {
             if (!canEditSources()) {
               return;
             }
             const auto& field = setting("plugins.source");
             const auto& current = std::get<StringList>(m_page.model.get(field));
             StringList selected;
             for (const auto& item : m_page.model.pluginSources) {
               if (item == name ? checked : std::ranges::contains(current, item)) {
                 selected.push_back(item);
               }
             }
             if (m_page.model.set(field, std::move(selected))) {
               m_page.config.save(ConfigSync::Backend::Desktop);
             }
             m_page.requestBody(true);
           }}
      );
      toggle->setTabFocusKey("plugin-source.enabled." + source.name);
      line->addChild(std::move(toggle));
      entry->addChild(std::move(line));
      entry->addChild(sourceLocation(source));
      if (source.name != wire::kOfficialSourceName) {
        auto actions = row();
        actions->addChild(ui::spacer());
        auto remove = button(
            i18n::tr("settings.plugins.source-remove"), "trash", [this, source] { openSource(source); },
            ButtonVariant::Ghost, Style::controlHeightSm
        );
        remove->inputArea()->setTabFocusKey("plugin-source.remove." + source.name);
        remove->setEnabled(canEditSources());
        actions->addChild(std::move(remove));
        entry->addChild(std::move(actions));
      }
      list->addChild(std::move(entry));
    }
    content.addChild(std::move(list));
  }

  struct PluginsPage::SourceDraft {
    PluginSource source{.kind = wire::kSourceGit};
    FileChooser chooser;
    bool remove = false;
    std::optional<wire::SourceReview> review;
    Timer poll;
  };

  void PluginsPage::openSource(std::optional<PluginSource> source) {
    if (!canEditSources()) {
      return;
    }
    auto draft = std::make_shared<SourceDraft>();
    if (source) {
      draft->source = std::move(*source);
      draft->remove = true;
    }
    m_page.dialogs.open(
        [this, draft] {
          return Dialog{
              .title = i18n::tr(draft->remove ? "settings.plugins.source-remove-title" : "settings.plugins.source-add"),
              .height = kFormHeight,
              .content = DraftContent{.fill = [this, draft](ScrollView& view, Flex& footer) {
                fillSourceDialog(draft, *view.content(), footer);
              }},
          };
        },
        draft->remove ? "plugin-source.cancel" : "plugin-source.name"
    );
    if (draft->remove) {
      checkSource(draft);
    }
  }

  void PluginsPage::checkSource(const std::shared_ptr<SourceDraft>& draft) {
    if (!m_sourceStatus) {
      return;
    }
    if (!draft->review || draft->review->state != State::Loading) {
      if (!canEditSources()) {
        return;
      }
      if (!draft->remove) {
        draft->chooser.cancel();
        draft->source.name = StringUtils::trim(draft->source.name);
        draft->source.location = StringUtils::trim(draft->source.location);
      }
      draft->review.emplace();
      m_page.dialogs.rebuild("plugin-source.cancel");
    }
    m_sourcePreview.start(
        [source = draft->source, remove = draft->remove, id = draft->review->reviewId](GCancellable*) {
          return desktop::ipc::pluginSourcePreview(
              desktop::ipc::socketPath(), remove ? wire::kSourceRemove : wire::kSourceAdd, source, id,
              Clock::now() + 500ms
          );
        },
        [this, weak = std::weak_ptr(draft)](auto reply) {
          auto edit = weak.lock();
          if (!edit || !m_sourceStatus) {
            return;
          }
          if (!reply) {
            edit->review = wire::SourceReview{.state = State::Failed, .error = reply.error()};
          } else {
            edit->review = std::move(*reply);
          }
          if (edit->review->state == State::Loading) {
            edit->poll.start(250ms, [this, weak] {
              if (auto current = weak.lock()) {
                checkSource(current);
              }
            });
          } else {
            m_page.dialogs.rebuild("plugin-source.cancel");
          }
        }
    );
  }

  void PluginsPage::commitSource(const std::shared_ptr<SourceDraft>& draft) {
    if (!canEditSources() || !draft->review || draft->review->state != State::Ready) {
      return;
    }
    m_sourceCommit.start(
        [id = draft->review->reviewId](GCancellable*) {
          return desktop::ipc::pluginSourceCommit(desktop::ipc::socketPath(), id, Clock::now() + 2s);
        },
        [this, weak = std::weak_ptr(draft)](desktop::ipc::Reply reply) {
          const bool success = reply && *reply == true;
          const auto reason = reply ? std::string_view{} : sourceError(reply.error());
          const bool cleanup = !reply && reply.error() == wire::kSourceCleanupFailed;
          auto edit = weak.lock();
          if (edit && !success && !cleanup && !reason.empty()) {
            edit->review = wire::SourceReview{.state = State::Failed, .error = reply.error()};
            m_page.dialogs.rebuild("plugin-source.cancel");
          } else {
            if (edit) {
              m_page.dialogs.close();
            }
            if (!success) {
              m_page.toast.show(
                  i18n::tr(reason.empty() ? "settings.plugins.source-unconfirmed" : reason),
                  cleanup ? Notice::Warning : Notice::Error
              );
            }
          }
          m_page.config.desktopChanged();
          m_sourceStatus.reset();
          m_reload = true;
          m_page.requestBody(true);
        }
    );
    m_page.dialogs.rebuild();
    m_page.requestBody(true);
  }

  void PluginsPage::fillSourceDialog(const std::shared_ptr<SourceDraft>& draft, Flex& body, Flex& footer) {
    const auto& review = draft->review;
    const bool ready = review && review->state == State::Ready;
    const bool loading = review && review->state == State::Loading;
    const bool saving = m_sourceCommit.pending();
    auto& source = draft->source;
    const bool git = source.kind == wire::kSourceGit;
    // Only the dialog description owns the draft, so a late reply cannot close another dialog.
    const auto weak = std::weak_ptr(draft);
    if (draft->remove || ready || loading) {
      auto summary = card(Style::spaceMd);
      summary->addChild(sourceHeading(source));
      summary->addChild(sourceLocation(source));
      body.addChild(std::move(summary));
    } else {
      body.addChild(
          ui::segmented({
              .options =
                  std::vector<ui::SegmentedOption>{
                      {.label = i18n::tr("settings.plugins.source-git")},
                      {.label = i18n::tr("settings.plugins.source-path")}
                  },
              .selectedIndex = git ? 0U : 1U,
              .fontSize = Style::fontSizeBody,
              .compact = true,
              .equalSegmentWidths = true,
              .height = Style::controlHeight,
              .onChange =
                  [this, weak](std::size_t index) {
                    if (auto edit = weak.lock()) {
                      edit->chooser.cancel();
                      edit->source.kind = index == 0 ? wire::kSourceGit : wire::kSourcePath;
                      edit->source.location.clear();
                      edit->review.reset();
                      m_page.dialogs.rebuild("plugin-source.kind");
                    }
                  },
              .configure = [](Segmented& control) { control.focusArea()->setTabFocusKey("plugin-source.kind"); },
          })
      );
      static constexpr auto locationKey = "plugin-source.location";
      const auto pickFolder = [this, weak](const std::string& path) {
        auto edit = weak.lock();
        if (!edit) {
          return;
        }
        edit->chooser.open(
            folderChooserOptions(i18n::tr("settings.plugins.source-path"), path),
            [this, weak](const FileChooser::Result& result) {
              auto current = weak.lock();
              if (!current) {
                return;
              }
              if (result.status == FileChooser::Status::Selected) {
                current->source.location = result.path.string();
                current->review.reset();
                m_page.dialogs.rebuild(locationKey);
              } else if (result.status == FileChooser::Status::Failed) {
                m_page.toast.show(i18n::tr("settings.picker.open-error"), Notice::Error);
              }
            }
        );
      };
      const auto field = [&](std::string_view label, std::string_view placeholder, std::string PluginSource::* member,
                             const char* key) {
        auto group = column(Style::spaceXs);
        group->addChild(text(i18n::tr(label), Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium));
        ui::InputProps props{
            .value = source.*member,
            .placeholder = std::string(placeholder),
            .controlHeight = Style::controlHeight,
            .onChange = [weak, member](const std::string& value) {
              if (auto edit = weak.lock()) {
                if (member == &PluginSource::location) {
                  edit->chooser.cancel();
                }
                edit->source.*member = value;
              }
            },
        };
        if (!git && member == &PluginSource::location) {
          group->addChild(
              ui::pickerField({
                  .input = std::move(props),
                  .tooltip = i18n::tr("settings.picker.browse"),
                  .focusKey = key,
                  .pick = pickFolder,
              })
          );
        } else {
          auto input = ui::input(std::move(props));
          input->inputArea()->setTabFocusKey(key);
          group->addChild(std::move(input));
        }
        body.addChild(std::move(group));
      };
      field("settings.plugins.source-name", "my-plugins", &PluginSource::name, "plugin-source.name");
      field(
          git ? "settings.plugins.source-url" : "settings.plugins.source-folder",
          git ? "https://github.com/author/plugins" : "~/plugins", &PluginSource::location, locationKey
      );
    }
    if (loading || saving) {
      body.addChild(infoBox(i18n::tr(saving ? "settings.plugins.source-saving" : "settings.plugins.source-checking")));
    } else if (ready) {
      body.addChild(sectionTitle(i18n::trp("settings.plugins.source-count", static_cast<long>(review->ids.size()))));
      body.addChild(infoBox(
          i18n::tr(
              !draft->remove ? "settings.plugins.source-trust"
                  : git      ? "settings.plugins.source-delete-git"
                             : "settings.plugins.source-delete-path"
          )
      ));
      const auto details = [&](std::string_view title, const auto& ids) {
        if (!ids.empty()) {
          auto group = column(Style::spaceXs);
          group->addChild(text(i18n::tr(title), Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold, 0));
          group->addChild(text(
              StringUtils::join(ids, ", "), Style::fontSizeBody, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0
          ));
          body.addChild(std::move(group));
        }
      };
      details("settings.plugins.source-conflicts", review->conflicts);
      details(draft->remove ? "settings.plugins.source-disable" : "settings.plugins.source-affected", review->affected);
      if (draft->remove) {
        body.addChild(infoBox(i18n::tr("settings.plugins.source-undiscovered")));
      }
    } else if (review) {
      auto error = sourceError(review->error);
      body.addChild(infoBox(i18n::tr(error.empty() ? "settings.plugins.disconnected" : error)));
    }
    footer.addChild(ui::spacer());
    auto cancel = button(
        i18n::tr(
            saving                        ? "common.close"
                : ready && !draft->remove ? "settings.plugins.source-back"
                                          : "common.cancel"
        ),
        {},
        [this, weak, ready, saving] {
          auto edit = weak.lock();
          if (edit && ready && !edit->remove && !saving) {
            edit->review.reset();
            m_page.dialogs.rebuild("plugin-source.name");
          } else {
            m_page.dialogs.close();
          }
        },
        ButtonVariant::Outline
    );
    cancel->inputArea()->setTabFocusKey("plugin-source.cancel");
    footer.addChild(std::move(cancel));
    if (loading || saving) {
      return;
    }
    auto action = button(
        i18n::tr(
            ready        ? (draft->remove ? "settings.plugins.source-remove" : "settings.plugins.source-confirm")
                : review ? "settings.window.retry"
                         : "settings.plugins.source-check"
        ),
        {},
        [this, weak, ready] {
          if (auto edit = weak.lock()) {
            if (ready) {
              commitSource(edit);
            } else {
              checkSource(edit);
            }
          }
        },
        ready && draft->remove ? ButtonVariant::Destructive : ButtonVariant::Primary
    );
    action->setEnabled(canEditSources());
    action->inputArea()->setTabFocusKey("plugin-source.submit");
    footer.addChild(std::move(action));
  }
} // namespace pollen
