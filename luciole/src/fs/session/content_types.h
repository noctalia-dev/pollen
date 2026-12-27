#pragma once

#include "fs/cancel_token.h"
#include "fs/session/listing_host.h"

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace luciole {
  struct NativeListing;

  // Replaces the content types a local listing guessed from names with those GIO sniffs from the contents, read on a
  // worker once the listing is published. Main thread only.
  class ContentTypes : public std::enable_shared_from_this<ContentTypes> {
  public:
    explicit ContentTypes(ListingHost& host) : m_host(host) {}

    // Starts over for a new scan of `folder`, a local path.
    void begin(std::string folder);
    void stop();
    // Unchanged files keep the type they show; the listing's other uncertain entries wait for sniff().
    void collect(NativeListing& listing);
    // The scan's entries replaced the shown ones. Returns whether some of their types are still guesses.
    bool published();
    void sniff();

  private:
    using Names = std::vector<std::string>;
    static constexpr std::chrono::milliseconds kPublishInterval{100};

    struct Scan {
      std::string folder;
      CancelToken cancel;
      std::shared_ptr<const Names> names = std::make_shared<const Names>();
      std::size_t sniffed = 0;
      std::chrono::milliseconds interval = kPublishInterval;
    };

    void sniffed(const std::vector<std::optional<std::string>>& types);

    ListingHost& m_host;
    std::shared_ptr<Scan> m_scan;
    // Names in the published entries whose content type is still the name-based guess.
    std::unordered_set<std::string> m_guessed;
  };
} // namespace luciole
