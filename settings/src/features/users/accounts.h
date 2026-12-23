#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using GCancellable = struct _GCancellable;

namespace pollen::users {
  enum class Role { Standard, Administrator };
  struct Profile {
    std::string name, picture;
    bool operator==(const Profile&) const = default;
  };
  struct User {
    std::uint64_t id;
    std::string path, login;
    Profile profile;
    Role role;
    bool locked;

    bool current() const;
    bool operator==(const User&) const = default;
  };
  using List = std::vector<User>;
  enum class Error {
    Unavailable,
    Denied,
    Changed,
    Protected,
    Login,
    Name,
    Password,
    Exists,
    Picture,
    Incomplete,
    Failed
  };

  // The worker owns the only copy outside the password inputs.
  class Password {
  public:
    explicit Password(std::string_view text);
    Password(Password&&) noexcept = default;
    ~Password();
    const char* data() const { return m_text.data(); }
    std::size_t size() const { return m_text.size() - 1; }

  private:
    std::vector<char> m_text;
  };

  struct Create {
    std::string login, name;
    Role role;
    Password password;
  };
  struct Rename {
    std::string name;
  };
  struct Picture {
    std::string file;
  };
  struct Remove {};
  struct Edit {
    User target;
    std::variant<Rename, Picture, Password, Role, Remove> change;
  };
  using Request = std::variant<Create, Edit>;

  Profile readProfile();
  bool protectedAdmin(const List& list, const User& target);
  std::optional<Error> validate(const Request& request);
  std::expected<List, Error> listUsers(GCancellable* cancel);
  std::expected<void, Error> apply(Request request, GCancellable* cancel);
} // namespace pollen::users
