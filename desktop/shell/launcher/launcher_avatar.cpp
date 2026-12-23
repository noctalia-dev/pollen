#include "shell/launcher/launcher_avatar.h"

#include "config/config_service.h"
#include "shell/panel/panel_manager.h"
#include "shell/profile/avatar_path.h"
#include "system/distro_info.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <cmath>

LauncherAvatar::LauncherAvatar(const ConfigService& config, const AccountsService* accounts)
    : m_config(config), m_accounts(accounts) {}

std::unique_ptr<Flex> LauncherAvatar::create(float scale, float size, float fallbackGlyphSize) {
  m_scale = scale;
  auto profile = ui::row({
      .align = FlexAlign::Center,
      .justify = FlexJustify::Center,
      .width = size,
      .height = size,
  });
  profile->addChild(
      ui::image({
          .out = &m_image,
          .fit = ImageFit::Cover,
          .radius = m_config.config().shell.circularAvatar ? size * 0.5F : Style::scaledRadiusLg(scale),
          .width = size,
          .height = size,
          .visible = false,
          .participatesInLayout = false,
      })
  );
  profile->addChild(
      ui::glyph({
          .out = &m_fallback,
          .glyph = "user-circle",
          .glyphSize = fallbackGlyphSize,
          .color = colorSpecFromRole(ColorRole::Primary),
      })
  );
  m_image->setAsyncReadyCallback([this] {
    if (m_image == nullptr || !m_image->hasImage()) {
      return;
    }
    showImage(true);
    PanelManager::instance().requestLayout();
    PanelManager::instance().requestRedraw();
  });
  profile->addChild(
      ui::inputArea({
          .acceptedButtons = 0,
          .tooltip = sessionDisplayName() + "\n" + distroLabel(),
          .width = size,
          .height = size,
          .zIndex = 1,
          .participatesInLayout = false,
      })
  );
  return profile;
}

void LauncherAvatar::sync(Renderer& renderer) {
  if (m_image == nullptr) {
    return;
  }

  if (m_config.config().shell.circularAvatar) {
    m_image->setRadius(m_image->width() * 0.5F);
  } else {
    m_image->setStyleRadius(Style::radiusLg, m_scale);
  }

  const std::string path = shell::avatarDisplayPath(m_accounts, m_config.config());
  if (path.empty() || path != m_path) {
    m_path = path;
    m_image->clear(renderer);
    showImage(false);
  }
  if (path.empty()) {
    return;
  }

  // Centered square at the avatar's display size, drawn pixel-aligned: any resampling makes it look blurry.
  const int targetSize = static_cast<int>(std::round(m_image->width()));
  if (m_image->setSourceFile(renderer, path, {.targetSize = targetSize, .centerSquareCrop = true})) {
    showImage(true);
  }
}

void LauncherAvatar::onClose() {
  m_image = nullptr;
  m_fallback = nullptr;
  m_path.clear();
}

void LauncherAvatar::showImage(bool shown) {
  m_image->setVisible(shown);
  m_image->setParticipatesInLayout(shown);
  m_fallback->setVisible(!shown);
  m_fallback->setParticipatesInLayout(!shown);
}
