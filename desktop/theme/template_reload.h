#pragma once

#include "config/toml.h"
#include "config/types/template_reload.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace pollen::desktop::theme {

  inline void writeTemplateReload(toml::table& entry, const std::optional<TemplateReload>& reload) {
    if (!reload) {
      return;
    }
    toml::table table;
    if (!reload->process.empty()) {
      table.insert("process", reload->process);
    }
    if (!reload->signal.empty()) {
      table.insert("signal", reload->signal);
    } else {
      toml::array args;
      for (const auto& arg : reload->command) {
        args.push_back(arg);
      }
      table.insert("command", std::move(args));
    }
    entry.insert_or_assign("reload", std::move(table));
  }

  inline std::optional<TemplateReload> parseTemplateReload(const toml::node& node) {
    const auto* table = node.as_table();
    if (!table || table->size() != (table->contains("process") ? 2U : 1U)) {
      return std::nullopt;
    }
    const auto validName = [](std::string_view name) {
      return !name.empty()
          && name != "."
          && name != ".."
          && name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._+-")
          == std::string_view::npos;
    };
    TemplateReload reload;
    if (const auto* process = table->get("process")) {
      reload.process = process->value_or(std::string{});
      if (!validName(reload.process)) {
        return std::nullopt;
      }
    }
    if (const auto* signal = table->get("signal")) {
      reload.signal = signal->value_or(std::string{});
      if (reload.process.empty() || !reload.signalNumber()) {
        return std::nullopt;
      }
    } else {
      const auto* command = table->get_as<toml::array>("command");
      if (!command || command->empty()) {
        return std::nullopt;
      }
      reload.command.reserve(command->size());
      for (const auto& arg : *command) {
        const auto* text = arg.as_string();
        if (!text || text->get().find_first_of("\0\r\n", 0, 3) != std::string::npos) {
          return std::nullopt;
        }
        reload.command.push_back(text->get());
      }
      if (!validName(reload.command.front())) {
        return std::nullopt;
      }
    }
    return reload;
  }

} // namespace pollen::desktop::theme
