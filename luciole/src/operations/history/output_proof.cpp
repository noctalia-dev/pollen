#include "operations/history/output_proof.h"

#include "fs/posix_fd.h"
#include "i18n/i18n.h"
#include "operations/history/history_revisions.h"
#include "operations/transfer/transfer_copy.h"

#include <atomic>
#include <cerrno>
#include <fcntl.h>
#include <utility>

namespace {
  using namespace luciole;
  namespace ph = provider_history;
  OutputProof nativeProof(
      int parent, const std::string& name, std::size_t& remaining, unsigned depth, const CancelToken& token,
      bool recursive = true
  ) {
    ph::check(token);
    if (!remaining || depth > 64) {
      throwFileError(FileErrorKind::Unsupported, i18n::tr("jobs.history.tree-limit"));
    }
    --remaining;
    const auto facts = transfer::info(parent, name);
    OutputProof result{name, facts, {}};
    result.recursive = !S_ISDIR(facts.st_mode) || recursive;
    if (S_ISDIR(facts.st_mode) && recursive) {
      auto fd = transfer::directory(parent, name);
      transfer::requireUnchanged(facts, statFd(fd.get()));
      for (const auto& child : transfer::children(fd.get(), remaining + 1)) {
        result.children.push_back(nativeProof(fd.get(), child, remaining, depth + 1, token));
      }
      transfer::requireUnchanged(facts, statFd(fd.get()));
    } else if (!S_ISDIR(facts.st_mode) && !S_ISREG(facts.st_mode) && !S_ISLNK(facts.st_mode)) {
      throwFileError(FileErrorKind::Unsupported, i18n::tr("jobs.history.special-files"));
    }
    return result;
  }
  OutputProof remoteProof(ph::Tree tree, std::string name = {}) {
    OutputProof result{std::move(name), ph::Tree{}, {}};
    for (auto& child : tree.children) {
      auto childName = child.name;
      result.children.push_back(remoteProof(std::move(child), std::move(childName)));
    }
    tree.children.clear();
    result.facts = std::move(tree);
    return result;
  }
  ph::Tree providerTree(const OutputProof& proof) {
    auto result = std::get<ph::Tree>(proof.facts);
    result.name = proof.name;
    for (const auto& child : proof.children) {
      result.children.push_back(providerTree(child));
    }
    return result;
  }
  transfer::Tree nativeTree(const OutputProof& proof, const HistoryRevisions& revisions) {
    const auto& facts = std::get<struct stat>(proof.facts);
    transfer::Tree result{proof.name, S_ISDIR(facts.st_mode) ? facts : revisions.expected(facts), {}};
    for (const auto& child : proof.children) {
      result.children.push_back(nativeTree(child, revisions));
    }
    return result;
  }
} // namespace

luciole::OutputProof luciole::OutputProof::capture(
    int parent, const std::string& name, std::size_t& remaining, const CancelToken& token, bool recursive
) {
  return nativeProof(parent, name, remaining, 0, token, recursive);
}

luciole::OutputProof
luciole::OutputProof::capture(const Location& location, provider_history::Budget& budget, const CancelToken& token) {
  return remoteProof(ph::capture(location, budget, token));
}

bool luciole::OutputProof::directory() const {
  if (const auto* native = std::get_if<struct stat>(&facts)) {
    return S_ISDIR(native->st_mode);
  }
  return std::get<ph::Tree>(facts).directory;
}

void luciole::OutputProof::remember(HistoryRevisions& revisions) const {
  if (const auto* native = std::get_if<struct stat>(&facts); native && !S_ISDIR(native->st_mode)) {
    revisions.capture(*native);
  }
  for (const auto& child : children) {
    child.remember(revisions);
  }
}

void luciole::OutputProof::verify(
    const Location& location, const CancelToken& token, const HistoryRevisions& revisions,
    const std::function<bool(transfer::Tree&)>& matches
) const {
  if (location.isNative()) {
    auto parent = checkedFd(::open(location.parent()->nativePath()->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    std::atomic<std::uint64_t> bytes{0};
    transfer::CopyWork work(token, bytes);
    if (!recursive) {
      transfer::requireUnchanged(std::get<struct stat>(facts), transfer::info(parent.get(), *location.basename()));
      return;
    }
    auto tree = nativeTree(*this, revisions);
    tree.name = *location.basename();
    if (matches && !matches(tree)) {
      throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.published-changed"));
    }
    transfer::verifyTree(parent.get(), tree, work);
  } else {
    auto tree = providerTree(*this);
    tree.name.clear();
    ph::verify(location, tree, token);
  }
}

void luciole::OutputProof::remove(
    const Location& location, const CancelToken& token, const std::shared_ptr<HistoryRevisions>& revisions
) const {
  if (location.isNative()) {
    auto parent = checkedFd(::open(location.parent()->nativePath()->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    std::atomic<std::uint64_t> bytes{0};
    transfer::CopyWork work(token, bytes);
    auto tree = nativeTree(*this, *revisions);
    work.history = std::make_shared<HistoryRevisions>();
    const auto seed = [&](auto&& self, const transfer::Tree& node) -> void {
      if (!S_ISDIR(node.metadata.st_mode)) {
        work.history->capture(node.metadata);
      }
      for (const auto& child : node.children) {
        self(self, child);
      }
    };
    seed(seed, tree);
    work.revisionObserver = [revisions](const struct stat& value, bool removed) {
      revisions->observed(value, removed);
    };
    tree.name = *location.basename();
    transfer::removeSource(parent.get(), tree, work);
  } else {
    auto tree = providerTree(*this);
    tree.name.clear();
    ph::remove(location, tree, token);
  }
}

void luciole::OutputProof::refreshFolder(const Location& location, const CancelToken& token) {
  if (auto* native = std::get_if<struct stat>(&facts)) {
    struct stat current{};
    if (::lstat(location.nativePath()->c_str(), &current) != 0) {
      throwErrno(errno);
    }
    if (!sameIdentity(*native, current)
        || native->st_mode != current.st_mode
        || native->st_uid != current.st_uid
        || native->st_gid != current.st_gid) {
      throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.folder-changed-updating"));
    }
    *native = current;
  } else {
    auto& tree = std::get<ph::Tree>(facts);
    const auto current = ph::info(location, token);
    for (auto& [attribute, expected] : tree.attributes) {
      if (!g_file_info_has_attribute(current.get(), attribute.c_str())) {
        throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.provider-metadata-lost"));
      }
      const luciole::GString text(g_file_info_get_attribute_as_string(current.get(), attribute.c_str()));
      const std::string actual = text.get();
      if (attribute == "standard::size" || attribute == "etag::value" || attribute.starts_with("time::modified")) {
        expected = actual;
      } else if (expected != actual) {
        throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.provider-folder-changed"));
      }
    }
  }
}
