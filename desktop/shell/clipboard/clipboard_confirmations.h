#pragma once

#include <deque>
#include <functional>
#include <string>
#include <variant>

class Button;
class Flex;
class Label;
struct ClipboardEntry;

// The banners that ask before the history is cleared or an entry is deleted. At most one question is open.
class ClipboardConfirmations {
public:
  struct Callbacks {
    std::function<void()> cancelled;
    std::function<void(bool keepPinned)> clearHistory;
    std::function<void()> deleteSelected;
  };

  explicit ClipboardConfirmations(Callbacks callbacks);

  void create(Flex& parent, float scale);
  // The scene is about to be destroyed.
  void onClose();

  // Ask, or withdraw the question when it is already open.
  void toggleClear();
  void toggleDelete(const ClipboardEntry& entry);
  void reset() { m_question = {}; }
  void resetDelete();

  [[nodiscard]] bool clearArmed() const { return std::holds_alternative<ClearHistory>(m_question); }
  // `entry` is null while nothing is selected.
  [[nodiscard]] bool deleteArmed(const ClipboardEntry* entry) const;

  // Bring the banners in line with the open question.
  void updateClear(const std::deque<ClipboardEntry>& entries);
  void updateDelete(const ClipboardEntry* selected);

private:
  struct ClearHistory {};
  struct DeleteEntry {
    std::string storageId;
  };

  Callbacks m_callbacks;
  std::variant<std::monostate, ClearHistory, DeleteEntry> m_question;

  Flex* m_clearPanel = nullptr;
  Label* m_clearDescription = nullptr;
  Button* m_keepPinnedButton = nullptr;
  Flex* m_deletePanel = nullptr;
};
