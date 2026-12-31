#include "secret.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <glib.h>
#include <limits>
#include <new>
#include <sys/mman.h>

namespace pollen::pinentry {
  namespace {
    // Keep unrelated heap objects outside the pages excluded from dumps and wiped at release.
    struct alignas(std::max_align_t) Block {
      std::size_t size;
    };

    // Convert mask positions to UTF-8 byte offsets before editing the passphrase (pinentry-secret).
    std::size_t byteOffset(std::string_view text, std::size_t characters) {
      std::size_t offset = 0;
      while (characters && offset < text.size()) {
        const auto* next = g_utf8_find_next_char(text.data() + offset, text.data() + text.size());
        offset = next ? static_cast<std::size_t>(next - text.data()) : text.size();
        --characters;
      }
      return offset;
    }

    void* allocate(std::size_t size) {
      if (size > std::numeric_limits<std::size_t>::max() - sizeof(Block)) {
        errno = ENOMEM;
        return nullptr;
      }
      const auto bytes = sizeof(Block) + size;
      auto* region = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
      if (region == MAP_FAILED) {
        return nullptr;
      }
      // munmap releases the lock after the wipe. A low memlock limit must not prevent signing.
      static std::atomic_flag warned;
      if (mlock(region, bytes) != 0 && !warned.test_and_set()) {
        std::fputs("pinentry-pollen: could not lock sensitive memory in RAM, it may be swapped to disk\n", stderr);
      }
#ifdef MADV_DONTDUMP
      // Best effort on older kernels. The process also disables core dumps before serving the agent.
      madvise(region, bytes, MADV_DONTDUMP);
#endif
      auto* block = new (region) Block{size};
      return block + 1;
    }

    void release(void* ptr) {
      if (ptr) {
        auto* block = static_cast<Block*>(ptr) - 1;
        const auto bytes = sizeof(Block) + block->size;
        explicit_bzero(block, bytes);
        // The data is already wiped if cleanup fails.
        munmap(block, bytes);
      }
    }

    void* resize(void* ptr, std::size_t size) {
      if (!size) {
        release(ptr);
        return nullptr;
      }
      void* next = allocate(size);
      if (ptr && next) {
        const auto* block = static_cast<Block*>(ptr) - 1;
        std::memcpy(next, ptr, std::min(size, block->size));
        release(ptr);
      }
      return next;
    }
  } // namespace

  gpg_error_t createContext(assuan_context_t* context) {
    assuan_malloc_hooks hooks{allocate, resize, release};
    return assuan_new_ext(
        context, GPG_ERR_SOURCE_PINENTRY, &hooks, [](assuan_context_t, void*, unsigned, const char*) { return 0; },
        nullptr
    );
  }

  Secret::~Secret() { release(m_data); }

  void Secret::replace(std::size_t start, std::size_t end, std::string_view text) {
    const auto previous = value();
    const auto first = byteOffset(previous, start);
    const auto last = first + byteOffset(previous.substr(first), end - start);
    const auto remaining = m_size - (last - first);
    if (text.size() > std::numeric_limits<std::size_t>::max() - remaining) {
      throw std::bad_alloc();
    }
    const auto size = remaining + text.size();
    if (size > m_capacity) {
      const auto capacity = std::max({size, m_capacity * 2, std::size_t{256}});
      auto* next = static_cast<char*>(resize(m_data, capacity));
      if (!next) {
        throw std::bad_alloc();
      }
      m_data = next;
      m_capacity = capacity;
    }
    if (last < m_size) {
      std::memmove(m_data + first + text.size(), m_data + last, m_size - last);
    }
    if (!text.empty()) {
      std::memcpy(m_data + first, text.data(), text.size());
    }
    if (size < m_size) {
      explicit_bzero(m_data + size, m_size - size);
    }
    m_size = size;
  }
} // namespace pollen::pinentry
