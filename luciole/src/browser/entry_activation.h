#pragma once

#include "browser/directory_model.h"
#include "fs/cancel_token.h"
#include "fs/file_error.h"
#include "fs/file_metadata.h"
#include "fs/location.h"

#include <expected>
#include <functional>
#include <string>
#include <utility>

namespace luciole {
  class EntryActivationHost {
  public:
    // Each may cancel or destroy the EntryActivation.
    virtual void open(const Location& location) = 0;
    // Mounts an entry that stands for a mount, then opens it.
    virtual void openMountable(const Location& location) = 0;
    virtual void showMessage(std::string message) = 0;

  protected:
    ~EntryActivationHost() = default;
  };

  // Decides what activating a listed entry does: folders open in the view, files go to a callback. A link first has its
  // target checked in the background. Main thread only.
  class EntryActivation {
  public:
    EntryActivation(const DirectoryModel& model, EntryActivationHost& host) : m_model(model), m_host(host) {}
    ~EntryActivation() { m_token.cancel(); }
    EntryActivation(const EntryActivation&) = delete;
    EntryActivation& operator=(const EntryActivation&) = delete;

    // Without one, activating a file only shows a message.
    void setFileCallback(std::function<void(const Location&)> callback) { m_openFile = std::move(callback); }
    void activate(EntryId id);
    // The view shows something else: links still being checked do nothing.
    void cancel();

  private:
    void linkChecked(EntryId id, const Location& link, const std::expected<FileType, FileError>& type);
    void openFile(const Location& file);

    const DirectoryModel& m_model;
    EntryActivationHost& m_host;
    CancelToken m_token;
    std::function<void(const Location&)> m_openFile;
  };
} // namespace luciole
