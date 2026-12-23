#include "theme/community_template_cache.h"

#include "core/log.h"

#include <cstdlib>
#include <glib.h>
#include <optional>
#include <system_error>
#include <utility>

namespace pollen::desktop::theme {
  namespace {
    namespace fs = std::filesystem;
    constexpr Logger kLog("community-templates");

    bool directory(const fs::path& path) {
      std::error_code ec;
      return fs::is_directory(fs::symlink_status(path, ec));
    }

    std::optional<std::string> readFile(const fs::path& root, const fs::path& name) {
      std::error_code ec;
      const auto path = root / name;
      if (!fs::is_regular_file(fs::symlink_status(path, ec)) || fs::canonical(path, ec) != path || ec) {
        return {};
      }
      gchar* bytes = nullptr;
      gsize size = 0;
      if (!g_file_get_contents(path.c_str(), &bytes, &size, nullptr)) {
        return {};
      }
      std::string result(bytes, size);
      g_free(bytes);
      return result;
    }

    bool writeFile(const fs::path& path, std::string_view body, bool executable = false) {
      std::error_code ec;
      fs::create_directories(path.parent_path(), ec);
      return !ec
          && g_file_set_contents_full(
              path.c_str(), body.data(), static_cast<gssize>(body.size()), G_FILE_SET_CONTENTS_NONE,
              executable ? 0700 : 0600, nullptr
          );
    }

    bool supported(const CommunityApp& app, std::string_view manifest) {
      const auto review = reviewCommunityTemplate(app, manifest);
      return review.state == ipc::community::State::Ready && review.unsupported.empty();
    }

    void discard(const fs::path& path) {
      std::error_code ec;
      fs::remove_all(path, ec);
      if (ec) {
        kLog.warn("cannot remove {}: {}", path.string(), ec.message());
      }
    }
  } // namespace

  bool matchesCommunityFile(const CommunityFile& file, std::string_view body) {
    auto* digest =
        g_compute_checksum_for_data(G_CHECKSUM_MD5, reinterpret_cast<const guchar*>(body.data()), body.size());
    const bool match = digest && file.md5 == digest;
    g_free(digest);
    return match;
  }

  CommunityTemplateCache::CommunityTemplateCache(const fs::path& root) {
    if (!root.is_absolute()) {
      return;
    }
    std::error_code ec;
    const auto status = fs::symlink_status(root, ec);
    if (!fs::is_directory(status) && status.type() != fs::file_type::not_found) {
      return;
    }
    m_root = fs::weakly_canonical(root, ec);
    if (ec || !fs::exists(status)) {
      return;
    }
    for (fs::directory_iterator it(m_root, ec), end; it != end; it.increment(ec)) {
      if (safeTemplateId(it->path().filename().string()) && directory(it->path())) {
        load(it->path());
      }
    }
    if (ec) {
      kLog.warn("cannot read community templates: {}", ec.message());
    }
  }

  void CommunityTemplateCache::load(const fs::path& dir) {
    const auto name = readFile(dir, "current");
    if (!name || !name->starts_with("bundle-") || !safeTemplateId(*name)) {
      return;
    }
    const auto bundle = dir / *name;
    const auto inventory = readFile(bundle, "inventory.json");
    if (!inventory) {
      return;
    }
    auto apps = parseCommunityTemplates(*inventory);
    const auto id = dir.filename().string();
    if (apps.size() != 1 || apps.front().id != id) {
      return;
    }
    const auto payload = bundle / "files";
    for (const auto& file : apps.front().files) {
      const auto data = readFile(payload, file.name);
      if (!data
          || !matchesCommunityFile(file, *data)
          || (file.name == "template.toml" && !supported(apps.front(), *data))) {
        kLog.warn("ignoring invalid community template {}/{}", id, file.name);
        return;
      }
    }
    m_bundles.emplace(id, Bundle{std::move(apps.front()), payload / "template.toml"});
    // Queued renders keep their own paths, so only reap old copies on the next startup.
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; it != end; it.increment(ec)) {
      const auto& path = it->path();
      if (path != bundle
          && path.filename().string().starts_with("bundle-")
          && directory(path)
          && fs::is_regular_file(path / "inventory.json", ec)) {
        discard(path);
      }
    }
    if (ec) {
      kLog.warn("cannot clean up {}: {}", dir.string(), ec.message());
    }
  }

  fs::path CommunityTemplateCache::manifest(std::string_view id) const {
    const auto it = m_bundles.find(id);
    return it == m_bundles.end() ? fs::path{} : it->second.manifest;
  }

  bool CommunityTemplateCache::current(const CommunityApp& app) const {
    const auto it = m_bundles.find(app.id);
    return it != m_bundles.end() && it->second.app == app;
  }

  bool CommunityTemplateCache::install(const CommunityApp& app, const std::map<std::string, std::string>& files) {
    if (m_root.empty() || !safeTemplateId(app.id)) {
      return false;
    }
    const auto dir = m_root / app.id;
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec || !directory(m_root) || !directory(dir)) {
      return false;
    }
    auto pattern = (dir / "bundle-XXXXXX").string();
    if (!::mkdtemp(pattern.data())) {
      return false;
    }
    const fs::path bundle(pattern);
    const auto payload = bundle / "files";
    for (const auto& file : app.files) {
      const auto it = files.find(file.name);
      if (it == files.end()
          || !matchesCommunityFile(file, it->second)
          || (file.name == "template.toml" && !supported(app, it->second))
          || !writeFile(payload / file.name, it->second, file.executable)) {
        discard(bundle);
        return false;
      }
    }
    const auto name = bundle.filename().string();
    if (!writeFile(bundle / "inventory.json", communityInventory(app))
        || !g_file_set_contents_full(
            (dir / "current").c_str(), name.c_str(), -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, nullptr
        )) {
      discard(bundle);
      return false;
    }
    m_bundles.insert_or_assign(app.id, Bundle{app, payload / "template.toml"});
    return true;
  }
} // namespace pollen::desktop::theme
