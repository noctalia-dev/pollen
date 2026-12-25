#pragma once

#include "app/notice.h"
#include "dialogs/dialogs.h"
#include "features/users/accounts.h"
#include "platform/service_job.h"

#include <array>
#include <functional>

class Box;
class Flex;
class Input;
class Node;
class Renderer;

namespace ui {
  class ActionItem;
}

namespace pollen {
  class Model;

  struct AddUser {
    std::string login, name;
    users::Role role = users::Role::Standard;
  };
  struct ChangePassword {};
  struct EditUser {
    users::User user;
    std::variant<users::Rename, users::Role, users::Remove, ChangePassword> action;
  };
  using UserEditor = std::variant<AddUser, EditUser>;

  struct UsersHost {
    Model& model;
    Dialogs& dialogs;
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void(bool)> refresh;
    std::function<void(std::function<void(const std::string&)>)> choosePicture;
    std::function<bool(const std::string&)> setOverride;
    std::function<void(const std::string&)> invalidatePicture;
  };

  class UsersPage {
  public:
    explicit UsersPage(UsersHost host);
    ~UsersPage();
    void refresh();
    // False while an account is being changed. Creating a user and setting its password are separate steps, and
    // closing in between would leave the account locked.
    bool canClose();
    users::Profile profile() const;
    std::unique_ptr<Box> avatar(Renderer& renderer, const users::Profile& person, float size);
    // Shows who is signed in, for the sidebar.
    std::unique_ptr<ui::ActionItem> accountTile(Renderer& renderer, bool chosen, std::function<void()> open);
    Flex& addList(Flex& content, Renderer& renderer);

  private:
    void open(UserEditor editor, std::string focus = {});
    void buildEditor(Flex& content, UserEditor& editor);
    void buildFooter(Flex& footer, const UserEditor& editor);
    void preservePasswords();
    void discard();
    void start(std::optional<users::Request> request);
    void submit(const UserEditor& editor);
    void account(Flex& group, Renderer& renderer, const users::User& user);

    UsersHost m_host;
    users::Profile m_profile;
    std::optional<std::expected<users::List, users::Error>> m_list;
    std::optional<std::uint64_t> m_expanded;
    std::array<Input*, 2> m_passwords{};
    std::array<std::unique_ptr<Node>, 2> m_detached;
    bool m_saving = false;
    ServiceJob m_job;
  };
} // namespace pollen
