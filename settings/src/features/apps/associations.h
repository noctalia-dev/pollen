#pragma once

#include "catalog/catalog.h"

#include <expected>

namespace pollen::apps {
  struct Application {
    std::string id, name, icon;
  };

  struct DifferentDefaults {};
  struct DesktopUnavailable {};
  struct Automatic {};
  using Current = std::variant<std::monostate, DifferentDefaults, DesktopUnavailable, Automatic, Application>;
  enum class Error { Unavailable, WriteFailed, NotApplied };

  struct Type {
    std::string id, description;
  };

  struct TypePicker {
    static constexpr std::size_t batchSize = 32;
    std::size_t limit = batchSize;
    std::vector<Type> types;
    TypePicker();
    std::vector<const Type*> matches(std::string_view query) const;
  };

  struct Selection {
    std::string key, title;
    Association target;
    Current previous;
    std::vector<Application> choices;
    std::string candidate;
    Selection(std::string fieldKey, std::string heading, Association handler);
    void refresh();
  };

  std::string displayName(const Current& value);
  Current current(const Association& target);
  std::vector<Application> candidates(const Association& target);
  [[nodiscard]] std::expected<void, Error> setDefault(const Association& target, std::string_view id);
} // namespace pollen::apps
