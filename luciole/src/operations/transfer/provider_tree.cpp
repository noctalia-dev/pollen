#include "operations/transfer/provider_tree.h"

#include "fs/posix_fd.h"
#include "fs/transfer_types.h"
#include "operations/transfer/transfer_staging.h"

#include <algorithm>
#include <fcntl.h>
#include <optional>
#include <utility>

namespace {
  using namespace luciole;
  using namespace luciole::provider_tree;
  // AFC ordinary items may lack object IDs and etags. Require the revision facts
  // that the transfer's existing revalidation can actually compare.
  void requireAfcRevision(const Location& location, GFileInfo* value) {
    if (!location.uri().starts_with("afc:") || !transferLocationSupported(location) || readFileIdentity(value)) {
      return;
    }
    const auto* filesystem = infoString(value, G_FILE_ATTRIBUTE_ID_FILESYSTEM);
    const auto* etag = infoString(value, G_FILE_ATTRIBUTE_ETAG_VALUE);
    const bool directory = g_file_info_get_file_type(value) == G_FILE_TYPE_DIRECTORY && !readIsSymlink(value);
    if (!filesystem
        || !*filesystem
        || (!(etag && *etag)
            && !(
                infoUint64(value, G_FILE_ATTRIBUTE_TIME_MODIFIED)
                && (directory || infoUint64(value, G_FILE_ATTRIBUTE_STANDARD_SIZE))
            ))) {
      fail(FileErrorKind::Unsupported, "transfer.provider-item.unidentifiable");
    }
  }
  std::vector<std::string> children(const Location& location, const CancelToken& token) {
    std::vector<std::string> names;
    for (const auto& entry : listing(location, {}, token)) {
      names.emplace_back(g_file_info_get_name(entry.get()));
    }
    return names;
  }
} // namespace

void luciole::provider_tree::fail(GError* raw, const std::string& operation) {
  const GErrorPtr error(raw);
  auto value = error ? fileError(*error) : FileError{FileErrorKind::Other, i18n::tr("transfer.provider.failed")};
  value.message = operation + ": " + value.message;
  throw FileErrorException(std::move(value));
}

void luciole::provider_tree::fail(FileErrorKind kind, std::string_view key) { throwFileError(kind, i18n::tr(key)); }
std::string
luciole::provider_tree::withPathNote(const std::string& message, std::string_view key, const std::string& path) {
  return message + " " + i18n::tr(key, "path", path);
}

void luciole::provider_tree::check(const CancelToken& token) {
  if (token.cancelled()) {
    throwFileError(FileErrorKind::Cancelled, i18n::tr("transfer.provider.cancelled"));
  }
}

luciole::provider_tree::Info
luciole::provider_tree::info(const Location& location, const CancelToken& token, bool missing, bool follow) {
  GError* error = nullptr;
  Info result(g_file_query_info(
      gioFile(location).get(), kAttributes, follow ? G_FILE_QUERY_INFO_NONE : G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
      gioCancellable(token), &error
  ));
  if (!result) {
    if (missing && error && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
      g_error_free(error);
      return {};
    }
    fail(error);
  }
  requireAfcRevision(location, result.get());
  return result;
}

bool luciole::provider_tree::validName(std::string_view name) {
  return !name.empty() && name != "." && name != ".." && !name.contains('/') && !name.contains('\0');
}

void luciole::provider_tree::destinationName(const Location& parent, std::string_view name) {
  const bool smb = parent.uri().starts_with("smb:"),
             dav = parent.uri().starts_with("dav:") || parent.uri().starts_with("davs:");
  if ((smb || dav || parent.uri().starts_with("afc:") || transferDeviceDestination(parent))
      && !g_utf8_validate(name.data(), static_cast<gssize>(name.size()), nullptr)) {
    throwFileError(FileErrorKind::InvalidArgument, i18n::tr("transfer.provider.name-not-utf8"));
  }
  if (!smb) {
    return;
  }
  const auto base = name.substr(0, name.find('.'));
  const luciole::GString upper(g_ascii_strup(base.data(), static_cast<gssize>(base.size())));
  const std::string_view device(upper.get());
  const bool reserved = device == "CON"
      || device == "PRN"
      || device == "AUX"
      || device == "NUL"
      || (device.size() == 4
          && (device.starts_with("COM") || device.starts_with("LPT"))
          && device[3] >= '1'
          && device[3] <= '9');
  if (reserved || name.ends_with('.') || name.ends_with(' ') || std::ranges::any_of(name, [](unsigned char ch) {
        return ch < 0x20 || std::string_view("<>:\"\\|?*").contains(static_cast<char>(ch));
      })) {
    throwFileError(FileErrorKind::InvalidArgument, i18n::tr("transfer.provider.name-not-smb"));
  }
}

bool luciole::provider_tree::folder(GFileInfo* value) {
  return g_file_info_get_file_type(value) == G_FILE_TYPE_DIRECTORY && !readIsSymlink(value);
}

void luciole::provider_tree::unchanged(GFileInfo* expected, GFileInfo* actual, bool content) {
  if (!actual
      || g_file_info_get_file_type(expected) != g_file_info_get_file_type(actual)
      || readIsSymlink(expected) != readIsSymlink(actual)) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.provider.item-changed"));
  }
  for (const char* attribute :
       {G_FILE_ATTRIBUTE_ID_FILE, G_FILE_ATTRIBUTE_ID_FILESYSTEM, G_FILE_ATTRIBUTE_ETAG_VALUE,
        G_FILE_ATTRIBUTE_STANDARD_SIZE, G_FILE_ATTRIBUTE_TIME_MODIFIED, G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC}) {
    if (!content
        && attribute != std::string_view(G_FILE_ATTRIBUTE_ID_FILE)
        && attribute != std::string_view(G_FILE_ATTRIBUTE_ID_FILESYSTEM)) {
      continue;
    }
    if (!g_file_info_has_attribute(expected, attribute)) {
      continue;
    }
    const luciole::GString before(g_file_info_get_attribute_as_string(expected, attribute));
    const luciole::GString after(g_file_info_get_attribute_as_string(actual, attribute));
    if (!after || std::string_view(before.get()) != after.get()) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.provider.item-changed"));
    }
  }
}

std::vector<luciole::provider_tree::Info>
luciole::provider_tree::listing(const Location& location, std::string_view attributes, const CancelToken& token) {
  const auto requested =
      attributes.empty() ? std::string("standard::name") : std::string("standard::name,").append(attributes);
  GError* error = nullptr;
  const GioPtr<GFileEnumerator> reader(g_file_enumerate_children(
      gioFile(location).get(), requested.c_str(), G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, gioCancellable(token), &error
  ));
  if (!reader) {
    fail(error);
  }
  std::vector<Info> entries;
  while (true) {
    check(token);
    Info child(g_file_enumerator_next_file(reader.get(), gioCancellable(token), &error));
    if (!child) {
      if (error) {
        fail(error);
      }
      break;
    }
    const char* name = g_file_info_get_name(child.get());
    if (!name || !validName(name)) {
      throwFileError(FileErrorKind::InvalidArgument, i18n::tr("transfer.provider.invalid-name"));
    }
    entries.push_back(std::move(child));
    if (entries.size() > 100000) {
      throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.provider.folder-entry-limit"));
    }
  }
  if (!g_file_enumerator_close(reader.get(), gioCancellable(token), &error)) {
    fail(error);
  }
  std::ranges::sort(entries, std::less{}, [](const Info& entry) {
    return std::string_view(g_file_info_get_name(entry.get()));
  });
  return entries;
}

bool luciole::provider_tree::trustsListing(const Location& source) { return transferDeviceSource(source); }
luciole::provider_tree::Info luciole::provider_tree::listedFacts(const Location& source, GFileInfo* captured) {
  return trustsListing(source) && captured ? Info(g_file_info_dup(captured)) : Info{};
}

void luciole::provider_tree::mkdir(const Location& location, const CancelToken& token) {
  GError* error = nullptr;
  if (!g_file_make_directory(gioFile(location).get(), gioCancellable(token), &error)) {
    fail(error);
  }
}

void luciole::provider_tree::rename(const Location& source, const Location& destination, const CancelToken& token) {
  GError* error = nullptr;
  if (!g_file_move(
          gioFile(source).get(), gioFile(destination).get(),
          static_cast<GFileCopyFlags>(G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_NO_FALLBACK_FOR_MOVE),
          gioCancellable(token), nullptr, nullptr, &error
      )) {
    fail(error);
  }
}

void luciole::provider_tree::erase(const Location& location, const CancelToken& token) {
  GError* error = nullptr;
  if (!g_file_delete(gioFile(location).get(), gioCancellable(token), &error)) {
    fail(error);
  }
}

luciole::provider_tree::Tree luciole::provider_tree::capture(
    const Location& location, const CancelToken& token, std::size_t& count, unsigned depth, Info listed
) {
  check(token);
  if (++count > 100000 || depth > 128) {
    throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.provider.size-limit"));
  }
  Tree tree{location, listed ? std::move(listed) : info(location, token), {}};
  const auto type = g_file_info_get_file_type(tree.captured.get());
  if (type != G_FILE_TYPE_REGULAR && type != G_FILE_TYPE_DIRECTORY && type != G_FILE_TYPE_SYMBOLIC_LINK) {
    throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.provider.special-file"));
  }
  if (folder(tree.captured.get())) {
    if (trustsListing(location)) {
      for (auto& entry : listing(location, kAttributes, token)) {
        const auto child = location.child(g_file_info_get_name(entry.get()));
        tree.children.push_back(capture(child, token, count, depth + 1, std::move(entry)));
      }
    } else {
      for (const auto& name : children(location, token)) {
        tree.children.push_back(capture(location.child(name), token, count, depth + 1));
      }
    }
    unchanged(tree.captured.get(), info(location, token).get());
  }
  return tree;
}

void luciole::provider_tree::validate(const Tree& tree, const CancelToken& token, GFileInfo* listed) {
  check(token);
  unchanged(tree.captured.get(), listed ? listed : info(tree.source, token).get());
  if (folder(tree.captured.get()) && trustsListing(tree.source)) {
    const auto entries = listing(tree.source, kAttributes, token);
    if (entries.size() != tree.children.size()) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.provider.contents-changed"));
    }
    for (std::size_t index = 0; index < entries.size(); ++index) {
      if (tree.children[index].source.basename() != g_file_info_get_name(entries[index].get())) {
        throwFileError(FileErrorKind::Changed, i18n::tr("transfer.provider.contents-changed"));
      }
      validate(tree.children[index], token, entries[index].get());
    }
  } else if (folder(tree.captured.get())) {
    const auto names = children(tree.source, token);
    std::vector<std::string> expected;
    expected.reserve(tree.children.size());
    for (const auto& child : tree.children) {
      expected.push_back(*child.source.basename());
      validate(child, token);
    }
    if (names != expected) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.provider.contents-changed"));
    }
  }
}

void luciole::provider_tree::copyFolderAttributes(
    GFileInfo* captured, const Location& target, const CancelToken& token
) {
  GError* queryError = nullptr;
  const std::unique_ptr<GFileAttributeInfoList, decltype(&g_file_attribute_info_list_unref)> supported(
      g_file_query_settable_attributes(gioFile(target).get(), gioCancellable(token), &queryError),
      g_file_attribute_info_list_unref
  );
  if (!supported) {
    if (queryError && g_error_matches(queryError, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED)) {
      g_error_free(queryError);
      return;
    }
    fail(queryError);
  }
  Info attributes(g_file_info_new());
  for (const auto* attribute : {G_FILE_ATTRIBUTE_UNIX_MODE, G_FILE_ATTRIBUTE_TIME_MODIFIED}) {
    if (g_file_info_has_attribute(captured, attribute)
        && g_file_attribute_info_list_lookup(supported.get(), attribute)) {
      if (std::string_view(attribute) == G_FILE_ATTRIBUTE_UNIX_MODE) {
        g_file_info_set_attribute_uint32(
            attributes.get(), attribute, g_file_info_get_attribute_uint32(captured, attribute)
        );
      } else {
        g_file_info_set_attribute_uint64(
            attributes.get(), attribute, g_file_info_get_attribute_uint64(captured, attribute)
        );
      }
    }
  }
  GError* error = nullptr;
  if (!g_file_set_attributes_from_info(
          gioFile(target).get(), attributes.get(), G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, gioCancellable(token), &error
      )) {
    fail(error);
  }
}

void luciole::provider_tree::copy(
    const Tree& tree, const Location& target, const CancelToken& token, std::atomic<std::uint64_t>& bytes,
    CopyOptions options
) {
  check(token);
  destinationName(*target.parent(), *target.basename());
  if (!trustsListing(tree.source)) {
    unchanged(tree.captured.get(), info(tree.source, token).get());
  }
  if (folder(tree.captured.get())) {
    if (options.publicationStarted) {
      *options.publicationStarted = true;
    }
    mkdir(target, token);
    if (options.written) {
      options.written->captured = info(target, token);
      if (!folder(options.written->captured.get())) {
        fail(FileErrorKind::Changed, "transfer.provider.item-changed");
      }
    }
    for (const auto& child : tree.children) {
      const auto destination = target.child(*child.source.basename());
      auto childOptions = options;
      if (options.written) {
        options.written->children.push_back({destination, {}, {}});
        childOptions.written = &options.written->children.back();
      }
      copy(child, destination, token, bytes, childOptions);
    }
    if (!options.privatePreparation && !options.written) {
      copyFolderAttributes(tree.captured.get(), target, token);
    }
    if (options.written) {
      auto written = info(target, token);
      unchanged(options.written->captured.get(), written.get(), false);
      options.written->captured = std::move(written);
    }
  } else {
    if (options.observers && options.observers->nameObserver) {
      if (const auto base = (options.written ? target : tree.source).basename()) {
        options.observers->nameObserver(*base);
      }
    }
    GError* error = nullptr;
    std::pair<std::atomic<std::uint64_t>*, goffset> progress{&bytes, 0};
    if (options.publicationStarted) {
      *options.publicationStarted = true;
    }
    if (!g_file_copy(
            gioFile(tree.source).get(), gioFile(target).get(),
            options.privatePreparation
                ? static_cast<GFileCopyFlags>(G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_TARGET_DEFAULT_PERMS)
                : G_FILE_COPY_NOFOLLOW_SYMLINKS,
            gioCancellable(token),
            [](goffset current, goffset, gpointer data) {
              auto& reportProgress = *static_cast<std::pair<std::atomic<std::uint64_t>*, goffset>*>(data);
              if (current > reportProgress.second) {
                reportProgress.first->fetch_add(static_cast<std::uint64_t>(current - reportProgress.second));
                reportProgress.second = current;
              }
            },
            &progress, &error
        )) {
      fail(error);
    }
    auto written = info(target, token);
    if (g_file_info_get_file_type(tree.captured.get()) != g_file_info_get_file_type(written.get())
        || (g_file_info_get_file_type(written.get()) == G_FILE_TYPE_REGULAR
            && g_file_info_get_size(written.get()) != g_file_info_get_size(tree.captured.get()))) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.provider.copy-incomplete"));
    }
    if (options.observers
        && options.observers->fileObserver
        && g_file_info_get_file_type(written.get()) == G_FILE_TYPE_REGULAR) {
      options.observers->fileObserver();
    }
    if (options.written) {
      options.written->captured = std::move(written);
    }
  }
}

void luciole::provider_tree::validateDeviceTree(const Tree& tree, const Location& target, const CancelToken& token) {
  check(token);
  destinationName(*target.parent(), *target.basename());
  if (readIsSymlink(tree.captured.get())
      || g_file_info_get_file_type(tree.captured.get()) == G_FILE_TYPE_SYMBOLIC_LINK) {
    fail(FileErrorKind::Unsupported, "transfer.provider.device-symlink");
  }
  for (const auto& child : tree.children) {
    validateDeviceTree(child, target.child(*child.source.basename()), token);
  }
}

void luciole::provider_tree::eraseSource(const Location& source, GFileInfo* captured, const CancelToken& token) {
  if (source.uri().starts_with("afc:") && folder(captured) && !children(source, token).empty()) {
    fail(FileErrorKind::Changed, "transfer.provider.contents-changed");
  }
  erase(source, token);
}

void luciole::provider_tree::requireSameMount(const Location& location) {
  if (!location.isNative()) {
    return;
  }
  const auto parent = checkedFd(::open(location.parent()->nativePath()->c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
  const auto child =
      checkedFd(::openat(parent.get(), location.basename()->c_str(), O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
  if (!sameMount(parent.get(), child.get())) {
    fail(FileErrorKind::NotMounted, "transfer.copy.crosses-mount");
  }
}

void luciole::provider_tree::removeSource(Tree& tree, const CancelToken& token) {
  check(token);
  unchanged(tree.captured.get(), info(tree.source, token).get(), !folder(tree.captured.get()));
  if (folder(tree.captured.get())) {
    requireSameMount(tree.source);
  }
  for (auto& child : tree.children) {
    removeSource(child, token);
  }
  eraseSource(tree.source, tree.captured.get(), token);
}

void luciole::provider_tree::cleanup(const Location& location, unsigned depth) {
  if (depth > 128) {
    throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.provider.cleanup-too-deep"));
  }
  const CancelToken token;
  const auto value = info(location, token, true);
  if (!value) {
    return;
  }
  if (folder(value.get())) {
    requireSameMount(location);
    for (const auto& name : children(location, token)) {
      cleanup(location.child(name), depth + 1);
    }
  }
  erase(location, token);
}

luciole::provider_tree::Staging
luciole::provider_tree::Staging::create(const Location& parent, const CancelToken& token) {
  const luciole::GString uuid(g_uuid_string_random());
  const std::string id(uuid.get());
  auto folder = parent.child(".luciole-transfer-" + id);
  mkdir(folder, token);
  return {folder.child("item"), folder.child("previous"), std::move(folder)};
}

void luciole::provider_tree::Staging::discard() const { cleanup(folder); }
