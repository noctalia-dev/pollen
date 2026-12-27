#pragma once

#include "fs/location.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class PageContext;

// Selects files once the folder that holds them has loaded, opening that folder first when asked.
class RevealController {
public:
  explicit RevealController(PageContext& page) : m_page(page) {}

  // Selects `items` once the current folder finishes loading; optionally opens their Properties.
  void show(std::vector<luciole::Location> items, bool properties);
  // Selects `targets` once the current folder reloads.
  void onReload(std::vector<luciole::Location> targets);
  void showContaining(const luciole::Location& location);
  // Opens the folder holding `link`'s target and selects it, once a worker has read the link.
  void showLinkTarget(const luciole::Location& link);
  // The page took a new listing.
  void sync();

private:
  PageContext& m_page;
  std::vector<luciole::Location> m_targets;
  std::optional<std::uint64_t> m_scannedGeneration;
  bool m_properties = false;
  std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
};
