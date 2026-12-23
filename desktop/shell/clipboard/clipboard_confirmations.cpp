#include "shell/clipboard/clipboard_confirmations.h"

#include "i18n/i18n.h"
#include "shell/clipboard/clipboard_history.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace {

  constexpr float kTextGap = Style::spaceXs * 0.5F;

  std::unique_ptr<Flex> confirmation(
      float scale, Flex** out, std::string title, std::string description, Label** detail, std::unique_ptr<Flex> actions
  ) {
    return ui::column(
        {.out = out, .align = FlexAlign::Stretch, .gap = Style::spaceSm * scale, .visible = false},
        ui::row(
            {.align = FlexAlign::Center, .gap = Style::spaceMd * scale},
            ui::glyph(
                {.glyph = "alert-triangle",
                 .glyphSize = Style::fontSizeHeader * scale,
                 .color = colorSpecFromRole(ColorRole::Error)}
            ),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = kTextGap * scale, .flexGrow = 1.0F},
                ui::label(
                    {.text = std::move(title),
                     .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::SemiBold},
                     .color = colorSpecFromRole(ColorRole::OnSurface)}
                ),
                ui::label(
                    {.out = detail,
                     .text = std::move(description),
                     .font = {.size = Style::fontSizeCaption * scale},
                     .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                     .maxLines = 3}
                )
            ),
            std::move(actions)
        ),
        ui::separator({})
    );
  }

} // namespace

ClipboardConfirmations::ClipboardConfirmations(Callbacks callbacks) : m_callbacks(std::move(callbacks)) {}

void ClipboardConfirmations::create(Flex& parent, float scale) {
  const auto cancel = [this] {
    reset();
    m_callbacks.cancelled();
  };
  auto confirmButton =
      [scale](std::string text, ButtonVariant variant, std::function<void()> action, Button** out = nullptr) {
        return ui::button(
            {.out = out,
             .text = std::move(text),
             .font = TextFont{.size = Style::fontSizeBody * scale},
             .controlHeight = Style::controlHeightSm * scale,
             .variant = variant,
             .paddingV = 0,
             .paddingH = Style::spaceSm * scale,
             .styleRadius = Style::radiusMd,
             .styleRadiusScale = scale,
             .onClick = std::move(action)}
        );
      };
  parent.addChild(confirmation(
      scale, &m_clearPanel, i18n::tr("clipboard.confirm.clear-title"), i18n::tr("clipboard.confirm.clear-desc"),
      &m_clearDescription,
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceXs * scale},
          confirmButton(i18n::tr("common.actions.cancel"), ButtonVariant::Ghost, cancel),
          confirmButton(
              i18n::tr("clipboard.actions.keep-pinned"), ButtonVariant::Ghost,
              [this] {
                if (clearArmed()) {
                  m_callbacks.clearHistory(true);
                }
              },
              &m_keepPinnedButton
          ),
          confirmButton(i18n::tr("clipboard.actions.clear-all"), ButtonVariant::Destructive, [this] {
            if (clearArmed()) {
              m_callbacks.clearHistory(false);
            }
          })
      )
  ));
  parent.addChild(confirmation(
      scale, &m_deletePanel, i18n::tr("clipboard.confirm.delete-title"), i18n::tr("clipboard.confirm.delete-desc"),
      nullptr,
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceXs * scale},
          confirmButton(i18n::tr("common.actions.cancel"), ButtonVariant::Ghost, cancel),
          confirmButton(i18n::tr("clipboard.actions.delete-item"), ButtonVariant::Destructive, [this] {
            m_callbacks.deleteSelected();
          })
      )
  ));
}

void ClipboardConfirmations::onClose() {
  reset();
  m_clearPanel = nullptr;
  m_clearDescription = nullptr;
  m_keepPinnedButton = nullptr;
  m_deletePanel = nullptr;
}

void ClipboardConfirmations::toggleClear() {
  if (clearArmed()) {
    reset();
  } else {
    m_question = ClearHistory{};
  }
}

void ClipboardConfirmations::toggleDelete(const ClipboardEntry& entry) {
  if (deleteArmed(&entry)) {
    reset();
  } else {
    m_question = DeleteEntry{entry.storageId};
  }
}

void ClipboardConfirmations::resetDelete() {
  if (std::holds_alternative<DeleteEntry>(m_question)) {
    reset();
  }
}

bool ClipboardConfirmations::deleteArmed(const ClipboardEntry* entry) const {
  const auto* question = std::get_if<DeleteEntry>(&m_question);
  return question != nullptr && entry != nullptr && question->storageId == entry->storageId;
}

void ClipboardConfirmations::updateClear(const std::deque<ClipboardEntry>& entries) {
  const bool hasPinned = std::ranges::any_of(entries, [](const ClipboardEntry& entry) { return entry.pinned; });
  const bool hasUnpinned = std::ranges::any_of(entries, [](const ClipboardEntry& entry) { return !entry.pinned; });
  if (entries.empty()) {
    reset();
  }

  m_clearPanel->setVisible(clearArmed());
  const bool showKeepPinned = hasPinned && hasUnpinned && clearArmed();
  m_keepPinnedButton->setVisible(showKeepPinned);
  m_keepPinnedButton->setParticipatesInLayout(showKeepPinned);
  if (!hasPinned) {
    m_clearDescription->setText(i18n::tr("clipboard.confirm.clear-desc-no-pinned"));
  } else if (!hasUnpinned) {
    m_clearDescription->setText(i18n::tr("clipboard.confirm.clear-desc-all-pinned"));
  } else {
    m_clearDescription->setText(i18n::tr("clipboard.confirm.clear-desc"));
  }
}

void ClipboardConfirmations::updateDelete(const ClipboardEntry* selected) {
  m_deletePanel->setVisible(deleteArmed(selected));
}
