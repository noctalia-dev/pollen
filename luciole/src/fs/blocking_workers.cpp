#include "fs/blocking_workers.h"

#include <utility>

luciole::BlockingWorkers& luciole::BlockingWorkers::links() {
  static BlockingWorkers workers;
  return workers;
}

luciole::BlockingWorkers& luciole::BlockingWorkers::probes() {
  static BlockingWorkers workers;
  return workers;
}

void luciole::BlockingWorkers::run(Start start, Drop onDrop) {
  if (m_waiting.size() >= kMaxWaiting) {
    auto evicted = std::move(m_waiting.front());
    m_waiting.pop_front();
    if (evicted.onDrop) {
      evicted.onDrop();
    }
  }
  m_waiting.push_back({.start = std::move(start), .onDrop = std::move(onDrop)});
  startWaiting();
}

void luciole::BlockingWorkers::finished() {
  --m_running;
  startWaiting();
}

void luciole::BlockingWorkers::startWaiting() {
  while (m_running < kWorkers && !m_waiting.empty()) {
    auto item = std::move(m_waiting.front());
    m_waiting.pop_front();
    if (item.start()) {
      ++m_running;
    }
  }
}
