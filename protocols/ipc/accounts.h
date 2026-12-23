#pragma once

namespace pollen::accounts {
  inline constexpr auto service = "org.freedesktop.Accounts";
  inline constexpr auto path = "/org/freedesktop/Accounts";
  inline constexpr auto userInterface = "org.freedesktop.Accounts.User";
  inline constexpr auto findUser = "FindUserById";
  inline constexpr auto uid = "Uid";
  inline constexpr auto iconFile = "IconFile";
  inline constexpr auto setIcon = "SetIconFile";
} // namespace pollen::accounts
