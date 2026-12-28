#include "core/application_identity.h"
#include "security/secret_store.h"
#include "security/secure_buffer.h"
#include "security/storage_key_provider.h"
#include "shell/clipboard/clipboard_history.h"
#include "test_check.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

  std::vector<std::uint8_t> bytes(std::string_view text) { return {text.begin(), text.end()}; }

  void addText(ClipboardHistory& history, std::string_view text) {
    history.add("text/plain", {"text/plain"}, bytes(text));
  }

  std::vector<std::string> previews(const ClipboardHistory& history) {
    std::vector<std::string> out;
    for (const auto& entry : history.entries()) {
      out.push_back(entry.textPreview);
    }
    return out;
  }

  using Texts = std::vector<std::string>;

} // namespace

int main() {
  setApplicationIdentity({.name = "pollen-desktop", .envPrefix = "POLLEN_DESKTOP"});
  auto dir = (std::filesystem::temp_directory_path() / "pollen-clipboard-XXXXXX").string();
  TEST_CHECK(::mkdtemp(dir.data()));
  ::setenv("XDG_STATE_HOME", dir.c_str(), 1);
  ::setenv("XDG_RUNTIME_DIR", dir.c_str(), 1);
  const auto keyFile = std::filesystem::path(dir) / "key";
  std::ofstream(keyFile) << std::string(64, 'a');
  std::filesystem::permissions(keyFile, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);

  TEST_CHECK(security::initializeSecurityPrimitives());
  security::SecretStore secrets;
  security::StorageKeyProvider keys(secrets);
  keys.configure(StorageKeySource::File, keyFile.string(), false);
  TEST_CHECK(keys.state() == security::StorageKeyState::Ready);

  {
    ClipboardHistory history(keys);
    history.syncPersistence();
    addText(history, "a");
    addText(history, "b");
    addText(history, "b");
    addText(history, " \n");
    addText(history, "c");
    TEST_CHECK(previews(history) == (Texts{"c", "b", "a"}));

    // Pins lead, and copying one again neither duplicates nor moves it.
    TEST_CHECK(history.setPinned(2, true));
    addText(history, "a");
    TEST_CHECK(previews(history) == (Texts{"a", "c", "b"}));
    TEST_CHECK(history.promote(2));
    TEST_CHECK(previews(history) == (Texts{"a", "b", "c"}));

    TEST_CHECK(!history.forget(ClipboardFingerprint::of(bytes("a"))));
    TEST_CHECK(history.forget(ClipboardFingerprint::of(bytes("c"))));
    TEST_CHECK(previews(history) == (Texts{"a", "b"}));
  }

  {
    // Stored history comes back in order, with payloads read on demand.
    ClipboardHistory history(keys);
    TEST_CHECK(history.hasEncryptedData());
    addText(history, "live");
    history.syncPersistence();
    TEST_CHECK(previews(history) == (Texts{"a", "live", "b"}));
    TEST_CHECK(history.entries()[2].data.empty());
    TEST_CHECK(history.ensureLoaded(2));
    TEST_CHECK(history.entries()[2].data == bytes("b"));

    history.clearUnpinned();
    TEST_CHECK(previews(history) == (Texts{"a"}));

    // Without retention only the latest unpinned capture stays, and the stored history is left alone.
    addText(history, "last");
    history.setRetentionEnabled(false);
    TEST_CHECK(previews(history) == (Texts{"last"}));
    addText(history, "newer");
    TEST_CHECK(previews(history) == (Texts{"newer"}));
  }

  {
    ClipboardHistory stored(keys);
    stored.syncPersistence();
    TEST_CHECK(previews(stored) == (Texts{"a", "last"}));

    // A second desktop sharing the storage stays in memory and leaves the owner's entries readable.
    {
      ClipboardHistory second(keys);
      second.syncPersistence();
      addText(second, "nested");
      TEST_CHECK(previews(second) == (Texts{"nested"}));
      TEST_CHECK(second.ensureLoaded(0));
      second.clear();
    }
    TEST_CHECK(stored.ensureLoaded(0));
    TEST_CHECK(stored.ensureLoaded(1));
  }

  // A history stored under another key survives this session's copies until the user clears everything.
  std::ofstream(keyFile) << std::string(64, 'b');
  security::StorageKeyProvider otherKeys(secrets);
  otherKeys.configure(StorageKeySource::File, keyFile.string(), true);
  {
    ClipboardHistory locked(otherKeys);
    locked.syncPersistence();
    addText(locked, "session");
    TEST_CHECK(previews(locked) == (Texts{"session"}));
  }
  {
    ClipboardHistory intact(keys);
    intact.syncPersistence();
    TEST_CHECK(previews(intact) == (Texts{"a", "last"}));
  }
  {
    ClipboardHistory locked(otherKeys);
    locked.syncPersistence();
    addText(locked, "session");
    locked.clear();
    addText(locked, "fresh");
  }
  ClipboardHistory fresh(otherKeys);
  fresh.syncPersistence();
  TEST_CHECK(previews(fresh) == (Texts{"fresh"}));

  // A plaintext export lives exactly as long as its entry.
  fresh.add("image/png", {"image/png"}, bytes("image"));
  const auto exported = fresh.exportForExternalTool(0);
  TEST_CHECK(exported.has_value() && std::filesystem::exists(*exported));
  addText(fresh, "after");
  TEST_CHECK(std::filesystem::exists(*exported));
  fresh.clear();
  TEST_CHECK(!std::filesystem::exists(*exported));

  std::filesystem::remove_all(dir);
}
