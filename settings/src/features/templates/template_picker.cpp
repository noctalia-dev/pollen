#include "features/templates/template_picker.h"

#include "app/config_sync.h"
#include "app/toast.h"
#include "backends/desktop/community.h"
#include "core/log.h"
#include "dialogs/dialogs.h"
#include "pollen-desktop-ipc/client.h"
#include "ui/action_overlay.h"
#include "ui/controls/scroll_view.h"
#include "ui/ui_parts.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <gio/gio.h>
#include <ranges>
#include <utility>

namespace pollen {
  using namespace parts;
  using parts::text;
  namespace community = desktop::ipc::community;
  using community::State;

  namespace {
    std::string displayName(std::string id) {
      std::ranges::replace_if(id, [](char c) { return c == '-' || c == '_'; }, ' ');
      if (!id.empty()) {
        id.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(id.front())));
      }
      return id;
    }

    std::string status(State state, bool review) {
      switch (state) {
      case State::Failed:
        return i18n::tr(review ? "settings.templates.review-failed" : "settings.templates.catalog-failed");
      case State::Offline:
        return i18n::tr("settings.templates.offline");
      case State::Loading:
        return i18n::tr(review ? "settings.templates.review-loading" : "settings.templates.loading");
      case State::Ready:
        return {};
      }
      return {};
    }

    void addEntry(Flex& body, const community::TemplateEntry& entry, const Model& model) {
      auto details = card();
      details->addChild(text(entry.id, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold, 0));
      const auto detail = [&](const char* key, const std::string& value) {
        if (value.empty()) {
          return;
        }
        auto field = column(Style::spaceXs);
        field->addChild(
            text(i18n::tr(key), Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Medium, 0)
        );
        field->addChild(text(value, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Normal, 0));
        details->addChild(std::move(field));
      };
      const auto path = [](const std::string& value) {
        return FileUtils::xdgPathForDisplay(FileUtils::expandXdgBaseDir(value));
      };
      if (!entry.builtinTemplate.empty()) {
        const auto app = std::ranges::find(model.builtinTemplates, entry.builtinTemplate, &Model::AppTemplate::id);
        detail("settings.templates.builtin", app == model.builtinTemplates.end() ? entry.builtinTemplate : app->name);
      }
      if (!entry.requiresPath.empty()) {
        detail("settings.templates.requires", path(entry.requiresPath));
      }
      for (const auto& output : entry.outputs) {
        detail("settings.templates.output", path(output));
      }
      detail("settings.templates.reload", entry.reload);
      body.addChild(std::move(details));
    }
  } // namespace

  const char* TemplatePicker::styleNotice(const Setting& field) const {
    if (field.source == ChoiceSource::QtWidgetStyles) {
      const auto& qt = m_page.config.qtColorSchemes();
      if (!qt.styleOverride.empty()) {
        return "settings.templates.qt-style-external";
      }
      const auto& selected = std::get<std::string>(m_page.model.get(field));
      if (!selected.empty() && std::ranges::none_of(std::views::keys(qt.widgetStyles), [&](const auto& key) {
            return StringUtils::equalsInsensitive(key, selected);
          })) {
        return "settings.templates.qt-style-missing";
      }
      return nullptr;
    }
    if (field.source == ChoiceSource::QtColorSchemes) {
      const auto& qt = m_page.config.qtColorSchemes();
      const auto& selected = std::get<std::string>(m_page.model.get(field));
      const auto& current = selected.empty() ? qt.current : selected;
      return qt.changedExternally                             ? "settings.templates.qt-changed"
          : qt.failed                                         ? "settings.templates.qt-failed"
          : !current.empty() && !qt.schemes.contains(current) ? "settings.templates.qt-missing"
          : !current.empty() && qt.overridden                 ? "settings.templates.qt-external"
          : qt.schemes.empty()                                ? "settings.templates.qt-empty"
                                                              : nullptr;
    }
    if (field.source == ChoiceSource::GtkThemes) {
      const auto& gtk = m_page.config.gtkThemes();
      const auto& selected = std::get<std::string>(m_page.model.get(field));
      return !gtk.writable                                      ? "settings.templates.gtk-unavailable"
          : gtk.failed                                          ? "settings.templates.gtk-failed"
          : gtk.changedExternally                               ? "settings.templates.gtk-external"
          : !selected.empty() && !gtk.themes.contains(selected) ? "settings.templates.gtk-missing"
          : gtk.themes.empty()                                  ? "settings.templates.gtk-empty"
                                                                : nullptr;
    }
    return nullptr;
  }

  void
  TemplatePicker::addBuiltinControls(Flex& block, const Setting& field, const std::function<void(StringList)>& change) {
    const auto& model = m_page.model;
    const float width = m_page.layout.width - 2 * (Style::spaceMd + Style::spaceXs);
    const auto& selected = std::get<StringList>(model.get(field));
    const auto& catalog = model.builtinTemplates;
    if (catalog.empty()) {
      block.addChild(text(i18n::tr("settings.templates.empty"), Style::fontSizeBody, ColorRole::OnSurfaceVariant));
      return;
    }
    const auto cols = static_cast<std::size_t>(std::clamp(width / (Style::fontSizeBody * 16), 1.F, 4.F));
    for (std::size_t start = 0; start < catalog.size(); start += cols) {
      auto band = row(Style::spaceSm);
      for (std::size_t i = start; i < start + cols; ++i) {
        if (i >= catalog.size()) {
          band->addChild(ui::column({.flexGrow = 1.0F})); // an empty cell, with the same gaps as the others
          continue;
        }
        const auto& app = catalog[i];
        const bool active = std::ranges::contains(selected, app.id);
        auto tile = row(Style::spaceSm);
        tile->setFlexGrow(1);
        tile->setPadding(Style::spaceMd);
        tile->setStyleRadius(Style::radiusLg);
        auto copy = column(Style::spaceXs);
        copy->setFlexGrow(1);
        auto title = text(app.name, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold);
        title->setEllipsize(TextEllipsize::End);
        ActionOverlayOptions options{.chosen = active, .style = kCardStyle, .parts = {{title.get()}}};
        copy->addChild(std::move(title));
        if (!app.outputs.empty()) {
          auto file = text(
              std::filesystem::path(app.outputs.front()).filename().string(), Style::fontSizeCaption,
              ColorRole::OnSurfaceVariant
          );
          file->setEllipsize(TextEllipsize::End);
          options.parts.push_back({file.get(), ColorRole::OnSurfaceVariant});
          copy->addChild(std::move(file));
        }
        tile->addChild(std::move(copy));
        if (active) {
          auto check = icon("check", Style::fontSizeTitle);
          options.parts.push_back({check.get()});
          tile->addChild(std::move(check));
        }
        auto card = ui::actionItem(
            std::move(tile),
            [&model, &field, id = app.id, change] {
              auto next = std::get<StringList>(model.get(field));
              if (!std::erase(next, id)) {
                next.push_back(id);
              }
              change(std::move(next));
            },
            std::move(options)
        );
        card->setTabFocusKey(field.id + "." + app.id);
        StringList paths;
        for (const auto& output : app.outputs) {
          paths.push_back(FileUtils::xdgPathForDisplay(FileUtils::expandXdgBaseDir(output)));
        }
        card->setTooltip(StringUtils::join(paths, "\n"));
        band->addChild(std::move(card));
      }
      block.addChild(std::move(band));
    }
  }

  void TemplatePicker::addControls(Flex& block, const Setting& field) {
    m_field = &field;
    const auto& selected = std::get<StringList>(m_page.model.get(field));
    const bool enabled =
        m_page.config.canEditDesktop() && m_page.model.isVisible(field) && m_page.model.isEnabled(field);
    auto header = row();
    if (!selected.empty()) {
      header->addChild(text(i18n::tr("settings.templates.selected", "count", std::to_string(selected.size()))));
    }
    header->addChild(ui::spacer());
    auto browse = addButton(i18n::tr("settings.templates.add"), [this] {
      m_editing = false;
      loadCatalog();
      m_page.dialogs.open([this] { return catalogDialog(); });
    });
    browse->setEnabled(enabled);
    browse->inputArea()->setTabFocusKey(field.id);
    header->addChild(std::move(browse));
    block.addChild(std::move(header));
    for (const auto& id : selected) {
      auto line = row();
      auto label = text(displayName(id), Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium, 0);
      label->setFlexGrow(1);
      line->addChild(std::move(label));
      auto edit = button(
          i18n::tr("settings.templates.review"), "file",
          [this, id] {
            m_editing = true;
            review(id);
          },
          ButtonVariant::Ghost, Style::controlHeightSm
      );
      edit->setEnabled(enabled);
      edit->inputArea()->setTabFocusKey(field.id + ".review." + id);
      line->addChild(std::move(edit));
      auto remove = button(
          i18n::tr("settings.templates.remove"), "trash", [this, id] { apply(id, false); }, ButtonVariant::Ghost,
          Style::controlHeightSm
      );
      remove->setEnabled(enabled);
      remove->setTooltip(id);
      remove->inputArea()->setTabFocusKey(field.id + "." + id);
      line->addChild(std::move(remove));
      block.addChild(std::move(line));
    }
  }

  void TemplatePicker::loadCatalog(bool refresh) {
    m_options.clear();
    m_state = State::Loading;
    m_request.emplace().start(
        [refresh](GCancellable* cancel) {
          return pollDesktop<community::TemplateCatalog>(
              cancel, [force = refresh](const auto& socket, auto deadline) mutable {
                // Only the first poll should start a download.
                return desktop::ipc::communityTemplates(socket, deadline, std::exchange(force, false));
              }
          );
        },
        [this](community::TemplateCatalog catalog) {
          m_state = catalog.state;
          m_options.reserve(catalog.templates.size());
          for (auto& app : catalog.templates) {
            auto label = displayName(app.id);
            auto search = StringUtils::normalizeForSearch(app.id + " " + label + " " + app.category);
            m_options.push_back({std::move(app.id), std::move(label), std::move(app.category), std::move(search)});
          }
          std::ranges::sort(m_options, {}, &Option::label);
          m_page.dialogs.rebuild();
        }
    );
  }

  auto TemplatePicker::matches(std::string_view query) const {
    const auto& selected = std::get<StringList>(m_page.model.get(*m_field));
    return m_options
        | std::views::filter([&selected, search = StringUtils::normalizeForSearch(query)](const Option& app) {
             return app.search.contains(search) && !std::ranges::contains(selected, app.id);
           });
  }

  Dialog TemplatePicker::catalogDialog() {
    return {
        .glyph = "color-swatch",
        .title = i18n::tr("settings.templates.add"),
        .content =
            OptionContent{
                .placeholder = i18n::tr("settings.templates.search"),
                .empty = m_state != State::Ready
                    ? status(m_state, false)
                    : i18n::tr(matches({}).empty() ? "settings.templates.all-added" : "settings.templates.no-matches"),
                .fill =
                    [this](Flex& list, std::string_view query, std::size_t limit) {
                      std::size_t count = 0;
                      for (const auto& app : matches(query)) {
                        if (count++ < limit) {
                          auto line = row(Style::spaceSm);
                          line->setPadding(Style::spaceSm, kOptionInset);
                          line->setStyleRadius(Style::radiusMd);
                          auto name = text(app.label, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium);
                          auto category = text(app.category, Style::fontSizeCaption);
                          ActionOverlayOptions options{
                              .style = {}, .parts = {{name.get()}, {category.get(), ColorRole::OnSurfaceVariant}}
                          };
                          line->addChild(std::move(name));
                          line->addChild(ui::spacer());
                          line->addChild(std::move(category));
                          auto item =
                              ui::actionItem(std::move(line), [this, id = app.id] { review(id); }, std::move(options));
                          item->setTooltip(app.id);
                          list.addChild(std::move(item));
                        }
                      }
                      return count;
                    },
                .submit =
                    [this](std::string_view query) {
                      auto found = matches(query);
                      if (!found.empty()) {
                        review(found.front().id);
                      }
                    },
                .batch = 30,
            },
        .addActions =
            [this](Flex& header) {
              if (m_state == State::Ready || m_state == State::Failed) {
                const auto* const label =
                    m_state == State::Failed ? "settings.window.retry" : "settings.templates.refresh";
                header.addChild(button(i18n::tr(label), "refresh", [this] {
                  loadCatalog(true);
                  m_page.dialogs.rebuild();
                }));
              }
            },
        .onClose = [this] { m_request.reset(); },
    };
  }

  void TemplatePicker::review(std::string id) {
    m_id = std::move(id);
    m_review = {.state = State::Loading};
    m_request.emplace().start(
        [id = m_id](GCancellable* cancel) {
          return pollDesktop<community::TemplateReview>(
              cancel, [&id](std::string_view socket, desktop::ipc::Deadline deadline) {
                return desktop::ipc::communityTemplate(socket, id, deadline);
              }
          );
        },
        [this](community::TemplateReview result) {
          m_review = std::move(result);
          m_reload =
              m_editing
              && !m_review.reloadApproval.empty()
              && std::ranges::contains(
                  std::get<StringList>(m_page.model.get("theme.templates.reload_approvals")), m_review.reloadApproval
              );
          m_page.dialogs.rebuild();
        }
    );
    m_page.dialogs.open([this] { return reviewDialog(); });
  }

  Dialog TemplatePicker::reviewDialog() {
    Dialog dialog{
        .title = i18n::tr("settings.templates.review"),
        .width = kFormWidth,
        .height = kFormHeight,
        .content =
            FormContent{
                .fill =
                    [this](ScrollView& body) {
                      // Each review starts with its own trust notice, not the previous template's scroll position.
                      body.requestScrollToOffset(0);
                      fillReview(*body.content());
                    }
            },
        .onClose = [this] { m_request.reset(); },
    };
    if (!m_editing) {
      dialog.back = [this] {
        m_request.reset();
        m_page.dialogs.open([this] { return catalogDialog(); });
      };
    }
    return dialog;
  }

  void TemplatePicker::fillReview(Flex& body) {
    if (m_review.state != State::Ready) {
      body.addChild(infoBox(status(m_review.state, true)));
      if (m_review.state == State::Failed) {
        body.addChild(
            button(i18n::tr("settings.window.retry"), "refresh", [this] { review(m_id); }, ButtonVariant::Outline)
        );
      }
      return;
    }
    body.addChild(text(m_review.name, Style::fontSizeTitle, ColorRole::OnSurface, FontWeight::SemiBold, 0));
    body.addChild(infoBox(i18n::tr("settings.templates.trust")));
    for (const auto& entry : m_review.entries) {
      addEntry(body, entry, m_page.model);
    }
    auto files = card(Style::spaceXs, 0);
    files->addChild(optionItem(
        i18n::tr("settings.templates.setup"), {}, [this] { openFile("README.md"); }, {}, icon("external-link")
    ));
    for (const auto& file : m_review.files) {
      if (file != "README.md" && !file.ends_with(".png") && !file.ends_with(".jpg")) {
        files->addChild(optionItem(file, {}, [this, file] { openFile(file); }, {}, icon("external-link")));
      }
    }
    body.addChild(std::move(files));
    if (!m_review.reloadApproval.empty()) {
      auto reload = row();
      auto label = text(
          i18n::tr("settings.templates.allow-reload"), Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium, 0
      );
      label->setFlexGrow(1);
      reload->addChild(std::move(label));
      reload->addChild(ui::toggle({.checkedImmediate = m_reload, .onChange = [this](bool value) {
                                     m_reload = value;
                                   }}));
      body.addChild(std::move(reload));
    }
    auto actions = row();
    actions->addChild(ui::spacer());
    actions->addChild(button(
        i18n::tr(m_editing ? "common.apply" : "common.add"), m_editing ? "check" : "plus",
        [this] { apply(m_id, true); }, ButtonVariant::Primary
    ));
    body.addChild(std::move(actions));
  }

  void TemplatePicker::apply(const std::string& id, bool selected) {
    if ((selected && m_review.state != State::Ready)
        || !m_page.config.canEditDesktop()
        || !m_page.model.isVisible(*m_field)
        || !m_page.model.isEnabled(*m_field)) {
      return;
    }
    const std::string_view approval =
        selected && m_reload ? std::string_view(m_review.reloadApproval) : std::string_view{};
    if (!m_page.model.setCommunityTemplate(id, selected, approval)) {
      m_page.toast.show(i18n::tr("settings.controls.unavailable"), Notice::Warning);
      return;
    }
    if (selected) {
      m_page.dialogs.close();
    }
    m_page.config.commit(*m_field);
    m_page.refreshActions();
  }

  void TemplatePicker::openFile(std::string_view file) {
    auto uri = "https://github.com/noctalia-dev/pollen-templates/blob/main/" + StringUtils::urlEncode(m_id);
    for (auto part : StringUtils::split(file, '/')) {
      uri += "/" + StringUtils::urlEncode(part);
    }
    m_link.start(
        [uri = std::move(uri)](GCancellable*) {
          g_autoptr(GError) error = nullptr;
          if (!g_app_info_launch_default_for_uri(uri.c_str(), nullptr, &error)) {
            logWarn("Could not open template source: {}", error->message);
            return false;
          }
          return true;
        },
        [this](bool launched) {
          if (!launched) {
            m_page.toast.show(i18n::tr("settings.templates.link-failed"), Notice::Error);
          }
        }
    );
  }
} // namespace pollen
