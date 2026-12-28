#pragma once

#include "i18n/i18n.h"
#include "model/model.h"
#include "ui/action_overlay.h"
#include "ui/builders.h"
#include "ui/item_state.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

class DragDropController;
class DropZone;

namespace pollen::parts {
  enum class ReorderKind { Bar, Home };
  struct ReorderLane {
    DragDropController& controller;
    ReorderKind kind;
    std::string key;
    bool enabled;
  };
  // A chip dropped at another place.
  struct ReorderMove {
    ReorderKind kind;
    std::string source;
    std::size_t from;
    std::string destination;
    std::size_t to;
  };
  // Reads what the drag controller reports about a drop.
  std::optional<ReorderMove> reorderMove(std::string_view callback, std::string_view payload, std::string_view target);
  std::unique_ptr<DropZone>
  insertionZone(const ReorderLane& lane, std::size_t index, float width, float height, float slop);
  std::unique_ptr<Flex> reorderChip(
      const ReorderLane& lane, std::size_t index, float width, float height, FlexDirection axis, std::string_view glyph,
      std::string_view label, std::string_view tooltip, std::function<void()> onClick,
      std::vector<std::unique_ptr<Button>> actions
  );

  struct DisplayDrag {
    std::function<bool()> precise;
    std::function<void(std::optional<DisplayPosition>)> onPosition;
  };
  std::unique_ptr<Box>
  displayMap(Model& model, float width, bool editable, std::function<void()> onChange, DisplayDrag drag = {});
  std::unique_ptr<Flex> sliderControl(
      const Setting& field, bool active, const std::function<int()>& read, const std::function<bool(int)>& write,
      const std::function<void()>& onCommit
  );
  std::unique_ptr<Flex> sliderControl(
      Model& model, const Setting& field, bool active, const std::function<void()>& onChange,
      const std::function<void()>& onCommit = {}
  );
  inline auto text(
      std::string_view content, float size = Style::fontSizeBody, ColorRole role = ColorRole::OnSurface,
      FontWeight weight = FontWeight::Normal, int lines = 1
  ) {
    return ui::label(
        {.text = std::string(content),
         .font = {.size = size, .weight = weight},
         .color = colorSpecFromRole(role),
         .maxLines = lines}
    );
  }
  inline auto icon(std::string_view name, float size = Style::fontSizeHeader, ColorRole role = ColorRole::Primary) {
    return ui::glyph({.glyph = std::string(name), .glyphSize = size, .color = colorSpecFromRole(role)});
  }
  inline auto column(float gap = Style::spaceSm) { return ui::column({.align = FlexAlign::Stretch, .gap = gap}); }
  inline auto row(float gap = Style::spaceSm) { return ui::row({.align = FlexAlign::Center, .gap = gap}); }
  // Blend against the card fill so the pane behind it can't wash out the stroke.
  inline constexpr ColorSpec kSubtleOutline{
      .role = ColorRole::SurfaceContainerLow, .tint = ColorRole::OutlineVariant, .tintAmount = 0.16F
  };
  inline constexpr ItemStyle kCardStyle{
      .restFill = {.role = ColorRole::SurfaceContainerLow}, .restBorder = kSubtleOutline
  };
  inline auto card(float padding = Style::spaceLg, float gap = Style::spaceSm) {
    return ui::column({
        .align = FlexAlign::Stretch,
        .gap = gap,
        .padding = padding,
        .fill = kCardStyle.restFill,
        .styleRadius = Style::radiusLg,
        .border = kCardStyle.restBorder,
        .borderWidth = Style::borderWidth,
    });
  }
  // Names a section. It goes above the section's card, never inside it.
  inline auto sectionTitle(std::string_view title) {
    return text(title, Style::fontSizeTitle, ColorRole::OnSurface, FontWeight::SemiBold);
  }
  // A note that has nothing to set.
  inline auto infoBox(std::string_view message) {
    auto box = ui::row({
        .align = FlexAlign::Center,
        .gap = Style::spaceSm,
        .padding = Style::spaceMd,
        .fill = colorSpecFromRole(ColorRole::SurfaceContainer),
        .styleRadius = Style::radiusLg,
    });
    box->addChild(icon("info-circle", Style::fontSizeTitle, ColorRole::OnSurfaceVariant));
    auto label = text(message, Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
    label->setFlexGrow(1);
    box->addChild(std::move(label));
    return box;
  }
  // Shared by every row of a card, so mixed rows keep one rhythm.
  inline void padRow(Flex& line) {
    line.setPadding(Style::spaceSm, Style::spaceMd);
    line.setMinHeight(52);
  }
  // A card row that opens another surface or page.
  inline auto linkRow(std::unique_ptr<Node> leading, std::string_view label, std::function<void()> open) {
    auto title = text(label, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold);
    title->setFlexGrow(1);
    auto chevron = icon("chevron-right", Style::fontSizeTitle);
    ActionOverlayOptions options{.style = {}, .parts = {{title.get()}, {chevron.get(), ColorRole::OnSurfaceVariant}}};
    auto line = row(Style::spaceMd);
    padRow(*line);
    // Follows the card's corners, 3 px inside them.
    line->setRadius(std::max(0.0F, Style::scaledRadiusLg() - 3));
    if (leading) {
      line->addChild(std::move(leading));
    }
    line->addChild(std::move(title));
    line->addChild(std::move(chevron));
    return ui::actionItem(std::move(line), std::move(open), std::move(options));
  }

  inline std::unique_ptr<ui::ActionItem> choiceCard(
      std::string_view glyphName, std::string_view name, std::string_view summary, bool chosen,
      std::function<void()> select
  ) {
    auto tile = row(Style::spaceMd);
    tile->setFlexGrow(1);
    tile->setPadding(Style::spaceSm, Style::spaceMd);
    tile->setStyleRadius(Style::radiusMd);
    auto glyph = icon(glyphName);
    auto title = text(name, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold);
    title->setEllipsize(TextEllipsize::End);
    auto detail = text(summary, Style::fontSizeCaption, ColorRole::OnSurfaceVariant);
    detail->setEllipsize(TextEllipsize::End);
    ActionOverlayOptions options{
        .chosen = chosen,
        .style = kCardStyle,
        .parts = {
            {glyph.get(), ColorRole::OnSurfaceVariant}, {title.get()}, {detail.get(), ColorRole::OnSurfaceVariant}
        }
    };
    auto copy = column(Style::spaceXs);
    copy->setFlexGrow(1);
    copy->addChild(std::move(title));
    copy->addChild(std::move(detail));
    tile->addChild(std::move(glyph));
    tile->addChild(std::move(copy));
    if (chosen) {
      auto check = icon("check", Style::fontSizeTitle);
      options.parts.push_back({check.get()});
      tile->addChild(std::move(check));
    }
    return ui::actionItem(std::move(tile), std::move(select), std::move(options));
  }

  template <class MakeCard>
  void addChoiceRows(Flex& parent, float width, std::size_t count, MakeCard makeCard, bool singleColumn = false) {
    const auto columns =
        singleColumn ? 1U : static_cast<std::size_t>(std::clamp(width / (Style::fontSizeBody * 15), 1.F, 3.F));
    for (std::size_t start = 0; start < count; start += columns) {
      auto band = row();
      for (auto i = start; i < std::min(start + columns, count); ++i) {
        band->addChild(makeCard(i));
      }
      parent.addChild(std::move(band));
    }
  }

  inline std::unique_ptr<Flex> workspaceOutputs(Model& model, float width, const std::function<void()>& onChange) {
    auto section = column();
    const auto& monitors = model.monitors();
    if (monitors.empty()) {
      section->addChild(infoBox(i18n::tr("settings.displays.empty")));
      return section;
    }
    section->addChild(sectionTitle(i18n::tr("settings.displays.connected")));
    const auto& mode = setting("output.workspaces");
    addChoiceRows(*section, width, monitors.size(), [&](std::size_t i) {
      const auto& name = monitors[i].name;
      auto summary = optionLabel(std::get<std::string>(model.outputValueAt(mode, i)));
      if (!model.displayEnabled(i)) {
        summary += " · " + i18n::tr("settings.options.off");
      }
      auto item = choiceCard("device-desktop", name, summary, model.workspaceOutput() == i, [&model, i, onChange] {
        if (model.workspaceOutput() != i) {
          model.selectWorkspaceOutput(i);
          onChange();
        }
      });
      item->setTabFocusKey("workspace-output-" + name);
      return item;
    });
    return section;
  }

  inline Flex& optionGroup(
      Flex& content, std::string_view title, std::string_view hint = {}, std::unique_ptr<Node> action = nullptr,
      std::unique_ptr<Node> reset = nullptr
  ) {
    auto section = column(Style::spaceSm);
    if (action || reset) {
      auto heading = row();
      heading->setMinHeight(Style::controlHeightSm);
      heading->addChild(sectionTitle(title));
      if (reset) {
        heading->addChild(std::move(reset));
      }
      heading->addChild(ui::spacer());
      if (action) {
        heading->addChild(std::move(action));
      }
      section->addChild(std::move(heading));
    } else if (!title.empty()) {
      section->addChild(sectionTitle(title));
    }
    if (!hint.empty()) {
      section->addChild(text(hint, Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0));
    }
    auto group = card(3, 0);
    auto& result = *group;
    section->addChild(std::move(group));
    content.addChild(std::move(section));
    return result;
  }
  // A group inside a card that already has a section title: a divider and a quiet label instead of a card of its own.
  inline Flex& subgroup(Flex& content, std::string_view title) {
    auto group = column(0);
    auto top = column(Style::spaceMd);
    top->setPadding(Style::spaceSm, Style::spaceMd, 0, Style::spaceMd);
    top->addChild(
        ui::separator(
            {.color =
                 ColorSpec{
                     .role = ColorRole::SurfaceContainerLow, .tint = ColorRole::OutlineVariant, .tintAmount = 0.4F
                 },
             .thickness = Style::borderWidth,
             .gradientEdges = false}
        )
    );
    if (!title.empty()) {
      top->addChild(text(title, Style::fontSizeCaption, ColorRole::Primary, FontWeight::SemiBold));
    }
    group->addChild(std::move(top));
    auto& result = *group;
    content.addChild(std::move(group));
    return result;
  }
  inline auto button(
      std::string_view title, std::string_view glyph, std::function<void()> fn,
      ButtonVariant variant = ButtonVariant::Ghost, float height = Style::controlHeight
  ) {
    ui::ButtonProps props{
        .controlHeight = height, .variant = variant, .styleRadius = Style::radiusMd, .onClick = std::move(fn)
    };
    if (!title.empty()) {
      props.text = title;
      props.font = TextFont{.size = Style::fontSizeBody};
    } else {
      // Setting the font size creates a label whose gap shifts a lone glyph off center.
      props.padding = 0;
      props.width = height;
      props.height = height;
    }
    if (!glyph.empty()) {
      props.glyph = glyph;
      props.glyphSize = title.empty() ? 18 : 14;
    }
    auto control = ui::button(std::move(props));
    control->setTabStop(true);
    return control;
  }
  // Every reset in Settings: an icon beside the name of what it resets, shown only when there is something to reset.
  inline auto resetButton(std::string_view name, std::string focusKey, std::function<void()> fn) {
    auto control = button("", "refresh", std::move(fn), ButtonVariant::Ghost, Style::controlHeightSm);
    control->setTooltip(i18n::tr("settings.window.reset", "name", name));
    control->inputArea()->setTabFocusKey(std::move(focusKey));
    return control;
  }
  // The one style for buttons that add an entry to a list or section.
  inline auto addButton(std::string_view title, std::function<void()> fn) {
    return button(title, "plus", std::move(fn), ButtonVariant::Outline, Style::controlHeightSm);
  }
  // Any number of options can be on at once; ui::segmented covers exclusive choices.
  inline auto toggleChoices(const Model& model, const Setting& field, const std::function<void(StringList)>& onChange) {
    auto group = ui::row({.align = FlexAlign::Center, .wrap = true, .gap = Style::spaceXs, .fillWidth = true});
    const auto& stored = std::get<StringList>(model.get(field));
    const bool displays = field.source == ChoiceSource::Outputs;
    auto options = displays ? model.outputNames() : field.id == "plugins.source" ? model.pluginSources : field.choices;
    if (displays) {
      // The config can also name a disconnected display, or match one by its make or model.
      std::ranges::copy_if(stored, std::back_inserter(options), [connected = options](const auto& name) {
        return !std::ranges::contains(connected, name);
      });
    }
    for (const auto& option : options) {
      auto item = button(optionLabel(option), {}, {}, ButtonVariant::Outline, Style::controlHeightSm);
      item->setFontSize(Style::fontSizeCaption);
      item->setSelected(std::ranges::contains(stored, option));
      // Clearing the last display would show the pop-up on all of them.
      item->setEnabled(!displays || stored.size() != 1 || stored.front() != option);
      item->setOnClick([&model, &field, options, option, onChange, ptr = item.get()] {
        ptr->setSelected(!ptr->selected());
        const auto& current = std::get<StringList>(model.get(field));
        StringList next;
        for (const auto& value : options) {
          if (std::ranges::contains(current, value) != (value == option)) {
            next.push_back(value);
          }
        }
        onChange(std::move(next));
      });
      group->addChild(std::move(item));
    }
    return group;
  }
  inline auto box(ColorRole role, float w, float h, float radius = 0) {
    return ui::box({.fill = colorSpecFromRole(role), .styleRadius = radius, .width = w, .height = h});
  }
  template <class T> T* place(Node& parent, std::unique_ptr<T> child, float x, float y) {
    child->setPosition(x, y);
    auto* ptr = child.get();
    parent.addChild(std::move(child));
    return ptr;
  }
  // A solid line above a footer.
  inline auto dividerLine(float width) {
    return ui::separator({
        .color = colorSpecFromRole(ColorRole::OutlineVariant),
        .gradientEdges = false,
        .width = width,
        .height = Style::borderWidth,
    });
  }
  inline std::string selected(const Model& m, std::string_view id) { return std::get<std::string>(m.get(id)); }
  inline bool enabled(const Model& m, std::string_view id) { return std::get<bool>(m.get(id)); }
  inline bool alwaysExpanded(const Model& m) { return enabled(m, "shell.settings_always_expanded"); }
  inline std::unique_ptr<Flex>
  copyBlock(std::string_view title, std::string_view subtitle, float titleSize = Style::fontSizeTitle) {
    auto copy = column(Style::spaceXs);
    copy->addChild(text(title, titleSize, ColorRole::OnSurface, FontWeight::SemiBold, 0));
    if (!subtitle.empty()) {
      copy->addChild(text(subtitle, Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0));
    }
    copy->setFlexGrow(1);
    return copy;
  }

  // The heading of a page, with an optional reset beside its title.
  inline std::unique_ptr<Flex> pageHeading(
      std::string_view eyebrow, std::string_view title, std::string_view subtitle, std::unique_ptr<Node> reset = nullptr
  ) {
    auto heading = column(Style::spaceSm);
    if (!eyebrow.empty()) {
      heading->addChild(text(eyebrow, Style::fontSizeMini, ColorRole::Primary, FontWeight::SemiBold));
    }
    auto titleRow = row();
    titleRow->addChild(text(title, Style::fontSizeHeader * 1.45F, ColorRole::OnSurface, FontWeight::SemiBold, 0));
    if (reset) {
      titleRow->addChild(std::move(reset));
    }
    heading->addChild(std::move(titleRow));
    if (!subtitle.empty()) {
      heading->addChild(text(subtitle, Style::fontSizeBody, ColorRole::OnSurfaceVariant, FontWeight::Normal, 3));
    }
    return heading;
  }

  inline auto fieldRow(std::string_view title, std::string_view hint = {}) {
    auto line = row(Style::spaceMd);
    padRow(*line);
    line->addChild(copyBlock(title, hint, Style::fontSizeBody));
    return line;
  }

  inline void textField(Flex& group, const char* key, std::string& value, float width, std::string_view hint = {}) {
    auto field = fieldRow(i18n::tr(key), hint);
    auto input = ui::input({
        .value = value,
        .width = width,
        .height = Style::controlHeight,
        .onChange = [&value](const std::string& text) { value = text; },
    });
    input->inputArea()->setTabFocusKey(key);
    field->addChild(std::move(input));
    group.addChild(std::move(field));
  }
} // namespace pollen::parts
