#pragma once

#include "config/toml.h"
#include "pollen-desktop-ipc/community_templates.h"

#include <string>
#include <string_view>
#include <vector>

namespace pollen::desktop::theme {
  struct CommunityFile {
    std::string name;
    std::string md5;
    bool operator==(const CommunityFile&) const = default;
  };

  struct CommunityApp {
    std::string id;
    std::string category;
    std::vector<CommunityFile> files;
    bool operator==(const CommunityApp&) const = default;
  };

  bool safeTemplateId(std::string_view id);
  bool prepareCommunityTemplate(toml::table& root, std::string_view id, const std::vector<std::string>& approvals);
  std::vector<CommunityApp> parseCommunityTemplates(std::string_view json);
  std::string communityInventory(const CommunityApp& app);
  std::string communityFileUrl(std::string_view id, std::string_view name);
  ipc::community::TemplateReview reviewCommunityTemplate(const CommunityApp& app, std::string_view manifest);
} // namespace pollen::desktop::theme
