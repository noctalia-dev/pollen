#pragma once

#include <memory>
#include <string>

class AccountsService;
class ConfigService;
class Flex;
class Glyph;
class Image;
class Renderer;

// The user's picture with a symbol in its place until one is loaded. Hovering names the user and the system.
class LauncherAvatar {
public:
  LauncherAvatar(const ConfigService& config, const AccountsService* accounts);

  std::unique_ptr<Flex> create(float scale, float size, float fallbackGlyphSize);
  // Follows the configured picture. Needs create() first.
  void sync(Renderer& renderer);
  // The scene is about to be destroyed.
  void onClose();

private:
  void showImage(bool shown);

  const ConfigService& m_config;
  const AccountsService* m_accounts;
  float m_scale = 1.0F;
  Image* m_image = nullptr;
  Glyph* m_fallback = nullptr;
  std::string m_path;
};
