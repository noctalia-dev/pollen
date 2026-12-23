#pragma once

#include "theme/community_templates.h"

#include <filesystem>
#include <map>
#include <string>
#include <string_view>

namespace pollen::desktop::theme {
  bool matchesCommunityFile(const CommunityFile& file, std::string_view body);

  class CommunityTemplateCache {
  public:
    explicit CommunityTemplateCache(const std::filesystem::path& root);
    std::filesystem::path manifest(std::string_view id) const;
    bool current(const CommunityApp& app) const;
    // Publish once, after every file of this catalog entry has arrived.
    bool install(const CommunityApp& app, const std::map<std::string, std::string>& files);

  private:
    struct Bundle {
      CommunityApp app;
      std::filesystem::path manifest;
    };
    void load(const std::filesystem::path& dir);
    std::filesystem::path m_root;
    std::map<std::string, Bundle, std::less<>> m_bundles;
  };
} // namespace pollen::desktop::theme
