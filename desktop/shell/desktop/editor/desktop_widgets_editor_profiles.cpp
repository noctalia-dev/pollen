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

  enum class ProfileAction { Create, Duplicate, Rename };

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

void DesktopWidgetsEditor::buildProfileControls(OverlaySurface& surface, Node& toolbar) {
  const auto activate = [this](std::string name) {
    m_snapshot.activeProfile = std::move(name);
    clearSelection();
    m_inspectorOpen = false;
    requestLayout();
  };
  const auto& active = m_snapshot.activeProfile;
  const bool editable = active != "default" && !m_base.profiles.contains(active);
  std::vector<std::string> names;
  names.reserve(m_snapshot.profiles.size());
  std::size_t selectedProfile = 0;
  for (const auto& [name, widgets] : m_snapshot.profiles) {
    if (name == active) {
      selectedProfile = names.size();
    }
    names.push_back(name);
  }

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

  toolbar.addChild(
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceSm, .fillWidth = true},
          caption("desktop-widgets.editor.profiles.label"),
          ui::select({
              .options = std::move(names),
              .selectedIndex = selectedProfile,
              .controlHeight = Style::controlHeightSm,
              .horizontalPadding = Style::spaceSm,
              .flexGrow = 1.0F,
              .onSelectionChanged =
                  [this, activate](std::size_t, std::string_view name) {
                    deferEditorMutation([this, activate, name = std::string(name)] {
                      if (m_snapshot.profiles.contains(name)) {
                        activate(name);
                      }
                    });
                  },
          }),
          ui::select({
              .options = std::move(widgets),
              .selectedIndex = selectedWidget,
              .clearSelection = !selectedWidget,
              .placeholder = i18n::tr("desktop-widgets.editor.profiles.widgets"),
              .controlHeight = Style::controlHeightSm,
              .horizontalPadding = Style::spaceSm,
              .notifyOnReselect = true,
              .enabled = !m_snapshot.widgets().empty(),
              .flexGrow = 1.5F,
              .onSelectionChanged = [this, active](std::size_t index, std::string_view) {
                if (m_snapshot.activeProfile != active || index >= m_snapshot.widgets().size()) {
                  return;
                }
                deferEditorMutation([this, active, id = m_snapshot.widgets()[index].id] {
                  if (active == m_snapshot.activeProfile && findWidgetState(id)) {
                    setSingleSelection(id);
                    m_inspectorOpen = true;
                    requestLayout();
                  }
                });
              },
          })
      )
  );

  auto actions = ui::row(
      {.align = FlexAlign::Center, .wrap = surface.surface->width() < 300, .gap = Style::spaceXs, .fillWidth = true}
  );
  auto confirm = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm, .fillWidth = true});
  const auto confirmDeletion = [&surface, actions = actions.get(), confirm = confirm.get()](bool show) {
    actions->setParticipatesInLayout(!show);
    actions->setVisible(!show);
    confirm->setParticipatesInLayout(show);
    confirm->setVisible(show);
    surface.surface->requestLayout();
  };
  confirm->setParticipatesInLayout(false);
  confirm->setVisible(false);
  auto name = ui::input({
      .placeholder = i18n::tr("desktop-widgets.editor.profiles.name"),
      .font = TextFont{.size = Style::fontSizeCaption},
      .controlHeight = Style::controlHeightSm,
      .minLayoutWidth = 90.0F,
      .flexGrow = 1.0F,
  });
  name->setOnChange([this, input = name.get()](const std::string& value) {
    input->setInvalid(!value.empty() && !nameAvailable(m_snapshot, StringUtils::trimView(value)));
  });
  const auto submit = [this, active, activate, input = name.get()](ProfileAction action) {
    auto next = StringUtils::trim(input->value());
    if (!nameAvailable(m_snapshot, next)) {
      input->setInvalid(true);
      return;
    }
    deferEditorMutation([this, active, action, activate, next = std::move(next)] {
      if (active != m_snapshot.activeProfile || m_snapshot.profiles.contains(next)) {
        return;
      }
      switch (action) {
      case ProfileAction::Create:
        m_snapshot.profiles.try_emplace(next);
        break;
      case ProfileAction::Duplicate:
        m_snapshot.profiles.emplace(next, m_snapshot.profile());
        break;
      case ProfileAction::Rename: {
        auto profile = m_snapshot.profiles.extract(active);
        profile.key() = next;
        m_snapshot.profiles.insert(std::move(profile));
        break;
      }
      }
      activate(next);
    });
  };
  name->setOnSubmit([submit](const std::string&) { submit(ProfileAction::Create); });
  actions->addChild(std::move(name));
  const auto addAction = [&](std::string_view glyph, std::string_view key, bool enabled, std::function<void()> click) {
    actions->addChild(
        ui::button({
            .glyph = std::string(glyph),
            .controlHeight = Style::controlHeightSm,
            .enabled = enabled,
            .tooltip = i18n::tr(key),
            .paddingH = Style::spaceSm,
            .onClick = std::move(click),
        })
    );
  };
  addAction("plus", "desktop-widgets.editor.profiles.create", true, [submit] { submit(ProfileAction::Create); });
  addAction("copy-plus", "desktop-widgets.editor.profiles.duplicate", true, [submit] {
    submit(ProfileAction::Duplicate);
  });
  addAction("pencil", "desktop-widgets.editor.profiles.rename", editable, [submit] { submit(ProfileAction::Rename); });
  addAction("trash", "desktop-widgets.editor.profiles.delete", editable, [confirmDeletion] { confirmDeletion(true); });
  confirm->addChild(
      ui::label({
          .text = i18n::tr("desktop-widgets.editor.profiles.confirm", "name", active),
          .font = {.size = Style::fontSizeCaption},
          .minWidth = 0.0F,
          .ellipsize = TextEllipsize::End,
          .flexGrow = 1.0F,
      })
  );
  confirm->addChild(
      ui::button({
          .text = i18n::tr("desktop-widgets.editor.actions.cancel"),
          .controlHeight = Style::controlHeightSm,
          .onClick = [confirmDeletion] { confirmDeletion(false); },
      })
  );
  confirm->addChild(
      ui::button({
          .text = i18n::tr("desktop-widgets.editor.actions.trash"),
          .controlHeight = Style::controlHeightSm,
          .enabled = editable,
          .variant = ButtonVariant::Destructive,
          .onClick = [this, active, activate] {
            deferEditorMutation([this, active, activate] {
              if (active == m_snapshot.activeProfile) {
                m_snapshot.profiles.erase(active);
                activate("default");
              }
            });
          },
      })
  );
  toolbar.addChild(std::move(actions));
  toolbar.addChild(std::move(confirm));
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
  parent.addChild(
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceSm, .fillWidth = true},
          caption("desktop-widgets.editor.placement.output"),
          ui::select({
              .options = std::move(labels),
              .selectedIndex = selected,
              .controlHeight = Style::controlHeightSm,
              .flexGrow = 1.0F,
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
          {.align = FlexAlign::Center, .gap = Style::spaceSm, .fillWidth = true},
          caption("desktop-widgets.editor.placement.anchor"),
          ui::select({
              .options = std::move(anchors),
              .selectedIndex = static_cast<std::size_t>(state.anchor),
              .controlHeight = Style::controlHeightSm,
              .enabled = current != nullptr,
              .flexGrow = 1.0F,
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
