#include "config/schema/config_schema.h"
#include "i18n/i18n.h"
#include "shell/desktop/desktop_widget_layout.h"
#include "shell/desktop/desktop_widget_settings_registry.h"
#include "shell/desktop/editor/desktop_widgets_editor.h"
#include "ui/builders.h"
#include "util/string_utils.h"

#include <algorithm>
#include <utility>

namespace {

  bool nameAvailable(const DesktopWidgetsConfig& draft, std::string_view name) {
    return pollen::desktop::config::schema::validDesktopWidgetName(name) && !draft.profiles.contains(name);
  }

  std::unique_ptr<Label> caption(std::string_view key) {
    return ui::label({.text = i18n::tr(key), .font = {.size = Style::fontSizeCaption}});
  }

  std::string outputLabel(std::string_view binding, bool port) {
    return port ? i18n::tr("desktop-widgets.editor.placement.port", "name", binding) : std::string(binding);
  }

} // namespace

void DesktopWidgetsEditor::buildWidgetChooser(OverlaySurface& surface, Node& menu) {
  std::vector<std::string> widgets;
  widgets.reserve(m_snapshot.widgets().size());
  std::optional<std::size_t> selectedWidget;
  for (const auto& widget : m_snapshot.widgets()) {
    if (widget.id == m_selectedWidgetId) {
      selectedWidget = widgets.size();
    }
    auto label = desktop_settings::desktopWidgetTypeLabel(widget.type) + " (" + widget.id + ")";
    if (desktop_widgets::resolveStateOutput(*m_wayland, widget) == nullptr) {
      label = i18n::tr("desktop-widgets.editor.placement.unavailable", "name", label);
    }
    widgets.push_back(std::move(label));
  }

  menu.addChild(
      ui::select({
          .options = std::move(widgets),
          .selectedIndex = selectedWidget,
          .clearSelection = !selectedWidget,
          .placeholder = i18n::tr("desktop-widgets.editor.profiles.widgets"),
          .controlHeight = Style::controlHeightSm,
          .horizontalPadding = Style::spaceSm,
          .notifyOnReselect = true,
          .enabled = !m_snapshot.widgets().empty(),
          .width = menu.width() - 2 * Style::spaceMd,
          .onSelectionChanged = [this, &surface,
                                 active = m_snapshot.activeProfile](std::size_t index, std::string_view) {
            if (m_snapshot.activeProfile != active || index >= m_snapshot.widgets().size()) {
              return;
            }
            surface.setToolbarMenu(ToolbarMenu::Closed);
            deferEditorMutation([this, active, id = m_snapshot.widgets()[index].id] {
              if (active == m_snapshot.activeProfile && findWidgetState(id)) {
                setSingleSelection(id);
                m_inspectorOpen = true;
                requestLayout();
              }
            });
          },
      })
  );
}

void DesktopWidgetsEditor::buildProfileControls(OverlaySurface& surface, Node& menu) {
  const auto activate = [this](std::string name) {
    m_snapshot.activeProfile = std::move(name);
    for (auto& overlay : m_surfaces) {
      overlay->toolbarMenu = ToolbarMenu::Closed;
    }
    clearSelection();
    m_inspectorOpen = false;
    requestLayout();
  };
  const auto& active = m_snapshot.activeProfile;
  const bool editable = active != "default" && !m_base.profiles.contains(active);
  const auto action = surface.toolbarMenu;
  constexpr float height = Style::controlHeightSm;
  auto actions = ui::row(
      {.align = FlexAlign::Center,
       .justify = FlexJustify::Center,
       .wrap = true,
       .gap = Style::spaceXs,
       .fillWidth = true}
  );
  if (action == ToolbarMenu::Profiles) {
    menu.addChild(caption("desktop-widgets.editor.profiles.label"));
    const auto add = [&](const char* glyph, const char* key, ToolbarMenu target, bool enabled) {
      actions->addChild(
          ui::button(
              {.glyph = glyph,
               .controlHeight = height,
               .enabled = enabled,
               .tooltip = i18n::tr(key),
               .onClick = [&surface, target] { surface.setToolbarMenu(target); }}
          )
      );
    };
    add("plus", "desktop-widgets.editor.profiles.create", ToolbarMenu::Create, true);
    add("copy-plus", "desktop-widgets.editor.profiles.duplicate", ToolbarMenu::Duplicate, true);
    add("pencil", "desktop-widgets.editor.profiles.rename", ToolbarMenu::Rename, editable);
    add("trash", "desktop-widgets.editor.profiles.delete", ToolbarMenu::Delete, editable);
    menu.addChild(std::move(actions));
    for (const auto& [name, profile] : m_snapshot.profiles) {
      menu.addChild(
          ui::button(
              {.text = name,
               .controlHeight = height,
               .selected = name == active,
               .tooltip = name,
               .maxWidth = menu.width() - 2 * Style::spaceMd,
               .onClick = [this, &surface, name, activate] {
                 if (name == m_snapshot.activeProfile) {
                   surface.setToolbarMenu(ToolbarMenu::Closed);
                 } else {
                   activate(name);
                 }
               }}
          )
      );
    }
    return;
  }

  actions->addChild(
      ui::button(
          {.text = i18n::tr("desktop-widgets.editor.actions.cancel"), .controlHeight = height, .onClick = [&surface] {
             surface.setToolbarMenu(ToolbarMenu::Profiles);
           }}
      )
  );
  if (action == ToolbarMenu::Delete) {
    menu.addChild(
        ui::label(
            {.text = i18n::tr("desktop-widgets.editor.profiles.confirm", "name", active),
             .maxWidth = menu.width() - 2 * Style::spaceMd,
             .maxLines = 3,
             .ellipsize = TextEllipsize::End,
             .configure = [active](Label& label) { label.setTooltip(active); }}
        )
    );
    actions->addChild(
        ui::button(
            {.text = i18n::tr("desktop-widgets.editor.actions.trash"),
             .controlHeight = height,
             .enabled = editable,
             .variant = ButtonVariant::Destructive,
             .onClick = [this, active, activate] {
               if (active == m_snapshot.activeProfile) {
                 m_snapshot.profiles.erase(active);
                 activate("default");
               }
             }}
        )
    );
    menu.addChild(std::move(actions));
    return;
  }
  const auto* const key = action == ToolbarMenu::Create ? "desktop-widgets.editor.profiles.create"
      : action == ToolbarMenu::Duplicate                ? "desktop-widgets.editor.profiles.duplicate"
                                                        : "desktop-widgets.editor.profiles.rename";
  menu.addChild(caption(key));
  auto name = ui::input({
      .placeholder = i18n::tr("desktop-widgets.editor.profiles.name"),
      .font = TextFont{.size = Style::fontSizeCaption},
      .controlHeight = Style::controlHeightSm,
      .minLayoutWidth = 90.0F,
  });
  name->setOnChange([this, input = name.get()](const std::string& value) {
    input->setInvalid(!value.empty() && !nameAvailable(m_snapshot, StringUtils::trimView(value)));
  });
  surface.profileNameFocus = name->inputArea();
  const auto submit = [this, active, activate, input = name.get(), action] {
    auto next = StringUtils::trim(input->value());
    if (!nameAvailable(m_snapshot, next)) {
      input->setInvalid(true);
      return;
    }
    deferEditorMutation([this, active, action, activate, next = std::move(next)] {
      if (active != m_snapshot.activeProfile || m_snapshot.profiles.contains(next)) {
        return;
      }
      if (action == ToolbarMenu::Create) {
        m_snapshot.profiles.try_emplace(next);
      } else if (action == ToolbarMenu::Duplicate) {
        m_snapshot.profiles.emplace(next, m_snapshot.profile());
      } else {
        auto profile = m_snapshot.profiles.extract(active);
        profile.key() = next;
        m_snapshot.profiles.insert(std::move(profile));
      }
      activate(next);
    });
  };
  name->setOnSubmit([submit](const std::string&) { submit(); });
  menu.addChild(std::move(name));
  actions->addChild(
      ui::button(
          {.glyph = "check",
           .controlHeight = height,
           .variant = ButtonVariant::Primary,
           .tooltip = i18n::tr(key),
           .onClick = submit}
      )
  );
  menu.addChild(std::move(actions));
}

void DesktopWidgetsEditor::buildPlacementControls(OverlaySurface&, Node& parent, const DesktopWidgetState& state) {
  const auto& outputs = m_wayland->outputs();
  const auto* current = desktop_widgets::resolveStateOutput(*m_wayland, state);
  std::vector<std::string> labels;
  std::vector<std::string> bindings;
  std::optional<std::size_t> selected;
  for (const auto& output : outputs) {
    if (!desktop_widgets::usableOutput(output)) {
      continue;
    }
    auto binding = desktop_widgets::outputBinding(outputs, output);
    if (binding.empty()) {
      continue;
    }
    const bool port = desktop_widgets::isPortBinding(binding, output);
    if (&output == current && desktop_widgets::isPortBinding(state.outputName, output) == port) {
      selected = labels.size();
    }
    labels.push_back(outputLabel(binding, port));
    bindings.push_back(std::move(binding));
  }
  // A saved port binding stays explicit even after the monitor supplies its identity.
  if (!selected) {
    selected = labels.size();
    labels.push_back(
        current ? outputLabel(state.outputName, true)
                : i18n::tr("desktop-widgets.editor.placement.unavailable", "name", state.outputName)
    );
    bindings.push_back(state.outputName);
  }
  auto display = caption("desktop-widgets.editor.placement.output");
  display->setTooltip(labels.at(*selected));
  parent.addChild(
      ui::row(
          {.align = FlexAlign::Center, .justify = FlexJustify::SpaceBetween, .gap = Style::spaceSm, .fillWidth = true},
          std::move(display),
          ui::select({
              .options = std::move(labels),
              .selectedIndex = selected,
              .fontSize = Style::fontSizeCaption,
              .controlHeight = Style::controlHeightSm,
              .width = 210.0F,
              .onSelectionChanged = [this, profile = m_snapshot.activeProfile, id = state.id,
                                     bindings = std::move(bindings)](std::size_t index, std::string_view) {
                deferEditorMutation([this, profile, id, binding = bindings.at(index)] {
                  auto* widget = findWidgetState(id);
                  if (profile != m_snapshot.activeProfile || !widget || widget->outputName == binding) {
                    return;
                  }
                  if (const auto* output = desktop_widgets::selectOutput(m_wayland->outputs(), binding).output) {
                    widget->outputName = binding;
                    desktop_widgets::ensureCanvas(m_snapshot.profile(), *widget, *output);
                    requestLayout();
                  }
                });
              },
          })
      )
  );

  std::vector<std::string> anchors;
  anchors.reserve(std::size(kDesktopWidgetAnchors));
  for (const auto& option : kDesktopWidgetAnchors) {
    anchors.push_back(i18n::tr(option.labelKey));
  }
  parent.addChild(
      ui::row(
          {.align = FlexAlign::Center, .justify = FlexJustify::SpaceBetween, .gap = Style::spaceSm, .fillWidth = true},
          caption("desktop-widgets.editor.placement.anchor"),
          ui::select({
              .options = std::move(anchors),
              .selectedIndex = static_cast<std::size_t>(state.anchor),
              .fontSize = Style::fontSizeCaption,
              .controlHeight = Style::controlHeightSm,
              .enabled = current != nullptr,
              .width = 140.0F,
              .onSelectionChanged = [this, profile = m_snapshot.activeProfile,
                                     id = state.id](std::size_t index, std::string_view) {
                deferEditorMutation([this, profile, id, index] {
                  if (m_snapshot.activeProfile != profile) {
                    return;
                  }
                  auto* widget = findWidgetState(id);
                  const auto* view = findView(id);
                  const auto* output = widget ? desktop_widgets::resolveStateOutput(*m_wayland, *widget) : nullptr;
                  if (output && view) {
                    const auto previous = static_cast<std::size_t>(widget->anchor);
                    if (previous == index) {
                      return;
                    }
                    desktop_widgets::ensureCanvas(m_snapshot.profile(), *widget, *output);
                    widget->anchor = kDesktopWidgetAnchors[index].value;
                    desktop_widgets::placeWidget(
                        *widget, *output, view->intrinsicWidth, view->intrinsicHeight, view->cx, view->cy, false,
                        previous % 3 != index % 3, previous / 3 != index / 3, view->canvasScale
                    );
                  }
                  requestLayout();
                });
              },
          })
      )
  );
}
