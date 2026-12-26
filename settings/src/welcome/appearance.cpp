#include "core/deferred_call.h"
#include "core/files/xdg_data_dirs.h"
#include "ui/controls/image.h"
#include "ui/picker_field.h"
#include "ui/ui_parts.h"
#include "util/file_utils.h"
#include "util/string_utils.h"
#include "welcome/window.h"

#include <algorithm>
#include <filesystem>
#include <unordered_set>

namespace pollen {
  namespace {
    using namespace parts;
    namespace fs = std::filesystem;
    constexpr std::size_t kTiles = 5;

    StringList wallpapers(const StringList& roots, const std::string& current, const std::stop_token& stop) {
      const auto extensions = imageChooserOptions({}, {}).extensions;
      StringList files;
      std::unordered_set<fs::path> seen;
      std::error_code ec;
      if (!current.empty() && !current.starts_with("color:")) {
        seen.insert(fs::canonical(current, ec));
      }
      for (const auto& root : roots) {
        if (stop.stop_requested()) {
          break;
        }
        const auto first = files.size();
        FileUtils::walkDirectoryTree(
            root,
            [&](const fs::directory_entry& entry) {
              return !stop.stop_requested() && !entry.path().filename().string().starts_with('.');
            },
            [&](const fs::directory_entry& entry) {
              const auto& file = entry.path();
              if (stop.stop_requested()
                  || file.filename().string().starts_with('.')
                  || !std::ranges::contains(extensions, StringUtils::toLower(file.extension().string()))
                  || !entry.is_regular_file(ec)) {
                return;
              }
              const auto resolved = fs::canonical(file, ec);
              if (!ec && seen.insert(resolved).second) {
                files.push_back(file.string());
              }
            }
        );
        std::ranges::sort(files.begin() + static_cast<StringList::difference_type>(first), files.end());
      }
      return files;
    }

    void desktopSample(Box& frame, float w, float h) {
      auto bar = box(ColorRole::Surface, w - 24, 18, 8);
      place(*bar, box(ColorRole::Primary, 16, 6, 3), 9, 6);
      for (int i = 0; i < 2; ++i) {
        place(*bar, box(ColorRole::OutlineVariant, 4, 4, 2), 28.F + 8.F * static_cast<float>(i), 7);
      }
      place(*bar, box(ColorRole::OnSurface, 28, 4, 2), w / 2 - 26, 7);
      float right = w - 45;
      for (const auto* glyph : {"battery-3", "volume", "wifi"}) {
        place(*bar, icon(glyph, 12, ColorRole::OnSurface), right, 3);
        right -= 17;
      }
      place(frame, std::move(bar), 12, 9);
      auto dock = box(ColorRole::Surface, 128, 30, Style::radiusXl);
      float x = 8;
      for (const auto* glyph : {"search", "folder", "world", "terminal-2", "settings"}) {
        place(
            *dock, icon(glyph, 16, std::string_view(glyph) == "folder" ? ColorRole::Primary : ColorRole::OnSurface), x,
            7
        );
        x += 24;
      }
      place(frame, std::move(dock), (w - 128) / 2, h - 40);
    }
  } // namespace

  void WelcomeWindow::scanWallpapers() {
    // Pictures is only a starting point for the file chooser. It may contain private photos.
    StringList roots;
    for (const auto* id : {"wallpaper.directory", "wallpaper.directory_light", "wallpaper.directory_dark"}) {
      const auto path = FileUtils::expandUserPath(FileUtils::expandEnvVars(selected(m_model, id)));
      if (path.is_absolute() && !std::ranges::contains(roots, path.string())) {
        roots.push_back(path.string());
      }
    }
    for (const auto& root : xdg_paths::dataDirs()) {
      roots.push_back(root + "/backgrounds");
      roots.push_back(root + "/wallpapers");
    }
    m_scan = std::jthread([this, roots = std::move(roots), current = m_desktop.wallpaper(),
                           pending = std::weak_ptr(m_wallpapers)](const std::stop_token& stop) {
      auto files = wallpapers(roots, current, stop);
      if (files.empty() || stop.stop_requested()) {
        return;
      }
      DeferredCall::callLater([this, pending, files = std::move(files)] mutable {
        if (auto list = pending.lock()) {
          *list = std::move(files);
          if (m_step == Step::Appearance) {
            rebuild();
          }
        }
      });
    });
  }

  void WelcomeWindow::appearance(Flex& content, Renderer& renderer, float width, float height) {
    const auto& current = m_desktop.wallpaper();
    const auto& active = m_wallpaper.empty() ? current : m_wallpaper;
    StringList choices{current};
    if (!m_custom.empty() && m_custom != current) {
      choices.push_back(m_custom);
    }
    for (const auto& path : *m_wallpapers) {
      if (path != current && path != m_custom) {
        choices.push_back(path);
      }
    }

    auto thumbnail = [&](const std::string& path, float w, float h) {
      auto frame = box(ColorRole::SurfaceContainerHigh, w, h, Style::radiusMd);
      if (path.empty()) {
        return frame;
      }
      if (Color color; path.starts_with("color:") && tryParseHexColor(path.substr(6), color)) {
        frame->setFill(color);
      } else {
        auto image = ui::image({.fit = ImageFit::Cover, .styleRadius = Style::radiusMd, .width = w, .height = h});
        image->setAsyncReadyCallback([this] { m_surface.requestLayout(); });
        image->setSourceFile(
            renderer, path, {.targetSize = static_cast<int>(2 * w), .mipmap = true, .symbolicColor = std::nullopt}
        );
        place(*frame, std::move(image), 0, 0);
      }
      return frame;
    };

    auto controls = row(12);
    controls->addChild(text(setting("theme.mode").title(), 14, ColorRole::OnSurface, FontWeight::SemiBold));
    segments(*controls, "theme.mode");
    controls->addChild(ui::spacer());
    controls->addChild(
        button(i18n::tr("settings.welcome.choose"), "folder", [this] { chooseImage(); }, ButtonVariant::Outline)
    );

    constexpr float gap = 6;
    const bool more = choices.size() > kTiles;
    const auto count = std::min(choices.size(), kTiles);
    const float w = (width - (more ? 76.F : 0.F) - gap * static_cast<float>(kTiles - 1)) / static_cast<float>(kTiles);
    const float h = w * .69F;
    // Leave room for the header, controls and optional strip before sizing the desktop preview.
    LayoutConstraints constraints;
    constraints.setExactWidth(width + content.paddingLeft() + content.paddingRight());
    const float heading = content.measure(renderer, constraints).height;
    const float stripHeight = count > 1 ? h + content.gap() : 0.F;
    const float available = height - heading - stripHeight - 2 * content.gap() - Style::controlHeight;
    const float previewHeight = std::clamp(available, 132.F, width * 9 / 16);
    auto preview = thumbnail(active, width, previewHeight);
    if (active.empty()) {
      // Keep the illustration between the miniature bar and dock, even on a short screen.
      const float size = std::min(76.F, previewHeight - 100);
      const float top = (previewHeight - size - 36) / 2;
      auto art = badge(renderer, "photo", ColorRole::SurfaceContainerHigh, size);
      const auto left = (width - art->width()) / 2;
      place(*preview, std::move(art), left, top);
      auto message = text(wallpaperName(), 14, ColorRole::OnSurfaceVariant);
      message->setMinWidth(width);
      message->setTextAlign(TextAlign::Center);
      place(*preview, std::move(message), 0, top + size + 4);
    }
    desktopSample(*preview, width, previewHeight);
    preview->setBorder(kSubtleOutline, Style::borderWidth);
    content.addChild(std::move(preview));

    if (count > 1) {
      auto strip = row(gap);
      strip->setJustify(FlexJustify::Center);
      m_first = std::min(m_first, choices.size() - count);
      if (more) {
        auto prev = button(
            "", "chevron-left",
            [this] {
              m_first -= std::min(kTiles, m_first);
              rebuild();
            },
            ButtonVariant::Ghost, 32
        );
        prev->setEnabled(m_first != 0);
        strip->addChild(std::move(prev));
      }
      for (std::size_t i = m_first; i < m_first + count; i++) {
        const auto& path = choices[i];
        auto tile = box(ColorRole::SurfaceContainer, w, h, Style::radiusMd);
        place(*tile, thumbnail(path, w - 8, h - 8), 4, 4);
        if (path.empty()) {
          place(*tile, icon("photo", 24), (w - 24) / 2, (h - 24) / 2);
        }
        const bool chosen = active == path;
        if (chosen) {
          auto check = box(ColorRole::Primary, 20, 20, 10);
          place(*check, icon("check", 14, ColorRole::OnPrimary), 3, 3);
          place(*tile, std::move(check), w - 28, h - 28);
        }
        addActionOverlay(
            *tile,
            [this, path] {
              m_wallpaper = path == m_desktop.wallpaper() ? std::string{} : path;
              m_error.clear();
              rebuild();
            },
            {.chosen = chosen, .style = kCardStyle}
        );
        strip->addChild(std::move(tile));
      }
      if (more) {
        auto next = button(
            "", "chevron-right",
            [this] {
              m_first += kTiles;
              rebuild();
            },
            ButtonVariant::Ghost, 32
        );
        next->setEnabled(m_first + count < choices.size());
        strip->addChild(std::move(next));
      }
      content.addChild(std::move(strip));
    }
    content.addChild(std::move(controls));
  }

  std::string WelcomeWindow::wallpaperName() const {
    if (!m_wallpaper.empty()) {
      return fs::path(m_wallpaper).filename().string();
    }
    return i18n::tr(m_desktop.wallpaper().empty() ? "settings.welcome.no-wallpaper" : "settings.welcome.current");
  }

  void WelcomeWindow::chooseImage() {
    m_chooser.open(
        imageChooserOptions(i18n::tr("settings.welcome.choose"), FileUtils::defaultPicturesDirectory()),
        [this](const FileChooser::Result& result) {
          if (result.status == FileChooser::Status::Failed) {
            return problem("settings.welcome.image-error");
          }
          if (result.status == FileChooser::Status::Selected) {
            m_custom = result.path.string();
            m_wallpaper = m_custom == m_desktop.wallpaper() ? std::string{} : m_custom;
            m_first = 0;
            m_error.clear();
            rebuild();
          }
        }
    );
  }
} // namespace pollen
