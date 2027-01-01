#pragma once

#include "ui/controls/virtual_list_view.h"
#include "ui/palette.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

class IconResolver;
class NotificationHistoryModel;
class NotificationManager;
class NotificationHistoryRow;
struct NotificationDisplayItem;

// Shows the items of a NotificationHistoryModel as rows of a VirtualListView.
class NotificationHistoryAdapter final : public VirtualListAdapter {
public:
  // Rows hold their own copies, so a callback may close the view and destroy the adapter.
  struct Callbacks {
    std::function<void(const std::string& key)> toggleGroup;
    std::function<void(const std::string& key)> removeGroup;
    std::function<void(uint32_t id)> toggleEntry;
    std::function<void(uint32_t id)> removeEntry;
    std::function<void(uint32_t id, const std::string& actionKey)> invokeAction;
  };

  NotificationHistoryAdapter(
      const NotificationHistoryModel& model, const NotificationManager& notifications, IconResolver& iconResolver,
      Callbacks callbacks, float scale, float fillOpacity, std::optional<ColorSpec> iconTint
  );

  // The list must be told when these change.
  void setFillOpacity(float fillOpacity) { m_fillOpacity = fillOpacity; }
  // Returns whether the tint changed.
  bool setIconTint(std::optional<ColorSpec> tint);

  [[nodiscard]] static std::uint64_t itemKeyFor(const NotificationDisplayItem& item);
  [[nodiscard]] NotificationHistoryRow* boundRow(std::uint64_t key) const;
  void resetExit(std::uint64_t key);
  void resetExits();

  std::size_t itemCount() const override;
  std::uint64_t itemKey(std::size_t index) const override;
  std::uint64_t itemRevision(std::size_t index) const override;
  float measureItem(Renderer& renderer, std::size_t index, float width) override;
  [[nodiscard]] std::unique_ptr<Node> createItem() override;
  void bindItem(Renderer& renderer, Node& item, std::size_t index, float width, ItemState state) override;

private:
  const NotificationHistoryModel& m_model;
  const NotificationManager& m_notifications;
  IconResolver& m_iconResolver;
  Callbacks m_callbacks;
  float m_scale;
  float m_fillOpacity;
  std::optional<ColorSpec> m_iconTint;
  std::unordered_map<std::uint64_t, NotificationHistoryRow*> m_boundRows;
};
