#pragma once

#include "util/packed_string_map.h"

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace i18n {

  // A flattened catalog: the strings in one buffer, indexed by dotted key.
  struct Catalog {
    struct Range {
      std::uint32_t offset = 0;
      std::uint32_t length = 0;
    };
    std::string text;
    PackedStringMap<Range> index;

    [[nodiscard]] std::optional<std::string_view> find(std::string_view key) const {
      const Range* range = index.find(key);
      if (range == nullptr) {
        return std::nullopt;
      }
      return std::string_view(text).substr(range->offset, range->length);
    }
    void clear() {
      text.clear();
      index.clear();
    }
  };

  // Loads translation catalogs and resolves dotted keys against them.
  // English is always loaded as a fallback alongside the active language.
  class Service {
  public:
    static Service& instance();

    // Loads the active catalog. Pass an empty view to auto-detect from the
    // standard locale environment ($LC_ALL, $LC_MESSAGES, $LANG). Always
    // loads English as a fallback first; if the detected language is also
    // English, both slots end up pointing at the same catalog contents.
    void init(std::string_view preferredLang = {});

    void setLanguage(std::string_view lang);
    // Safe to read from other threads while the language changes.
    std::string language() const;
    std::string_view requestedLanguage() const noexcept { return m_requestedLanguage; }
    bool rtl() const noexcept { return m_rtl; }

    // Returns a view into the active or fallback catalog, or {} if the key
    // exists in neither.
    std::string_view lookup(std::string_view dottedKey) const;

  private:
    bool loadCatalog(std::string_view lang, Catalog& out) const;

    Catalog m_active;
    Catalog m_fallback;
    mutable std::mutex m_languageMutex;
    std::string m_language;
    std::string m_requestedLanguage;
    bool m_rtl = false;
  };

} // namespace i18n
