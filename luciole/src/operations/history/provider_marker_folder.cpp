#include "operations/history/provider_marker_folder.h"

#include "i18n/i18n.h"
#include "operations/history/provider_copy_proof.h"

namespace {
  using namespace luciole;
  namespace ph = luciole::provider_history;
  void restrictDirectory(const Location& location, const CancelToken& token) {
    GError* error = nullptr;
    if (!g_file_set_attribute_uint32(
            gioFile(location).get(), G_FILE_ATTRIBUTE_UNIX_MODE, 0700, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
            gioCancellable(token), &error
        )) {
      ph::fail(error);
    }
    const auto value = ph::info(location, token);
    if (readIsSymlink(value.get())
        || g_file_info_get_file_type(value.get()) != G_FILE_TYPE_DIRECTORY
        || !g_file_info_has_attribute(value.get(), G_FILE_ATTRIBUTE_UNIX_MODE)
        || (g_file_info_get_attribute_uint32(value.get(), G_FILE_ATTRIBUTE_UNIX_MODE) & 0777U) != 0700U) {
      throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.remote-undo.no-private-storage"));
    }
  }
  void writeMarker(const Location& location, const std::string& nonce, const CancelToken& token) {
    GError* error = nullptr;
    const GioPtr<GFileOutputStream> file(
        g_file_create(gioFile(location).get(), G_FILE_CREATE_PRIVATE, gioCancellable(token), &error)
    );
    if (!file) {
      ph::fail(error);
    }
    gsize written = 0;
    if (!g_output_stream_write_all(
            G_OUTPUT_STREAM(file.get()), nonce.data(), nonce.size(), &written, gioCancellable(token), &error
        )) {
      ph::fail(error);
    }
    if (!g_output_stream_close(G_OUTPUT_STREAM(file.get()), gioCancellable(token), &error)) {
      ph::fail(error);
    }
    if (written != nonce.size()) {
      throwFileError(FileErrorKind::Other, i18n::tr("transfer.remote-undo.marker-incomplete"));
    }
  }
} // namespace

luciole::ProviderMarkerFolder::ProviderMarkerFolder(const Location& parent)
    : m_location(parent.child(std::string(".luciole-history-") + GString(g_uuid_string_random()).get())),
      m_handle(gioFile(m_location)), m_token(GString(g_uuid_string_random()).get()) {}

void luciole::ProviderMarkerFolder::create(const CancelToken& token) {
  m_attempted = true;
  ph::createDirectory(m_location, token);
  m_created = true;
  restrictDirectory(m_location, token);
  writeMarker(m_location.child(kMarker), m_token, token);
  m_marked = true;
}

void luciole::ProviderMarkerFolder::verifyMarker(const CancelToken& token) const {
  const auto folder = ph::info(m_location, token);
  if (readIsSymlink(folder.get())
      || g_file_info_get_file_type(folder.get()) != G_FILE_TYPE_DIRECTORY
      || (g_file_info_get_attribute_uint32(folder.get(), G_FILE_ATTRIBUTE_UNIX_MODE) & 0777U) != 0700U) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.storage-changed"));
  }
  const auto path = m_location.child(kMarker);
  const auto value = ph::info(path, token);
  if (readIsSymlink(value.get())
      || g_file_info_get_file_type(value.get()) != G_FILE_TYPE_REGULAR
      || g_file_info_get_size(value.get()) != static_cast<goffset>(m_token.size())) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.marker-changed"));
  }
  GError* error = nullptr;
  const GioPtr<GFileInputStream> stream(g_file_read(gioFile(path).get(), gioCancellable(token), &error));
  if (!stream) {
    ph::fail(error);
  }
  std::string actual(m_token.size() + 1, '\0');
  gsize count = 0;
  if (!g_input_stream_read_all(
          G_INPUT_STREAM(stream.get()), actual.data(), actual.size(), &count, gioCancellable(token), &error
      )) {
    ph::fail(error);
  }
  if (!g_input_stream_close(G_INPUT_STREAM(stream.get()), gioCancellable(token), &error)) {
    ph::fail(error);
  }
  actual.resize(count);
  if (actual != m_token) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.marker-changed"));
  }
}
