#include "local_device.h"

#include "tests/test_check.h"

#include <gio/gio.h>
#include <string>
#include <string_view>
#include <utility>

namespace {
  constexpr std::string_view kRoot = "mtp://TestPhone";
  constexpr std::string_view kStorage = "/Storage";
  LocalDevice* device = nullptr;

  // A GFile whose path starts at the device root. File access goes to the local folder.
  struct DeviceFile {
    GObject parent;
    char* path;
  };
  struct DeviceFileClass {
    GObjectClass parent;
  };
  void implementFile(GFileIface* iface);
  G_DEFINE_TYPE_WITH_CODE(DeviceFile, device_file, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE(G_TYPE_FILE, implementFile))

  bool isDevice(gpointer file) { return G_TYPE_CHECK_INSTANCE_TYPE(file, device_file_get_type()) != FALSE; }
  std::string pathOf(gpointer file) { return static_cast<DeviceFile*>(file)->path; }
  GFile* make(const std::string& path) {
    auto* file = static_cast<DeviceFile*>(g_object_new(device_file_get_type(), nullptr));
    file->path = g_canonicalize_filename(path.empty() ? "/" : path.c_str(), "/");
    return G_FILE(file);
  }
  // The local file behind `file`, which is `file` itself when it is not on the device.
  GFile* local(GFile* file) {
    if (!isDevice(file)) {
      return G_FILE(g_object_ref(file));
    }
    auto path = pathOf(file);
    TEST_CHECK(path.starts_with(kStorage));
    return g_file_new_for_path((device->storage().native() + path.substr(kStorage.size())).c_str());
  }
  struct Local {
    GFile* file;
    explicit Local(GFile* source) : file(local(source)) {}
    ~Local() { g_object_unref(file); }
    Local(const Local&) = delete;
    Local& operator=(const Local&) = delete;
  };
  gboolean unsupported(GError** error) {
    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "Not supported by the device");
    return FALSE;
  }

  void implementFile(GFileIface* iface) {
    iface->dup = [](GFile* file) { return make(pathOf(file)); };
    iface->hash = [](GFile* file) { return g_str_hash(pathOf(file).c_str()); };
    iface->equal = [](GFile* a, GFile* b) -> gboolean { return isDevice(a) && isDevice(b) && pathOf(a) == pathOf(b); };
    iface->is_native = [](GFile*) -> gboolean { return FALSE; };
    iface->has_uri_scheme = [](GFile*, const char* scheme) -> gboolean { return g_str_equal(scheme, "mtp"); };
    iface->get_uri_scheme = [](GFile*) { return g_strdup("mtp"); };
    iface->get_basename = [](GFile* file) { return g_path_get_basename(pathOf(file).c_str()); };
    iface->get_path = [](GFile*) -> char* { return nullptr; };
    iface->get_uri = [](GFile* file) {
      char* path = g_uri_escape_string(pathOf(file).c_str(), G_URI_RESERVED_CHARS_ALLOWED_IN_PATH, FALSE);
      char* uri = g_strconcat(std::string(kRoot).c_str(), path, nullptr);
      g_free(path);
      return uri;
    };
    iface->get_parse_name = [](GFile* file) { return g_file_get_uri(file); };
    iface->get_parent = [](GFile* file) -> GFile* {
      const auto path = pathOf(file);
      return path == "/" ? nullptr : make(path.substr(0, path.rfind('/')));
    };
    iface->prefix_matches = [](GFile* prefix, GFile* file) -> gboolean {
      return isDevice(prefix) && isDevice(file) && pathOf(file).starts_with(pathOf(prefix) + '/');
    };
    iface->get_relative_path = [](GFile* prefix, GFile* file) -> char* {
      const auto start = pathOf(prefix) + '/';
      const auto path = pathOf(file);
      return path.starts_with(start) ? g_strdup(path.c_str() + start.size()) : nullptr;
    };
    iface->resolve_relative_path = [](GFile* file, const char* path) { return make(pathOf(file) + '/' + path); };
    iface->get_child_for_display_name = [](GFile* file, const char* name, GError**) {
      return make(pathOf(file) + '/' + name);
    };
    iface->enumerate_children = [](GFile* file, const char* attributes, GFileQueryInfoFlags flags, GCancellable* token,
                                   GError** error) {
      return g_file_enumerate_children(Local(file).file, attributes, flags, token, error);
    };
    iface->query_info = [](GFile* file, const char* attributes, GFileQueryInfoFlags flags, GCancellable* token,
                           GError** error) {
      return g_file_query_info(Local(file).file, attributes, flags, token, error);
    };
    iface->query_filesystem_info = [](GFile* file, const char* attributes, GCancellable* token, GError** error) {
      return g_file_query_filesystem_info(Local(file).file, attributes, token, error);
    };
    iface->read_fn = [](GFile* file, GCancellable* token, GError** error) {
      return g_file_read(Local(file).file, token, error);
    };
    iface->replace = [](GFile* file, const char* etag, gboolean backup, GFileCreateFlags flags, GCancellable* token,
                        GError** error) { return g_file_replace(Local(file).file, etag, backup, flags, token, error); };
    iface->make_directory = [](GFile* file, GCancellable* token, GError** error) {
      return g_file_make_directory(Local(file).file, token, error);
    };
    iface->delete_file = [](GFile* file, GCancellable* token, GError** error) {
      return g_file_delete(Local(file).file, token, error);
    };
    iface->copy = [](GFile* source, GFile* target, GFileCopyFlags flags, GCancellable* token,
                     GFileProgressCallback progress, gpointer data, GError** error) -> gboolean {
      if (isDevice(source) && isDevice(target)) {
        return unsupported(error);
      }
      if (isDevice(target) && device->full()) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE, "The device is full");
        return FALSE;
      }
      return g_file_copy(Local(source).file, Local(target).file, flags, token, progress, data, error);
    };
    iface->move = [](GFile*, GFile*, GFileCopyFlags, GCancellable*, GFileProgressCallback, gpointer,
                     GError** error) -> gboolean { return unsupported(error); };
  }
  void device_file_init(DeviceFile* file) { file->path = nullptr; }
  void device_file_class_init(DeviceFileClass* type) {
    G_OBJECT_CLASS(type)->finalize = [](GObject* object) {
      g_free(reinterpret_cast<DeviceFile*>(object)->path);
      G_OBJECT_CLASS(device_file_parent_class)->finalize(object);
    };
  }
} // namespace

LocalDevice::LocalDevice(std::filesystem::path storage) : m_storage(std::move(storage)) {
  TEST_CHECK(device == nullptr);
  device = this;
  std::filesystem::create_directories(m_storage);
  TEST_CHECK(g_vfs_register_uri_scheme(
      g_vfs_get_default(), "mtp",
      [](GVfs*, const char* uri, gpointer) -> GFile* {
        if (!std::string_view(uri).starts_with(kRoot)) {
          return nullptr;
        }
        char* path = g_uri_unescape_string(uri + kRoot.size(), nullptr);
        auto* file = make(path ? path : "");
        g_free(path);
        return file;
      },
      nullptr, nullptr, nullptr, nullptr, nullptr
  ));
}

LocalDevice::~LocalDevice() {
  g_vfs_unregister_uri_scheme(g_vfs_get_default(), "mtp");
  device = nullptr;
}
