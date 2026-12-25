#include "shell/clipboard/clipboard_files.h"

#include "net/url_open.h"

#include <algorithm>
#include <glib.h>
#include <set>
#include <utility>

std::optional<std::string> ClipboardFiles::encode(std::string_view mime) const {
  if (paths.empty() || paths.size() > maxFiles) {
    return std::nullopt;
  }
  if (mime == kdeCut) {
    return cut ? "1" : "0";
  }
  if (mime != uriList && mime != gnome) {
    return std::nullopt;
  }
  std::string bytes;
  if (mime == gnome) {
    bytes = cut ? "cut" : "copy";
  }
  for (const auto& path : paths) {
    auto uri = net::fileUri(path);
    if (!uri) {
      return std::nullopt;
    }
    if (mime == gnome) {
      bytes += '\n';
    }
    bytes += *uri;
    if (mime == uriList) {
      bytes += "\r\n";
    }
    if (bytes.size() > maxBytes) {
      return std::nullopt;
    }
  }
  return bytes;
}

std::string ClipboardFiles::preferred(const std::vector<std::string>& offered) {
  if (std::ranges::contains(offered, gnome)) {
    return gnome;
  }
  if (!std::ranges::contains(offered, uriList)) {
    return {};
  }
  return std::ranges::contains(offered, kdeCut) ? kdeCut : uriList;
}

std::optional<ClipboardFiles> ClipboardFiles::parse(std::string_view mime, std::string_view bytes, bool kdeMove) {
  if ((mime != gnome && mime != uriList)
      || bytes.empty()
      || bytes.size() > maxBytes
      || !g_utf8_validate(bytes.data(), static_cast<gssize>(bytes.size()), nullptr)) {
    return std::nullopt;
  }
  ClipboardFiles files{.cut = kdeMove};
  bool header = mime == gnome;
  std::set<std::filesystem::path> seen;
  while (!bytes.empty()) {
    const auto end = bytes.find('\n');
    auto line = bytes.substr(0, end);
    bytes.remove_prefix(end == std::string_view::npos ? bytes.size() : end + 1);
    if (line.ends_with('\r')) {
      line.remove_suffix(1);
    }
    if (header) {
      if (line != "copy" && line != "cut") {
        return std::nullopt;
      }
      files.cut = line == "cut";
      header = false;
      continue;
    }
    if (line.empty() || (mime == uriList && line.starts_with('#'))) {
      continue;
    }
    // Reject the whole offer if any item is remote or malformed. Never move a subset of a cut selection.
    if (line.find_first_of("?#\r\t") != std::string_view::npos) {
      return std::nullopt;
    }
    g_autofree char* host = nullptr;
    g_autofree char* filename = g_filename_from_uri(std::string(line).c_str(), &host, nullptr);
    if (!filename || (host && *host && g_ascii_strcasecmp(host, "localhost") != 0)) {
      return std::nullopt;
    }
    std::filesystem::path path(filename);
    if (!path.has_filename()) {
      path = path.parent_path();
    }
    if (!path.is_absolute()
        || !path.has_filename()
        || path.filename() == "."
        || path.filename() == ".."
        || std::ranges::find(path, "..") != path.end()
        || files.paths.size() >= maxFiles) {
      return std::nullopt;
    }
    path = path.lexically_normal();
    if (seen.insert(path).second) {
      files.paths.push_back(std::move(path));
    }
  }
  if (files.paths.empty()) {
    return std::nullopt;
  }
  return files;
}
