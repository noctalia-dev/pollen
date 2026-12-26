#include "features/calendar/accounts.h"

#include "core/files/file_chooser.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/calendar.h"
#include "pollen-desktop-ipc/client.h"
#include "ui/ui_parts.h"
#include "util/file_utils.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <format>
#include <utility>
#include <vector>

namespace pollen {
  using namespace parts;
  using parts::text;
  namespace wire = desktop::ipc::calendar;
  namespace {
    using nlohmann::json;
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;

    struct Provider {
      std::string_view type, kind, label, id;
    };
    constexpr std::array providers{
        Provider{wire::google, {}, "settings.calendar.google", wire::google},
        Provider{wire::caldav, wire::icloud, "settings.calendar.icloud", wire::icloud},
        Provider{wire::caldav, wire::custom, "settings.calendar.caldav", wire::caldav},
        Provider{wire::ics, {}, "settings.calendar.ics", wire::ics},
        Provider{wire::vdir, {}, "settings.calendar.local", "local"},
    };

    const std::string& str(const json& object, const char* key) { return object.at(key).get_ref<const std::string&>(); }

    auto providerOf(const json& account) {
      return std::ranges::find_if(providers, [&](const Provider& provider) {
        return provider.type == str(account, wire::type) && provider.kind == str(account, wire::provider);
      });
    }

    const std::string& displayName(const json& account) {
      const auto& name = str(account, wire::name);
      return name.empty() ? str(account, wire::id) : name;
    }

    bool has(const json& object, const char* key, json::value_t type) {
      auto it = object.find(key);
      return it != object.end() && it->type() == type;
    }

    constexpr std::array validationErrors{
        wire::invalidId,
        wire::duplicateId,
        wire::invalidField,
        wire::invalidUrl,
        wire::invalidPath,
        wire::invalidSelection,
        wire::missingCredential,
        wire::notRemovable,
        wire::stale,
        wire::busy,
        wire::offline,
        wire::paused
    };
    constexpr std::array operationErrors{wire::missingCredential, wire::unavailable,
                                         wire::cancelled,         wire::locked,
                                         wire::backendError,      wire::fileError,
                                         wire::configError,       wire::cleanupError};

    bool validOperation(const json& operation) {
      if (!has(operation, wire::token, json::value_t::string)
          || str(operation, wire::token).empty()
          || !has(operation, wire::id, json::value_t::string)
          || !has(operation, wire::result, json::value_t::string)) {
        return false;
      }
      const auto& result = str(operation, wire::result);
      return result == wire::pending || result == wire::success || std::ranges::contains(operationErrors, result);
    }

    bool validAccount(const json& account) {
      for (const auto* key :
           {wire::id, wire::type, wire::provider, wire::name, wire::color, wire::username, wire::serverUrl, wire::path,
            wire::status, wire::action, wire::connect}) {
        if (!has(account, key, json::value_t::string)) {
          return false;
        }
      }
      for (const auto* key : {wire::fileCredentials, wire::managedEndpoint, wire::removable}) {
        if (!has(account, key, json::value_t::boolean)) {
          return false;
        }
      }
      const auto& action = str(account, wire::action);
      const auto& state = str(account, wire::connect);
      return (action == wire::edit || action == wire::retry || action == wire::reconnect)
          && (state == wire::idle || state == wire::pending || state == wire::failed || state == wire::success)
          && has(account, wire::calendars, json::value_t::array)
          && std::ranges::all_of(account.at(wire::calendars), [](const json& id) { return id.is_string(); })
          && has(account, wire::sources, json::value_t::array)
          && std::ranges::all_of(account.at(wire::sources), [](const json& source) {
               return has(source, wire::id, json::value_t::string)
                   && has(source, wire::name, json::value_t::string)
                   && has(source, wire::defaultSelected, json::value_t::boolean)
                   && has(source, wire::selected, json::value_t::boolean);
             });
    }

    bool validSnapshot(const json& reply) {
      return has(reply, wire::enabled, json::value_t::boolean)
          && has(reply, wire::offline, json::value_t::boolean)
          && has(reply, wire::revision, json::value_t::string)
          && !str(reply, wire::revision).empty()
          && has(reply, wire::accounts, json::value_t::array)
          && std::ranges::all_of(reply.at(wire::accounts), validAccount)
          && reply.contains(wire::operation)
          && (reply.at(wire::operation).is_null() || validOperation(reply.at(wire::operation)));
    }

    std::string errorMessage(std::string_view result) {
      if (std::ranges::contains(validationErrors, result) || std::ranges::contains(operationErrors, result)) {
        return i18n::tr(std::format("settings.calendar.error.{}", result));
      }
      return i18n::tr("settings.calendar.unconfirmed");
    }

    std::unique_ptr<Label> note(std::string_view message) {
      return text(message, Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
    }
  } // namespace

  CalendarAccounts::CalendarAccounts(CalendarHost host) : m_host(std::move(host)) {}

  bool CalendarAccounts::canWrite() const {
    if (!m_host.canEditDesktop() || pending() || m_unavailable) {
      return false;
    }
    const auto& operation = m_snapshot.at(wire::operation);
    return operation.is_null() || operation.at(wire::result) != wire::pending;
  }

  bool CalendarAccounts::connecting() const {
    return std::ranges::any_of(m_snapshot.at(wire::accounts), [](const Json& account) {
      return account.at(wire::connect) == wire::pending;
    });
  }

  void CalendarAccounts::updateActions() {
    const bool editable = canWrite();
    if (m_save) {
      m_save->setEnabled(editable);
    }
    if (m_remove) {
      m_remove->setEnabled(editable);
    }
    if (m_connect) {
      const bool offline = m_snapshot.at(wire::offline).get<bool>();
      const bool busy = connecting();
      m_connect->setEnabled(editable && !offline && !busy);
      m_googleHint->setText(
          i18n::tr(
              m_unavailable ? "settings.calendar.unavailable"
                  : offline ? "settings.calendar.offline"
                  : busy    ? "settings.calendar.connecting"
                            : "settings.calendar.browser"
          )
      );
    }
  }

  void CalendarAccounts::refresh() {
    auto reply = desktop::ipc::calendarAccounts(desktop::ipc::socketPath(), Clock::now() + 150ms);
    const bool unavailable = !reply || !validSnapshot(*reply);
    if (m_unavailable != unavailable || (!unavailable && m_snapshot != *reply)) {
      m_unavailable = unavailable;
      if (!unavailable) {
        m_snapshot = std::move(*reply);
      } else if (m_draft) {
        m_host.feedback(i18n::tr("settings.calendar.unavailable"), Notice::Error);
      }
      m_listDirty = true;
      updateActions();
    }
    if (m_pending && !m_unavailable) {
      const auto& operation = m_snapshot.at(wire::operation);
      if (operation.is_null()
          || str(operation, wire::token) != m_pending->token
          || str(operation, wire::id) != m_pending->id) {
        finish({});
      } else if (operation.at(wire::result) != wire::pending) {
        finish(str(operation, wire::result));
      }
    }
    if (m_listDirty) {
      m_host.requestBody();
    }
  }

  void CalendarAccounts::sync() {
    if (!canWrite()) {
      return;
    }
    auto reply = desktop::ipc::calendarRefresh(desktop::ipc::socketPath(), Clock::now() + 2s);
    if (!reply || !reply->is_object() || !reply->empty()) {
      m_host.feedback(
          !reply && std::ranges::contains(validationErrors, reply.error()) ? errorMessage(reply.error())
                                                                           : i18n::tr("settings.calendar.unavailable"),
          Notice::Error
      );
    } else {
      m_host.feedback(i18n::tr("settings.calendar.requested"), Notice::Info);
    }
    refresh();
  }

  void CalendarAccounts::addList(Flex& content) {
    m_listDirty = false;
    auto section = column();
    auto header = row();
    header->addChild(sectionTitle(i18n::tr("settings.calendar.accounts")));
    header->addChild(ui::spacer());
    auto panel = card(Style::cardPadding, Style::spaceMd);
    if (m_unavailable) {
      auto line = row();
      line->addChild(copyBlock(i18n::tr("settings.calendar.unavailable"), {}, Style::fontSizeBody));
      line->addChild(
          button(i18n::tr("settings.window.retry"), "refresh", [this] { refresh(); }, ButtonVariant::Outline)
      );
      panel->addChild(std::move(line));
    } else {
      const auto& accounts = m_snapshot.at(wire::accounts);
      const bool enabled = m_snapshot.at(wire::enabled).get<bool>();
      const bool editable = canWrite();
      if (enabled && !accounts.empty()) {
        auto now = button(
            i18n::tr("settings.calendar.sync"), "refresh", [this] { sync(); }, ButtonVariant::Outline,
            Style::controlHeightSm
        );
        now->setEnabled(editable);
        header->addChild(std::move(now));
      }
      auto add = addButton(i18n::tr("settings.calendar.add"), [this] { open(); });
      add->inputArea()->setTabFocusKey("calendar.add");
      add->setEnabled(editable);
      header->addChild(std::move(add));
      if (accounts.empty()) {
        panel->addChild(note(i18n::tr("settings.calendar.empty")));
      } else if (!enabled) {
        auto line = row();
        auto paused = note(i18n::tr("settings.calendar.paused"));
        paused->setFlexGrow(1);
        line->addChild(std::move(paused));
        auto enable = button(
            i18n::tr("settings.calendar.enable"), "", [this] { m_host.enableSync(); }, ButtonVariant::Outline,
            Style::controlHeightSm
        );
        enable->setEnabled(editable);
        line->addChild(std::move(enable));
        panel->addChild(std::move(line));
      }
      if (m_snapshot.at(wire::offline).get<bool>()) {
        panel->addChild(note(i18n::tr("settings.calendar.offline")));
      }
      if (pending()
          || (!m_snapshot.at(wire::operation).is_null()
              && m_snapshot.at(wire::operation).at(wire::result) == wire::pending)) {
        panel->addChild(note(i18n::tr("settings.calendar.saving")));
      }
      for (const auto& account : accounts) {
        const auto* provider = providerOf(account);
        const bool supported = provider != providers.end() && !str(account, wire::id).empty();
        const auto& state = str(account, wire::connect);
        const auto& action = str(account, wire::action);
        auto line = row();
        auto label = i18n::tr(supported ? provider->label : "settings.calendar.unsupported");
        const auto status = state == wire::pending ? i18n::tr("settings.calendar.connecting")
            : state == wire::failed                ? i18n::tr("settings.calendar.failed")
                                                   : str(account, wire::status);
        if (!status.empty()) {
          label += " · " + status;
        }
        line->addChild(copyBlock(displayName(account), label, Style::fontSizeBody));
        if (supported) {
          const auto& id = str(account, wire::id);
          const bool reconnect = action == wire::reconnect || state == wire::failed;
          if (state != wire::pending && (reconnect || action == wire::retry)) {
            auto recover = button(
                i18n::tr(reconnect ? "settings.calendar.reconnect" : "settings.window.retry"), "",
                [this, id, reconnect] {
                  if (reconnect) {
                    open(id);
                  } else {
                    sync();
                  }
                },
                ButtonVariant::Ghost, Style::controlHeightSm
            );
            recover->setEnabled(editable && (reconnect || enabled));
            line->addChild(std::move(recover));
          }
          auto edit = button(
              i18n::tr("settings.calendar.edit"), "", [this, id] { open(id); }, ButtonVariant::Outline,
              Style::controlHeightSm
          );
          edit->inputArea()->setTabFocusKey("calendar.edit." + id);
          edit->setEnabled(editable);
          line->addChild(std::move(edit));
        }
        panel->addChild(std::move(line));
      }
    }
    section->addChild(std::move(header));
    section->addChild(std::move(panel));
    content.addChild(std::move(section));
  }

  const std::string& CalendarAccounts::Draft::value(const char* key) const {
    static const std::string empty;
    if (fields.contains(key)) {
      return str(fields, key);
    }
    return create() ? empty : str(account, key);
  }

  CalendarAccounts::Draft::Draft() = default;

  void CalendarAccounts::Draft::change(const char* key, const std::string& value) {
    if (create() ? value.empty() : str(account, key) == value) {
      fields.erase(key);
    } else {
      fields[key] = value;
    }
  }

  void CalendarAccounts::open(std::string_view id) {
    if (!canWrite() || m_draft) {
      return;
    }
    auto& draft = m_draft.emplace();
    draft.revision = str(m_snapshot, wire::revision);
    if (id.empty()) {
      chooseProvider(0);
      return;
    }
    const auto& accounts = m_snapshot.at(wire::accounts);
    auto it = std::ranges::find_if(accounts, [id](const Json& account) { return str(account, wire::id) == id; });
    if (it == accounts.end() || providerOf(*it) == providers.end()) {
      m_draft.reset();
      return;
    }
    draft.account = *it;
    draft.id = id;
    draft.provider = static_cast<std::size_t>(providerOf(*it) - providers.begin());
    showEditor("calendar.name");
  }

  void CalendarAccounts::chooseProvider(std::size_t index) {
    auto& draft = *m_draft;
    clearPassword();
    m_host.fileChooser.cancel();
    draft.provider = index;
    for (const auto* key : {wire::serverUrl, wire::username, wire::path, wire::color}) {
      draft.fields.erase(key);
    }
    if (!draft.manualId) {
      const auto base = providers[index].id;
      draft.id = base;
      int suffix = 2;
      while (std::ranges::any_of(m_snapshot.at(wire::accounts), [&](const Json& account) {
        return account.at(wire::id) == draft.id;
      })) {
        draft.id = std::format("{}_{}", base, suffix++);
      }
    }
    showEditor("calendar.provider");
  }

  void CalendarAccounts::chooseFolder() {
    auto path = FileUtils::expandUserPath(m_draft->value(wire::path));
    std::error_code ec;
    if (!path.is_absolute() || !std::filesystem::is_directory(path, ec)) {
      path.clear();
    }
    m_host.fileChooser.open(
        {.title = i18n::tr("settings.calendar.folder"), .startDirectory = std::move(path), .directory = true},
        [this](const FileChooser::Result& result) {
          if (result.status == FileChooser::Status::Selected) {
            m_draft->change(wire::path, result.path.string());
            showEditor("calendar.path");
          } else if (result.status == FileChooser::Status::Failed) {
            m_host.feedback(i18n::tr("settings.picker.open-error"), Notice::Error);
          }
        }
    );
  }

  void CalendarAccounts::setColor(const std::string& value) {
    m_draft->change(wire::color, value);
    showEditor("calendar.color");
  }

  void CalendarAccounts::preservePasswordField() {
    m_save = m_connect = m_remove = nullptr;
    m_googleHint = nullptr;
    // Move the live control across a resize or color change, never its text into the draft.
    if (m_password && m_password->parent()) {
      m_detachedPassword = m_password->parent()->removeChild(m_password);
    }
  }

  void CalendarAccounts::clearPassword() {
    if (m_password) {
      m_password->setValue({});
      m_password = nullptr;
      m_detachedPassword.reset();
    }
  }

  void CalendarAccounts::discard() {
    clearPassword();
    m_save = m_connect = m_remove = nullptr;
    m_googleHint = nullptr;
    m_host.fileChooser.cancel();
    m_draft.reset();
  }

  void CalendarAccounts::showEditor(std::string focus) {
    m_host.dialogs.open(
        [this] {
          return Dialog{
              .glyph = "calendar-event",
              .title = i18n::tr(m_draft->create() ? "settings.calendar.add" : "settings.calendar.edit-account"),
              .width = kFormWidth,
              .height = kFormHeight,
              .content =
                  DraftContent{
                      .fill =
                          [this](ScrollView& body, Flex& footer) {
                            buildEditor(*body.content());
                            buildFooter(footer);
                          },
                  },
              .beforeRebuild = [this] { preservePasswordField(); },
              .onClose = [this] { discard(); },
          };
        },
        std::move(focus)
    );
  }

  void CalendarAccounts::addSources(Flex& content) {
    auto& sources = m_draft->account.at(wire::sources);
    auto header = row();
    header->addChild(sectionTitle(i18n::tr("settings.calendar.sources")));
    header->addChild(ui::spacer());
    auto defaults = button(
        i18n::tr("settings.calendar.defaults"), "",
        [this] {
          for (auto& source : m_draft->account.at(wire::sources)) {
            source[wire::selected] = source.at(wire::defaultSelected);
          }
          m_draft->selection = Selection::Defaults;
          showEditor("calendar.defaults");
        },
        ButtonVariant::Outline, Style::controlHeightSm
    );
    defaults->inputArea()->setTabFocusKey("calendar.defaults");
    header->addChild(std::move(defaults));
    content.addChild(std::move(header));
    if (sources.empty()) {
      content.addChild(note(i18n::tr("settings.calendar.discovery")));
      return;
    }
    auto panel = card(Style::cardPadding);
    for (auto& source : sources) {
      auto line = row();
      const auto& name = str(source, wire::name);
      auto label = text(
          name.empty() ? i18n::tr("settings.calendar.unnamed") : name, Style::fontSizeBody, ColorRole::OnSurface,
          FontWeight::Normal, 0
      );
      label->setFlexGrow(1);
      line->addChild(std::move(label));
      auto toggle = ui::toggle({.checkedImmediate = source.at(wire::selected).get<bool>()});
      toggle->setTabFocusKey("calendar.source." + str(source, wire::id));
      toggle->setOnChange([this, &source, &sources, control = toggle.get()](bool checked) {
        if (!checked
            && std::ranges::count_if(sources, [](const Json& item) { return item.at(wire::selected).get<bool>(); })
                == 1) {
          control->setCheckedImmediate(true);
          m_host.feedback(i18n::tr("settings.calendar.keep-one"), Notice::Warning);
          return;
        }
        source[wire::selected] = checked;
        m_draft->selection = Selection::Custom;
      });
      line->addChild(std::move(toggle));
      panel->addChild(std::move(line));
    }
    content.addChild(std::move(panel));
  }

  void CalendarAccounts::buildEditor(Flex& content) {
    auto& draft = *m_draft;
    if (pending() || !draft.blocked.empty()) {
      content.addChild(infoBox(pending() ? i18n::tr("settings.calendar.saving") : draft.blocked));
      return;
    }
    if (draft.confirming) {
      content.addChild(infoBox(i18n::tr("settings.calendar.confirm", "name", displayName(draft.account))));
      return;
    }
    const auto& provider = providers[draft.provider];
    const bool google = provider.type == wire::google;
    const bool managed = !draft.create() && draft.account.at(wire::managedEndpoint).get<bool>();
    const bool file = !draft.create() && draft.account.at(wire::fileCredentials).get<bool>();
    if (draft.create()) {
      std::vector<ui::SegmentedOption> choices;
      choices.reserve(providers.size());
      for (const auto& choice : providers) {
        choices.push_back({.label = i18n::tr(choice.label)});
      }
      content.addChild(
          ui::segmented(
              {.options = std::move(choices),
               .selectedIndex = draft.provider,
               .fontSize = Style::fontSizeBody,
               .compact = true,
               .equalSegmentWidths = true,
               .height = Style::controlHeight,
               .onChange = [this](std::size_t index) { chooseProvider(index); },
               .configure = [](Segmented& control) { control.focusArea()->setTabFocusKey("calendar.provider"); }}
          )
      );
    } else {
      content.addChild(copyBlock(
          i18n::tr(provider.label), i18n::tr("settings.calendar.identity", "id", draft.id), Style::fontSizeBody
      ));
    }
    auto fields = card(Style::cardPadding, Style::spaceMd);
    auto field = [&](const char* key, std::string_view label, std::string_view hint = {}, bool readOnly = false) {
      auto line = row(Style::spaceMd);
      line->addChild(copyBlock(i18n::tr(label), i18n::tr(hint), Style::fontSizeBody));
      const bool password = key == std::string_view(wire::password);
      const bool id = key == std::string_view(wire::id);
      if (password && m_detachedPassword) {
        line->addChild(std::move(m_detachedPassword));
      } else {
        auto input = ui::input(
            {.passwordMode = password || (provider.type == wire::ics && key == std::string_view(wire::serverUrl)),
             .enabled = !readOnly,
             .width = 290,
             .height = Style::controlHeight}
        );
        input->inputArea()->setTabFocusKey(std::string("calendar.") + key);
        if (password) {
          m_password = input.get();
        } else {
          input->setValue(id ? draft.id : draft.value(key));
          input->setOnChange([this, key, id](const std::string& value) {
            if (id) {
              m_draft->id = value;
              m_draft->manualId = true;
            } else {
              if (key == std::string_view(wire::path)) {
                m_host.fileChooser.cancel();
              }
              m_draft->change(key, value);
            }
          });
        }
        line->addChild(std::move(input));
      }
      if (key == std::string_view(wire::path)) {
        auto browse = button("", "folder", [this] { chooseFolder(); }, ButtonVariant::Outline);
        browse->setTooltip(i18n::tr("settings.picker.browse"));
        line->addChild(std::move(browse));
      }
      fields->addChild(std::move(line));
    };
    if (draft.create()) {
      field(wire::id, "settings.calendar.id", "settings.calendar.id-hint");
    }
    field(wire::name, "settings.calendar.name", "settings.calendar.optional");
    if (provider.type == wire::caldav) {
      if (provider.kind == wire::custom) {
        field(wire::serverUrl, "settings.calendar.server", "settings.calendar.server-hint", managed);
      }
      field(
          wire::username, provider.kind == wire::icloud ? "settings.calendar.apple-id" : "settings.calendar.username",
          {}, managed
      );
      if (managed) {
        fields->addChild(note(i18n::tr(file ? "settings.calendar.file" : "settings.calendar.managed")));
      }
      if (!file) {
        field(
            wire::password, "settings.calendar.password",
            provider.kind == wire::icloud ? "settings.calendar.apple-password" : "settings.calendar.password-hint"
        );
        if (!draft.create()) {
          fields->addChild(note(i18n::tr("settings.calendar.keep-password")));
        }
      }
    } else if (provider.type == wire::ics) {
      field(wire::serverUrl, "settings.calendar.subscription", "settings.calendar.subscription-hint");
    } else if (provider.type == wire::vdir) {
      field(wire::path, "settings.calendar.folder", "settings.calendar.folder-hint");
    }
    if (!google) {
      auto line = row();
      line->addChild(copyBlock(i18n::tr("settings.calendar.color"), {}, Style::fontSizeBody));
      const auto& color = draft.value(wire::color);
      Color initial = palette.primary;
      if (tryParseHexColor(color, initial)) {
        line->addChild(ui::box({.fill = fixedColorSpec(initial), .styleRadius = 10, .width = 20, .height = 20}));
      }
      auto pick = button(
          color.empty() ? i18n::tr("settings.controls.custom-color") : color, "",
          [this, initial] {
            m_host.pickerDialog.open(
                ColorRequest{
                    .title = i18n::tr("settings.calendar.color"),
                    .color = initial,
                    .apply = [this](const Color& chosen) { setColor(formatRgbHex(chosen)); }
                }
            );
          },
          ButtonVariant::Outline
      );
      pick->inputArea()->setTabFocusKey("calendar.color");
      line->addChild(std::move(pick));
      if (!color.empty()) {
        line->addChild(button(i18n::tr("settings.calendar.default-color"), "", [this] { setColor({}); }));
      }
      fields->addChild(std::move(line));
    }
    content.addChild(std::move(fields));
    if (google) {
      content.addChild(infoBox(i18n::tr("settings.calendar.disclosure")));
      auto hint = note(i18n::tr("settings.calendar.browser"));
      m_googleHint = hint.get();
      content.addChild(std::move(hint));
    }
    if (!draft.create()) {
      if (!draft.account.at(wire::removable).get<bool>()) {
        content.addChild(note(i18n::tr("settings.calendar.file-account")));
      }
      if (provider.type != wire::ics) {
        addSources(content);
      }
    }
  }

  void CalendarAccounts::buildFooter(Flex& footer) {
    const auto& draft = *m_draft;
    const auto close = [this] { m_host.dialogs.close(); };
    if (pending() || !draft.blocked.empty()) {
      footer.addChild(ui::spacer());
      auto exit = button(i18n::tr("common.close"), "", close, ButtonVariant::Outline);
      exit->inputArea()->setTabFocusKey("calendar.close");
      footer.addChild(std::move(exit));
      return;
    }
    if (draft.confirming) {
      footer.addChild(ui::spacer());
      auto keep = button(
          i18n::tr("settings.calendar.keep"), "",
          [this] {
            m_draft->confirming = false;
            showEditor("calendar.remove");
          },
          ButtonVariant::Outline
      );
      keep->inputArea()->setTabFocusKey("calendar.keep");
      footer.addChild(std::move(keep));
      auto remove =
          button(i18n::tr("settings.calendar.remove"), "trash", [this] { submit(false); }, ButtonVariant::Destructive);
      m_remove = remove.get();
      footer.addChild(std::move(remove));
      updateActions();
      return;
    }
    if (!draft.create() && draft.account.at(wire::removable).get<bool>()) {
      auto remove = button(i18n::tr("settings.calendar.remove"), "trash", [this] {
        m_host.fileChooser.cancel();
        clearPassword();
        m_draft->confirming = true;
        showEditor("calendar.keep");
      });
      remove->inputArea()->setTabFocusKey("calendar.remove");
      m_remove = remove.get();
      footer.addChild(std::move(remove));
    }
    footer.addChild(ui::spacer());
    footer.addChild(button(i18n::tr("common.cancel"), "", close, ButtonVariant::Outline));
    const bool google = providers[draft.provider].type == wire::google;
    if (!google || !draft.create()) {
      auto save = button(
          i18n::tr("settings.calendar.save"), "check", [this] { submit(false); },
          google ? ButtonVariant::Outline : ButtonVariant::Primary
      );
      m_save = save.get();
      footer.addChild(std::move(save));
    }
    if (google) {
      auto connect =
          button(i18n::tr("settings.calendar.connect"), "", [this] { submit(true); }, ButtonVariant::Primary);
      m_connect = connect.get();
      footer.addChild(std::move(connect));
    }
    updateActions();
  }

  void CalendarAccounts::submit(bool connect) {
    if (!m_draft || !canWrite() || !m_draft->blocked.empty()) {
      return;
    }
    m_host.fileChooser.cancel();
    const auto& draft = *m_draft;
    auto send = [&] {
      const auto socket = desktop::ipc::socketPath();
      if (draft.confirming) {
        return desktop::ipc::calendarRemove(socket, draft.id, draft.revision, Clock::now() + 2s);
      }
      Json request{
          {wire::revision, draft.revision},
          {wire::create, draft.create()},
          {wire::id, draft.id},
          {wire::fields, draft.fields},
          {wire::connect, connect}
      };
      auto& fields = request.at(wire::fields);
      if (draft.create()) {
        const auto& provider = providers[draft.provider];
        fields[wire::type] = provider.type;
        if (provider.type == wire::caldav) {
          fields[wire::provider] = provider.kind;
        }
      } else if (
          draft.selection != Selection::Unchanged
          && !fields.contains(wire::serverUrl)
          && !fields.contains(wire::username)
          && !fields.contains(wire::path)
      ) {
        auto& calendars = fields[wire::calendars] = Json::array();
        if (draft.selection == Selection::Custom) {
          for (const auto& source : draft.account.at(wire::sources)) {
            if (source.at(wire::selected).get<bool>()) {
              calendars.push_back(source.at(wire::id));
            }
          }
        }
      }
      if (connect) {
        request[wire::activationToken] = m_host.activationToken();
      }
      if (m_password && !m_password->value().empty()) {
        request[wire::password] = m_password->value();
        m_password->setValue({});
      }
      return desktop::ipc::calendarSave(socket, std::move(request), Clock::now() + 2s);
    };
    auto reply = send();
    if (reply && validOperation(*reply) && reply->at(wire::id) == draft.id) {
      const auto& result = str(*reply, wire::result);
      if (result == wire::pending) {
        m_pending = Pending{str(*reply, wire::token), draft.id};
        clearPassword();
        showEditor("calendar.close");
      } else {
        finish(result);
      }
    } else {
      finish(
          !reply && std::ranges::contains(validationErrors, reply.error()) ? std::string_view(reply.error())
                                                                           : std::string_view{}
      );
    }
    refresh();
  }

  void CalendarAccounts::finish(std::string_view result) {
    const bool async = pending();
    m_pending.reset();
    if (result == wire::success) {
      if (m_draft) {
        m_host.dialogs.close();
      }
      m_host.refreshDesktop();
      return;
    }
    const auto error = errorMessage(result);
    if (result.empty() || result == wire::stale) {
      m_host.refreshDesktop();
      if (m_draft) {
        clearPassword();
        m_draft->blocked = error;
        showEditor("calendar.close");
        return;
      }
    }
    if (async && m_draft) {
      showEditor(m_draft->confirming ? "calendar.keep" : "calendar.name");
    }
    m_host.feedback(error, Notice::Error);
  }
} // namespace pollen
