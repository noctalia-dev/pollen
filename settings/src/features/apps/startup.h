#pragma once

#include "features/apps/associations.h"

namespace pollen::startup {
  struct Command {
    std::optional<std::size_t> index;
    std::string text;
    bool valid() const;
  };

  struct Choice {
    apps::Application app;
    std::string command;
  };

  struct Picker {
    static constexpr std::size_t batchSize = 32;
    std::size_t limit = batchSize;
    std::vector<Choice> choices;
    explicit Picker(const StringList& exclude = {});
    std::vector<const Choice*> matches(std::string_view query) const;
    const apps::Application* application(std::string_view command) const;
  };
} // namespace pollen::startup
