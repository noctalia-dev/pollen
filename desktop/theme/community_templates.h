#pragma once

#include "pollen-desktop-ipc/community_templates.h"

#include <string>
#include <string_view>
#include <vector>

namespace pollen::desktop::theme {
  inline constexpr std::string_view kCommunityTemplatesUrl = "https://api.pollendesktop.com/templates";

  struct CommunityFile {
    std::string name;
    std::string md5;
    bool executable = false;
    bool operator==(const CommunityFile&) const = default;
  };

  struct CommunityApp {
    std::string id;
    std::string category;
    std::vector<CommunityFile> files;
    bool operator==(const CommunityApp&) const = default;
  };

  bool safeTemplateId(std::string_view id);
  std::vector<CommunityApp> parseCommunityTemplates(std::string_view json);
  std::string communityInventory(const CommunityApp& app);
  std::string communityFileUrl(std::string_view id, std::string_view name);
  ipc::community::TemplateReview reviewCommunityTemplate(const CommunityApp& app, std::string_view toml);
} // namespace pollen::desktop::theme
