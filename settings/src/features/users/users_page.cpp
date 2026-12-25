#include "features/users/users_page.h"

#include "render/core/renderer.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>

namespace pollen {
  using namespace parts;
  using namespace users;
  namespace {
    std::string message(Error error) {
      switch (error) {
      case Error::Denied:
        return i18n::tr("settings.users.denied");
      case Error::Changed:
        return i18n::tr("settings.users.changed");
      case Error::Protected:
        return i18n::tr("settings.users.protected");
      case Error::Login:
        return i18n::tr("settings.users.invalid-login");
      case Error::Name:
        return i18n::tr("settings.users.invalid-name");
      case Error::Password:
        return i18n::tr("settings.users.invalid-password");
      case Error::Picture:
        return i18n::tr("settings.users.invalid-picture");
      case Error::Incomplete:
        return i18n::tr("settings.users.incomplete");
      case Error::Exists:
        return i18n::tr("settings.users.exists");
      case Error::Unavailable:
        return i18n::tr("settings.users.unavailable");
      case Error::Failed:
        return i18n::tr("settings.users.failed");
      }
      return {};
    }

    std::string initials(const std::string& name) {
      std::string letters;
      for (const auto& word : StringUtils::splitWhitespace(name)) {
        const auto first = g_utf8_get_char(word.c_str());
        if (!g_unichar_isalnum(first)) {
          continue;
        }
        letters += StringUtils::utf32ToUtf8(g_unichar_toupper(first));
        if (g_utf8_strlen(letters.c_str(), -1) == 2) {
          break;
        }
      }
      return letters.empty() ? "P" : letters;
    }

    const User* currentUser(const List& list) {
      const auto it = std::ranges::find_if(list, &User::current);
      return it != list.end() ? &*it : nullptr;
    }

    std::string passwordTitle(const User& user) {
      return i18n::tr(user.locked ? "settings.users.unlock" : "settings.users.password");
    }

    void roleField(Flex& group, Role& role) {
      auto field = fieldRow(i18n::tr("settings.users.admin"), i18n::tr("settings.users.admin-hint"));
      field->addChild(
          ui::toggle({
              .checkedImmediate = role == Role::Administrator,
              .onChange = [&role](bool admin) { role = admin ? Role::Administrator : Role::Standard; },
          })
      );
      group.addChild(std::move(field));
    }

  } // namespace

  UsersPage::UsersPage(UsersHost host) : m_host(std::move(host)), m_profile(readProfile()) {}
  UsersPage::~UsersPage() = default;

  Profile UsersPage::profile() const {
    auto result = m_profile;
    if (auto file = selected(m_host.model, "shell.avatar_path"); !file.empty()) {
      result.picture = std::move(file);
    }
    return result;
  }

  std::unique_ptr<Box> UsersPage::avatar(Renderer& renderer, const Profile& person, float size) {
    const auto radius = enabled(m_host.model, "shell.circular_avatar") ? size / 2 : size * .2F;
    auto frame = ui::box({
        .fill = colorSpecFromRole(ColorRole::PrimaryContainer),
        .border = colorSpecFromRole(ColorRole::Primary),
        .radius = radius,
        .width = size,
        .height = size,
    });
    const auto letters = initials(person.name);
    const TextFont font{.size = size * .35F, .weight = FontWeight::SemiBold};
    const auto metrics = renderer.measureText(letters, font);
    auto name = text(letters, font.size, ColorRole::Primary, font.weight);
    name->setBaselineMode(LabelBaselineMode::InkCentered);
    name->measure(renderer);
    const float x = (size - metrics.inkLeft - metrics.inkRight) * .5F;
    const float y = (size - name->height()) * .5F;
    auto* fallback = place(*frame, std::move(name), x, y);
    if (!person.picture.empty()) {
      auto image = ui::image({.fit = ImageFit::Cover, .radius = radius, .width = size, .height = size});
      image->setAsyncReadyCallback([fallback, ptr = image.get()] {
        fallback->setVisible(ptr->loadState() != ImageLoadState::Ready);
      });
      const auto loaded = image->setSourceFile(
          renderer, person.picture,
          {.targetSize = static_cast<int>(size), .centerSquareCrop = true, .symbolicColor = std::nullopt}
      );
      fallback->setVisible(!loaded);
      frame->addChild(std::move(image));
    }
    return frame;
  }

  void UsersPage::refresh() {
    if (!m_job.pending()) {
      start(std::nullopt);
    }
  }

  bool UsersPage::canClose() {
    if (m_saving) {
      m_host.feedback(i18n::tr("settings.users.saving"), Notice::Info);
    }
    return !m_saving;
  }

  void UsersPage::start(std::optional<Request> request) {
    if (m_saving) {
      return;
    }
    m_saving = request.has_value();
    std::optional<User> picture;
    if (request) {
      if (auto* edit = std::get_if<Edit>(&*request); edit && std::holds_alternative<Picture>(edit->change)) {
        picture = edit->target;
      }
    }
    const auto previous = selected(m_host.model, "shell.avatar_path");
    m_job.start(
        [request = std::move(request)](GCancellable* cancel) mutable {
          std::expected<void, Error> saved;
          if (request) {
            saved = users::apply(std::move(*request), cancel);
            request.reset();
          }
          return std::pair{listUsers(cancel), saved};
        },
        [this, picture, previous](auto result) {
          auto& [list, saved] = result;
          const bool writing = std::exchange(m_saving, false);
          if (!writing && m_list == list) {
            return;
          }
          const auto before = m_profile;
          if (const auto* self = list ? currentUser(*list) : nullptr) {
            m_profile = self->profile;
          }
          m_list = std::move(list);
          bool overrideFailed = false;
          if (saved && picture) {
            // AccountsService replaces the contents of a stable IconFile path.
            m_host.invalidatePicture(picture->profile.picture);
            if (picture->current() && !previous.empty() && previous == selected(m_host.model, "shell.avatar_path")) {
              overrideFailed = !m_host.setOverride({});
            }
          }
          if (!saved) {
            m_host.feedback(message(saved.error()), Notice::Error);
          } else if (overrideFailed) {
            m_host.feedback(i18n::tr("settings.users.override-failed"), Notice::Warning);
          } else if (writing) {
            m_host.feedback(i18n::tr("settings.users.saved"), Notice::Success);
          }
          m_host.refresh(before != m_profile || (picture && picture->current()));
        }
    );
    if (m_saving) {
      m_host.refresh(false);
    }
  }

  void UsersPage::account(Flex& group, Renderer& renderer, const User& user) {
    const auto self = user.current();
    const auto expanded = self || m_expanded == user.id;
    auto identity = row(Style::spaceMd);
    identity->setPadding(Style::spaceMd);
    const auto person = self ? profile() : user.profile;
    identity->addChild(avatar(renderer, person, self ? 58 : 40));
    auto status = user.login
        + "  ·  "
        + i18n::tr(user.role == Role::Administrator ? "settings.users.admin" : "settings.users.standard");
    if (user.locked) {
      status += "  ·  " + i18n::tr("settings.users.locked");
    }
    identity->addChild(copyBlock(person.name, status));
    if (!self) {
      identity->addChild(button(
          i18n::tr(expanded ? "common.close" : "settings.users.manage"), expanded ? "chevron-up" : "chevron-down",
          [this, id = user.id] {
            if (m_expanded == id) {
              m_expanded.reset();
            } else {
              m_expanded = id;
            }
            m_host.refresh(false);
          },
          ButtonVariant::Ghost
      ));
    }
    group.addChild(std::move(identity));
    if (!expanded || m_saving) {
      return;
    }
    auto actions = ui::row(
        {.align = FlexAlign::Center, .wrap = true, .gap = Style::spaceSm, .padding = Style::spaceMd, .fillWidth = true}
    );
    actions->addChild(button(
        i18n::tr("settings.users.rename"), "pencil",
        [this, user] { open(EditUser{user, Rename{user.profile.name}}, "settings.users.name"); }, ButtonVariant::Outline
    ));
    actions->addChild(button(
        i18n::tr("settings.users.picture"), "photo",
        [this, user] {
          m_host.choosePicture([this, user](const std::string& file) { start(Edit{user, Picture{file}}); });
        },
        ButtonVariant::Outline
    ));
    actions->addChild(button(
        passwordTitle(user), "key",
        [this, user] { open(EditUser{user, ChangePassword{}}, "settings.users.new-password"); }, ButtonVariant::Outline
    ));
    const auto protectedUser = protectedAdmin(**m_list, user);
    if (!protectedUser) {
      actions->addChild(button(
          i18n::tr("settings.users.role"), "shield", [this, user] { open(EditUser{user, user.role}); },
          ButtonVariant::Outline
      ));
      if (!self) {
        actions->addChild(button(
            i18n::tr("settings.users.remove"), "trash", [this, user] { open(EditUser{user, Remove{}}); },
            ButtonVariant::Ghost
        ));
      }
    }
    group.addChild(std::move(actions));
    if (protectedUser) {
      group.addChild(infoBox(message(Error::Protected)));
    }
  }

  std::unique_ptr<ui::ActionItem> UsersPage::accountTile(Renderer& renderer, bool chosen, std::function<void()> open) {
    auto tile = ui::row({
        .align = FlexAlign::Center,
        .gap = Style::spaceMd,
        .padding = Style::spaceSm,
        .styleRadius = Style::radiusMd,
    });
    const auto person = profile();
    tile->addChild(avatar(renderer, person, Style::controlHeight));
    auto copy = column(Style::spaceXs);
    copy->setFlexGrow(1);
    auto name = text(person.name, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold);
    name->setEllipsize(TextEllipsize::End);
    auto edit = text(i18n::tr("settings.users.manage-accounts"), Style::fontSizeCaption);
    edit->setEllipsize(TextEllipsize::End);
    auto chevron = icon("chevron-right", Style::fontSizeBody);
    ActionOverlayOptions options{
        .chosen = chosen,
        .style = {.restFill = colorSpecFromRole(ColorRole::Surface)},
        .parts = {{name.get()}, {edit.get(), ColorRole::OnSurfaceVariant}, {chevron.get(), ColorRole::OnSurfaceVariant}}
    };
    copy->addChild(std::move(name));
    copy->addChild(std::move(edit));
    tile->addChild(std::move(copy));
    tile->addChild(std::move(chevron));
    return ui::actionItem(std::move(tile), std::move(open), std::move(options));
  }

  Flex& UsersPage::addList(Flex& content, Renderer& renderer) {
    if (!m_list) {
      refresh();
    }
    auto& own = optionGroup(content, i18n::tr("settings.users.yours"));
    const auto* list = m_list && *m_list ? &**m_list : nullptr;
    if (const auto* self = list ? currentUser(*list) : nullptr) {
      account(own, renderer, *self);
    } else {
      auto identity = row(Style::spaceMd);
      identity->setPadding(Style::spaceMd);
      auto person = profile();
      identity->addChild(avatar(renderer, person, 58));
      identity->addChild(
          copyBlock(person.name, i18n::tr(!m_list ? "settings.users.loading" : "settings.users.desktop-only"))
      );
      if (m_list && !m_saving) {
        identity->addChild(button(
            i18n::tr("settings.users.picture"), "photo",
            [this] {
              m_host.choosePicture([this](const std::string& file) {
                if (!m_host.setOverride(file)) {
                  m_host.feedback(i18n::tr("settings.controls.unavailable"), Notice::Error);
                }
              });
            },
            ButtonVariant::Outline
        ));
      }
      own.addChild(std::move(identity));
    }
    if (!list) {
      if (m_list) {
        content.addChild(infoBox(message(m_list->error())));
      }
      return own;
    }
    if (m_saving) {
      content.addChild(infoBox(i18n::tr("settings.users.saving")));
    }
    auto& others = optionGroup(content, i18n::tr("settings.users.others"));
    for (const auto& user : *list) {
      if (!user.current()) {
        account(others, renderer, user);
      }
    }
    auto add = row();
    add->setPadding(Style::spaceMd);
    auto control = addButton(i18n::tr("settings.users.add"), [this] { open(AddUser{}, "settings.users.name"); });
    control->setEnabled(!m_saving);
    add->addChild(std::move(control));
    others.addChild(std::move(add));
    return own;
  }

  namespace {
    std::string title(const UserEditor& editor) {
      const auto* edit = std::get_if<EditUser>(&editor);
      if (!edit) {
        return i18n::tr("settings.users.add");
      }
      if (std::holds_alternative<Remove>(edit->action)) {
        return i18n::tr("settings.users.remove");
      }
      if (std::holds_alternative<ChangePassword>(edit->action)) {
        return passwordTitle(edit->user);
      }
      return i18n::tr(std::holds_alternative<Role>(edit->action) ? "settings.users.role" : "settings.users.rename");
    }
  } // namespace

  void UsersPage::open(UserEditor editor, std::string focus) {
    const auto draft = std::make_shared<UserEditor>(std::move(editor));
    m_host.dialogs.open(
        [this, draft] {
          return Dialog{
              .glyph = "user-circle",
              .title = title(*draft),
              .width = kFormWidth,
              .height = kFormHeight,
              .content =
                  DraftContent{
                      .fill =
                          [this, draft](ScrollView& body, Flex& footer) {
                            buildEditor(*body.content(), *draft);
                            buildFooter(footer, *draft);
                          },
                  },
              .beforeRebuild = [this] { preservePasswords(); },
              .onClose = [this] { discard(); },
          };
        },
        std::move(focus)
    );
  }

  void UsersPage::buildEditor(Flex& content, UserEditor& editor) {
    auto* edit = std::get_if<EditUser>(&editor);
    const auto hint = edit ? edit->user.profile.name + "  ·  " + edit->user.login : std::string{};
    auto& group = optionGroup(content, {}, hint);
    if (edit) {
      if (auto* rename = std::get_if<Rename>(&edit->action)) {
        textField(group, "settings.users.name", rename->name, 265);
        return;
      }
      if (auto* role = std::get_if<Role>(&edit->action)) {
        roleField(group, *role);
        return;
      }
      if (std::holds_alternative<Remove>(edit->action)) {
        group.addChild(infoBox(i18n::tr("settings.users.confirm-remove", "login", edit->user.login)));
        return;
      }
      if (edit->user.locked) {
        group.addChild(infoBox(i18n::tr("settings.users.unlock-hint")));
      }
    } else {
      auto& add = std::get<AddUser>(editor);
      textField(group, "settings.users.name", add.name, 265);
      textField(group, "settings.users.login", add.login, 265, i18n::tr("settings.users.login-hint"));
      roleField(group, add.role);
    }
    for (std::size_t i = 0; i < m_passwords.size(); ++i) {
      const auto* key = i == 0 ? "settings.users.new-password" : "settings.users.confirm-password";
      auto field = fieldRow(i18n::tr(key));
      if (m_detached[i]) {
        field->addChild(std::move(m_detached[i]));
      } else {
        auto input = ui::input({.passwordMode = true, .width = 265, .height = Style::controlHeight});
        m_passwords[i] = input.get();
        input->inputArea()->setTabFocusKey(key);
        field->addChild(std::move(input));
      }
      group.addChild(std::move(field));
    }
    content.addChild(infoBox(i18n::tr("settings.users.authorization")));
  }

  void UsersPage::buildFooter(Flex& footer, const UserEditor& editor) {
    const auto* edit = std::get_if<EditUser>(&editor);
    const auto removing = edit && std::holds_alternative<Remove>(edit->action);
    footer.addChild(ui::spacer());
    footer.addChild(button(i18n::tr("common.cancel"), "", [this] { m_host.dialogs.close(); }, ButtonVariant::Outline));
    footer.addChild(button(
        !edit || removing || std::holds_alternative<ChangePassword>(edit->action) ? title(editor)
                                                                                  : i18n::tr("common.apply"),
        removing ? "trash" : "check", [this, &editor] { submit(editor); },
        removing ? ButtonVariant::Destructive : ButtonVariant::Primary
    ));
  }

  void UsersPage::submit(const UserEditor& editor) {
    if (m_passwords.front() && m_passwords[0]->value() != m_passwords[1]->value()) {
      m_host.feedback(i18n::tr("settings.users.mismatch"), Notice::Error);
      return;
    }
    auto makeRequest = [&] -> Request {
      if (const auto* add = std::get_if<AddUser>(&editor)) {
        return Create{add->login, add->name, add->role, Password(m_passwords[0]->value())};
      }
      const auto& edit = std::get<EditUser>(editor);
      return std::visit(
          [&](const auto& action) -> Edit {
            if constexpr (std::is_same_v<std::decay_t<decltype(action)>, ChangePassword>) {
              return {edit.user, Password(m_passwords[0]->value())};
            } else {
              return {edit.user, action};
            }
          },
          edit.action
      );
    };
    auto request = makeRequest();
    if (const auto error = validate(request)) {
      m_host.feedback(message(*error), Notice::Error);
      return;
    }
    m_host.dialogs.close();
    start(std::move(request));
  }

  void UsersPage::preservePasswords() {
    for (std::size_t i = 0; i < m_passwords.size(); ++i) {
      if (auto* input = m_passwords[i]; input && input->parent()) {
        m_detached[i] = input->parent()->removeChild(input);
      }
    }
  }

  void UsersPage::discard() {
    for (auto*& input : m_passwords) {
      if (input) {
        input->setValue({});
        input = nullptr;
      }
    }
    m_detached = {};
  }
} // namespace pollen
