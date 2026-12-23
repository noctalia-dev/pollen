#pragma once

#include "app/notice.h"
#include "features/users/accounts.h"
#include "platform/service_job.h"

#include <array>
#include <functional>

class Box;
class Flex;
class Input;
class Node;
class Renderer;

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
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void(bool)> refresh;
    std::function<void(UserEditor, std::string)> open;
    std::function<void()> close;
    std::function<void(std::function<void(const std::string&)>)> choosePicture;
    std::function<bool(const std::string&)> setOverride;
    std::function<void(const std::string&)> invalidatePicture;
  };

  class UsersPage {
  public:
    explicit UsersPage(UsersHost host);
    ~UsersPage();
    void refresh();
    users::Profile profile() const;
    std::unique_ptr<Box> avatar(Renderer& renderer, const users::Profile& person, float size);
    Flex& addList(Flex& content, Renderer& renderer);
    static std::string title(const UserEditor& editor);
    void buildEditor(Flex& content, UserEditor& editor);
    void buildFooter(Flex& footer, const UserEditor& editor);
    void preservePasswords();
    void discard();

  private:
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
