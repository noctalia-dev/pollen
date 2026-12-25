#pragma once

#include "core/input/key_chord.h"
#include "core/input/key_modifiers.h"
#include "core/input/keybind_action.h"

#include <array>
#include <span>
#include <string_view>
#include <utility>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace pollen::desktop::ipc::keybinds {

  struct Action {
    KeybindAction action;
    std::string_view key;
    std::span<const KeyChord> defaults;
  };

  template <KeyChord... Chords> inline constexpr std::array chords{Chords...};

  inline constexpr std::array actions{
      Action{
          KeybindAction::Validate, "validate",
          chords<KeyChord{XKB_KEY_Return}, KeyChord{XKB_KEY_KP_Enter}, KeyChord{XKB_KEY_space}>
      },
      Action{KeybindAction::Cancel, "cancel", chords<KeyChord{XKB_KEY_Escape}>},
      Action{KeybindAction::Left, "left", chords<KeyChord{XKB_KEY_Left}>},
      Action{KeybindAction::Right, "right", chords<KeyChord{XKB_KEY_Right}>},
      Action{KeybindAction::Up, "up", chords<KeyChord{XKB_KEY_Up}>},
      Action{KeybindAction::Down, "down", chords<KeyChord{XKB_KEY_Down}>},
      Action{KeybindAction::TabNext, "tab_next", chords<KeyChord{XKB_KEY_Tab}>},
      Action{KeybindAction::TabPrevious, "tab_previous", chords<KeyChord{XKB_KEY_ISO_Left_Tab, KeyMod::Shift}>},
      Action{KeybindAction::CategoryNext, "category_next", chords<KeyChord{XKB_KEY_Tab, KeyMod::Ctrl}>},
      Action{
          KeybindAction::CategoryPrevious, "category_previous",
          chords<KeyChord{XKB_KEY_ISO_Left_Tab, KeyMod::Ctrl | KeyMod::Shift}>
      },
      Action{KeybindAction::Copy, "copy", chords<KeyChord{XKB_KEY_c, KeyMod::Ctrl}>},
      Action{KeybindAction::Save, "save", chords<KeyChord{XKB_KEY_s, KeyMod::Ctrl}>},
      Action{KeybindAction::SelectAll, "select_all", chords<KeyChord{XKB_KEY_a, KeyMod::Ctrl}>},
      Action{KeybindAction::Delete, "delete", chords<KeyChord{XKB_KEY_Delete}>},
      Action{KeybindAction::ParentFolder, "parent_folder", chords<KeyChord{XKB_KEY_Up, KeyMod::Alt}>},
      Action{KeybindAction::Rename, "rename", chords<KeyChord{XKB_KEY_F2}>},
      Action{KeybindAction::Cut, "cut", chords<KeyChord{XKB_KEY_x, KeyMod::Ctrl}>},
      Action{KeybindAction::Paste, "paste", chords<KeyChord{XKB_KEY_v, KeyMod::Ctrl}>},
      Action{
          KeybindAction::ContextMenu, "context_menu",
          chords<KeyChord{XKB_KEY_Menu}, KeyChord{XKB_KEY_F10, KeyMod::Shift}>
      },
  };

  inline std::span<const KeyChord> defaultKeybindSet(KeybindAction action) {
    static constexpr auto defaults = [] {
      std::array<std::span<const KeyChord>, kKeybindActionCount> result{};
      for (const auto& entry : actions) {
        result[std::to_underlying(entry.action)] = entry.defaults;
      }
      return result;
    }();
    return defaults[std::to_underlying(action)];
  }

} // namespace pollen::desktop::ipc::keybinds
