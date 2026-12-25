#include "features/keybinds/desktop_shortcuts.h"

#include "app/config_sync.h"
#include "app/toast.h"
#include "ui/setting_controls.h"
#include "ui/ui_parts.h"

#include <algorithm>
#include <format>

namespace pollen {
  using namespace parts;

  namespace {
    void addSlot(
        Flex& card, const PageHost& page, SettingControls& controls, const Setting& field, const StringList& chords,
        std::size_t index
    ) {
      const bool add = index == chords.size();
      const bool enabled = controls.controlEnabled(field);
      auto line = row(Style::spaceXs);
      auto recorder = ui::keybindRecorder({
          .chord = add ? std::nullopt : parseKeyChordSpec(chords[index]),
          .enabled = enabled,
          .unsetPlaceholder = i18n::tr("settings.keybinds.add"),
          .recordingPlaceholder = i18n::tr("settings.controls.press"),
          .modifierPolicy = field.id == "keybinds.validate" ? ModifierPolicy::Optional : ModifierPolicy::Required,
          .flexGrow = 1,
          .onCommit =
              [&model = page.model, &toast = page.toast, rebuild = page.requestBody, &controls, &field,
               index](KeyChord chord) {
                auto spec = keyChordToString(chord);
                const auto& current = std::get<StringList>(model.get(field));
                if (index < current.size() && current[index] == spec) {
                  return;
                }
                if (spec.empty() || std::ranges::contains(current, spec)) {
                  toast.show(
                      i18n::tr(
                          spec.empty() ? "settings.keybinds.invalid-trigger" : "settings.keybinds.duplicate-chord"
                      ),
                      Notice::Warning
                  );
                  rebuild(true);
                  return;
                }
                auto next = current;
                if (index == next.size()) {
                  next.push_back(std::move(spec));
                } else {
                  next[index] = std::move(spec);
                }
                controls.change(field, std::move(next));
              },
          .onReject =
              [&toast = page.toast](KeybindRejection reason) {
                toast.show(
                    i18n::tr(
                        reason == KeybindRejection::Super ? "settings.keybinds.reserved-super"
                                                          : "settings.keybinds.require-modifier"
                    ),
                    Notice::Warning
                );
              },
      });
      recorder->setTabFocusKey(std::format("{}-{}", field.id, index));
      line->addChild(std::move(recorder));
      if (!add) {
        const bool last = chords.size() == 1;
        auto remove = button(
            "", "x",
            [&model = page.model, &controls, &field, index] {
              const auto& current = std::get<StringList>(model.get(field));
              // An empty binding list means the built-in shortcuts, not an unbound action.
              if (current.size() == 1) {
                controls.change(field, field.initial);
                return;
              }
              auto next = current;
              next.erase(next.begin() + index);
              controls.change(field, std::move(next));
            },
            ButtonVariant::Ghost, Style::controlHeightSm
        );
        remove->setEnabled(enabled && (!last || page.model.get(field) != field.initial));
        remove->setTooltip(i18n::tr(last ? "settings.keybinds.restore-built-in" : "settings.keybinds.remove"));
        line->addChild(std::move(remove));
      }
      card.addChild(std::move(line));
    }
  } // namespace

  void addDesktopShortcuts(Flex& content, const PageHost& page, SettingControls& controls) {
    const bool paired = page.layout.width >= 650;
    const float width = paired ? (page.layout.width - Style::spaceMd) / 2 : page.layout.width;
    Flex* pair = nullptr;
    for (const auto& field : settings()) {
      if (field.page != "keybinds" || field.storage != Storage::Desktop) {
        continue;
      }
      auto block = card(Style::spaceMd);
      block->setSize(width, 0);
      controls.markHighlight(*block, field);
      auto header = row();
      header->addChild(copyBlock(field.title(), field.description(), Style::fontSizeBody));
      if (page.model.changed(field)) {
        auto reset = button(
            "", "refresh",
            [&model = page.model, &config = page.config, &field] {
              if (config.canEditDesktop() && model.state.reset(field.id)) {
                config.commit(field);
              }
            },
            ButtonVariant::Ghost, Style::controlHeightSm
        );
        reset->setTooltip(i18n::tr("settings.window.restore-default"));
        reset->setEnabled(controls.controlEnabled(field));
        header->addChild(std::move(reset));
      }
      block->addChild(std::move(header));
      if (page.model.supported(field)) {
        const auto& chords = std::get<StringList>(page.model.get(field));
        for (std::size_t i = 0; i <= chords.size(); ++i) {
          addSlot(*block, page, controls, field, chords, i);
        }
      } else {
        block->addChild(
            text(i18n::tr("settings.controls.unsupported"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant)
        );
      }
      if (!paired) {
        content.addChild(std::move(block));
      } else if (pair) {
        pair->addChild(std::move(block));
        pair = nullptr;
      } else {
        auto line = ui::row({.align = FlexAlign::Stretch, .gap = Style::spaceMd});
        pair = line.get();
        line->addChild(std::move(block));
        content.addChild(std::move(line));
      }
    }
  }
} // namespace pollen
