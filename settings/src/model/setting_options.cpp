#include "model/setting_options.h"

#include "i18n/i18n.h"
#include "model/model.h"
#include "pollen-desktop-ipc/recording.h"

#include <algorithm>
#include <iterator>
#include <ranges>

namespace pollen {
  SettingOptions settingOptions(const Model& model, const Setting& s, const desktop::ipc::RecordingInputs& inputs) {
    auto choices = s.source == ChoiceSource::DisplayModes ? model.displayChoices(s)
        : s.source == ChoiceSource::Palettes              ? model.palettes
                                                          : s.choices;
    if (s.source == ChoiceSource::AnimationCurves) {
      for (const auto& name : model.animationCurves) {
        if (!std::ranges::contains(choices, name)) {
          choices.push_back(name);
        }
      }
    }
    if (model.editingRule(s) && !s.alwaysInRule && (choices.front() == "Any" || choices.front() == "Inherit")) {
      choices.erase(choices.begin());
    }
    if (s.source == ChoiceSource::RecordingInputs) {
      for (const auto& name : std::views::keys(inputs)) {
        choices.push_back(name);
      }
    }
    if (s.source == ChoiceSource::Outputs) {
      for (auto& name : model.outputNames()) {
        if (!std::ranges::contains(choices, name)) {
          choices.push_back(std::move(name));
        }
      }
    }
    std::string_view current = std::get<std::string>(model.get(s));
    if (s.source == ChoiceSource::RecordingVideoCodecs) {
      namespace rec = desktop::ipc::recording;
      const auto& format =
          std::get<std::string>(model.get(std::string("shell.") + rec::section + "." + rec::container));
      std::erase_if(choices, [&](const auto& codec) { return !rec::supportsVideoCodec(format, codec); });
      if (!rec::supportsVideoCodec(format, current)) {
        current = std::get<std::string>(s.initial);
      }
    }
    if (!std::ranges::contains(choices, current)) {
      choices.emplace_back(current);
    }
    const auto index = static_cast<std::size_t>(std::ranges::find(choices, current) - choices.begin());
    StringList labels;
    switch (s.source) {
    case ChoiceSource::Languages:
      for (const auto& lang : s.choices) {
        labels.push_back(
            lang.empty() ? i18n::tr("settings.options.system-language") : i18n::tr("settings.languages." + lang)
        );
      }
      break;
    case ChoiceSource::RecordingInputs:
      for (const auto& name : choices) {
        if (name.empty()) {
          labels.push_back(i18n::tr("settings.options.system-default"));
        } else if (auto it = inputs.find(name); it != inputs.end()) {
          labels.push_back(it->second);
        } else {
          labels.push_back(i18n::tr("settings.options.recording-unavailable") + " · " + name);
        }
      }
      break;
    case ChoiceSource::SoundThemes:
      for (const auto& id : s.choices) {
        labels.push_back(soundThemes().at(id));
      }
      break;
    case ChoiceSource::Palettes:
    case ChoiceSource::Verbatim:
      labels = choices;
      break;
    default:
      if (s.widget) {
        labels = s.widget->labels;
        labels.insert(labels.end(), choices.begin() + std::ssize(labels), choices.end());
      } else if (s.choiceLabelKeys.empty()) {
        labels = optionLabels(choices);
      } else {
        for (const auto& choice : choices) {
          const auto i = static_cast<std::size_t>(std::ranges::find(s.choices, choice) - s.choices.begin());
          labels.push_back(i18n::tr(s.choiceLabelKeys.at(i)));
        }
      }
    }
    if (s.source == ChoiceSource::Outputs && !choices.empty() && choices.front().empty()) {
      labels.front() = optionLabel("Automatic");
    }
    if (s.alwaysInRule && choices.front() == "Inherit") {
      labels.front() = i18n::tr("settings.rules.unchanged");
    }
    if (s.effects & Effect::KeybindModifier) {
      for (std::size_t i = 0; i < choices.size(); ++i) {
        const auto count = model.keybinds.overlaps(choices[i]).size();
        if (count) {
          labels[i] += " · " + i18n::trp("settings.keybinds.overlap-option", static_cast<long>(count));
        }
      }
    }
    return {std::move(choices), std::move(labels), index};
  }
} // namespace pollen
