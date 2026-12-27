#pragma once

#include "core/poll_source.h"

#include <glib.h>

// Drives a GLib context from the poll loop. Owns the context on this thread for its whole lifetime, so sources
// attached by other threads wake the poll, but makes it the thread default only while dispatching.
class GlibPollSource final : public PollSource {
public:
  explicit GlibPollSource(GMainContext* context = g_main_context_default());
  ~GlibPollSource() override;
  GlibPollSource(const GlibPollSource&) = delete;
  GlibPollSource& operator=(const GlibPollSource&) = delete;

  int pollTimeoutMs() const override { return m_timeout; }
  void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;

protected:
  void doAddPollFds(std::vector<pollfd>& fds) override;

private:
  GMainContext* m_context;
  std::vector<GPollFD> m_fds;
  int m_priority = G_PRIORITY_DEFAULT;
  int m_timeout = -1;
};
