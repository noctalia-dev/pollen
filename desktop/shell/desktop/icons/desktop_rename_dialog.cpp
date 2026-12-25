#include "shell/desktop/icons/desktop_rename_dialog.h"

#include "core/deferred_call.h"
#include "i18n/i18n.h"
#include "notification/notifications.h"
#include "render/render_context.h"
#include "render/render_target.h"
#include "shell/dialog_popup_settings.h"
#include "shell/wayland/layer_shell.h"
#include "shell/wayland/layer_surface.h"
#include "ui/builders.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <glib.h>
#include <utility>

DesktopRenameDialog::DesktopRenameDialog(WaylandConnection& wayland, RenderContext& renderer, ConfigService& config) {
  initializeBase(wayland, dialogPopupSettings(config), renderer, m_hosts);
  m_hosts.registerHost(
      {},
      [this](wl_surface*) {
        m_parent->setLayer(LayerShellLayer::Overlay);
        m_parent->setKeyboardInteractivity(LayerShellKeyboard::Exclusive);
      },
      [this](wl_surface*) {
        m_parent->setKeyboardInteractivity(LayerShellKeyboard::None);
        m_parent->setLayer(LayerShellLayer::Background);
      },
      [this] {
        return LayerPopupParentContext{
            .surface = m_parent->wlSurface(),
            .attach = LayerShell::popupAttach(m_parent->layerSurface()),
            .output = m_output,
            .width = m_parent->width(),
            .height = m_parent->height()
        };
      }
  );
}

DesktopRenameDialog::~DesktopRenameDialog() { destroyPopup(); }

void DesktopRenameDialog::open(
    wl_output* output, LayerSurface& parent, DesktopFile file, std::function<void(const std::filesystem::path&)> renamed
) {
  if (m_busy || isOpen()) {
    return;
  }
  m_file = std::move(file);
  m_renamed = std::move(renamed);
  m_parent = &parent;
  m_output = output;
  const auto scale = uiScale() * std::max(1.0F, renderContext()->textScale());
  const auto width = std::min(parent.width(), static_cast<std::uint32_t>(std::ceil(412 * scale)));
  // The compositor can display the initial popup size before a resize reaches it.
  const auto* info = wayland()->outputs().find(output);
  ScaledRenderer measureRenderer(*renderContext(), info ? info->configuredScale() : 1.0F, textScale());
  m_preparedSheet = buildSheet();
  const auto height = measuredHeight(measureRenderer, static_cast<float>(width) - 2 * contentPadding());
  if (!openPopup(width, height)) {
    m_preparedSheet.reset();
    notify::error("Pollen Desktop", i18n::tr("desktop-menu.rename-failed"), m_file.name);
  }
}

std::unique_ptr<Flex> DesktopRenameDialog::buildSheet() {
  const float scale = uiScale();
  const auto& name = m_file.name;
  auto sheet = ui::column({.out = &m_sheet, .align = FlexAlign::Stretch, .gap = Style::spaceSm * scale});
  sheet->addChild(
      ui::label(
          {.text = i18n::tr("desktop-menu.rename"),
           .font = TextFont{.size = Style::fontSizeBody * scale, .weight = FontWeight::SemiBold},
           .color = colorSpecFromRole(ColorRole::OnSurface)}
      )
  );
  auto field = ui::input(
      {.out = &m_field,
       .value = name,
       .controlHeight = Style::controlHeight * scale,
       .onChange =
           [this](const std::string&) {
             m_field->setInvalid(false);
             m_message->setVisible(false);
           },
       .onSubmit = [this](const std::string&) { submit(); }}
  );
  const auto dot = name.find_last_of('.');
  const bool selectStem = !m_file.directory && !m_file.isLauncher() && dot != std::string::npos && dot > 0;
  field->selectRange(0, selectStem ? dot : name.size());
  sheet->addChild(std::move(field));
  sheet->addChild(
      ui::label(
          {.out = &m_message,
           .font = TextFont{.size = Style::fontSizeCaption * scale},
           .color = colorSpecFromRole(ColorRole::Error),
           .maxLines = 2}
      )
  );
  m_message->setVisible(false);
  sheet->addChild(
      ui::row(
          {.align = FlexAlign::Center, .justify = FlexJustify::End, .gap = Style::spaceSm * scale},
          ui::button(
              {.text = i18n::tr("common.actions.cancel"),
               .controlHeight = Style::controlHeightSm * scale,
               .onClick = [this] { DeferredCall::callLater([this] { cancel(); }); }}
          ),
          ui::button(
              {.text = i18n::tr("desktop-menu.rename"),
               .controlHeight = Style::controlHeightSm * scale,
               .variant = ButtonVariant::Primary,
               .onClick = [this] { submit(); }}
          )
      )
  );
  return sheet;
}

void DesktopRenameDialog::populateContent(Node* content, std::uint32_t, std::uint32_t) {
  content->addChild(m_preparedSheet ? std::move(m_preparedSheet) : buildSheet());
}

std::uint32_t DesktopRenameDialog::measuredHeight(Renderer& renderer, float contentWidth) const {
  LayoutConstraints constraints;
  constraints.setExactWidth(contentWidth);
  const auto size = m_sheet->measure(renderer, constraints);
  return std::min(m_parent->height(), static_cast<std::uint32_t>(std::ceil(size.height + 2 * contentPadding())));
}

void DesktopRenameDialog::layoutSheet(float width, float) {
  const auto target = measuredHeight(renderer(), width);
  if (target != m_surface->height() && m_surface->resize(m_surface->width(), target, false)) {
    syncSceneGeometryFromSurface();
  }
  m_sheet->arrange(renderer(), {.width = width, .height = m_contentNode->height()});
}

InputArea* DesktopRenameDialog::initialFocusArea() { return m_field->inputArea(); }

void DesktopRenameDialog::onSheetClose() {
  m_preparedSheet.reset();
  m_sheet = nullptr;
  m_field = nullptr;
  m_message = nullptr;
  m_parent = nullptr;
}

void DesktopRenameDialog::submit() {
  if (m_busy) {
    return;
  }
  m_busy = true;
  m_worker = std::jthread([this, file = m_file, name = m_field->value()](const std::stop_token& stop) {
    auto result = file.rename(name);
    DeferredCall::callLater([this, stop, result = std::move(result)] {
      if (stop.stop_requested()) {
        return;
      }
      m_busy = false;
      if (result) {
        closeAfterAccept();
        m_renamed(*result);
        return;
      }
      const auto message = result.error() == EEXIST ? i18n::tr("desktop-menu.name-taken")
          : result.error() == EINVAL                ? i18n::tr("desktop-menu.invalid-name")
                                                    : std::string(g_strerror(result.error()));
      if (!isOpen()) {
        notify::error("Pollen Desktop", i18n::tr("desktop-menu.rename-failed"), message);
        return;
      }
      m_message->setText(message);
      m_message->setVisible(true);
      m_field->setInvalid(true);
      inputDispatcher().setFocus(m_field->inputArea());
      requestLayout();
    });
  });
}
