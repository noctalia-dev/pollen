#pragma once

#include "core/input/key_chord.h"

#include <vector>

struct KeybindsConfig {
  std::vector<KeyChord> validate;
  std::vector<KeyChord> cancel;
  std::vector<KeyChord> left;
  std::vector<KeyChord> right;
  std::vector<KeyChord> up;
  std::vector<KeyChord> down;
  std::vector<KeyChord> tabNext;
  std::vector<KeyChord> tabPrevious;
  std::vector<KeyChord> categoryNext;
  std::vector<KeyChord> categoryPrevious;
  std::vector<KeyChord> deleteEntry;
  std::vector<KeyChord> copy;
  std::vector<KeyChord> save;
  std::vector<KeyChord> selectAll;

  bool operator==(const KeybindsConfig&) const = default;
};
