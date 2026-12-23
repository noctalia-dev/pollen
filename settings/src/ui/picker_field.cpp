#include "ui/picker_field.h"

#include "catalog/catalog.h"
#include "render/text/glyph_registry.h"
#include "ui/controls/input.h"
#include "ui/ui_parts.h"
#include "util/file_utils.h"

#include <filesystem>
#include <glib.h>
#include <unistd.h>

namespace pollen::parts {
  namespace fs = std::filesystem;

  std::unique_ptr<Node> pickerField(
      const Setting& field, const std::string& value, float width, bool active,
      std::function<void(const std::string&)> apply, std::function<void()> pick
  ) {
    auto controls = row(Style::spaceSm);
    controls->addChild(
        ui::input({
            .value = value,
            .placeholder = i18n::tr(
                field.glyph                             ? "settings.picker.glyph.name"
                    : field.path == PathKind::Directory ? "settings.picker.folder-path"
                                                        : "settings.picker.file-path"
            ),
            .font = TextFont{.size = Style::fontSizeCaption},
            .enabled = active,
            .width = width - Style::controlHeight - Style::spaceSm,
            .height = Style::controlHeight,
            .onSubmit = std::move(apply),
            .submitOnFocusLoss = true,
            .configure = [&field](Input& control) {
              control.inputArea()->setTabFocusKey(field.id);
              control.setSubmitOnEnter(true);
            },
        })
    );
    const std::string mark = !field.glyph ? "folder" : GlyphRegistry::contains(value) ? value : "apps";
    auto open = button("", mark, std::move(pick), ButtonVariant::Outline);
    open->inputArea()->setTabFocusKey(field.id + ".pick");
    open->setTooltip(i18n::tr(field.glyph ? "settings.picker.glyph.browse" : "settings.picker.browse"));
    open->setEnabled(active);
    controls->addChild(std::move(open));
    return controls;
  }

  FileChooser::Options pathChooserOptions(const Setting& field, const std::string& path) {
    fs::path start = path;
    if (field.path != PathKind::Directory) {
      start = start.parent_path();
    }
    std::error_code ec;
    if (!start.is_absolute()
        || !fs::is_directory(start, ec)
        || access(start.c_str(), R_OK | X_OK) != 0
        || (!field.avoidDir.empty() && start == field.avoidDir)) {
      const auto pictures = FileUtils::defaultPicturesDirectory();
      start = field.path == PathKind::Image && fs::is_directory(pictures, ec) ? pictures : fs::path(g_get_home_dir());
    }
    FileChooser::Options options{
        .title = field.title(), .startDirectory = std::move(start), .directory = field.path == PathKind::Directory
    };
    if (field.path == PathKind::Image) {
      options.extensions = {".png", ".jpg", ".jpeg", ".webp", ".jxl", ".bmp", ".gif", ".svg", ".tga"};
    } else if (field.path == PathKind::Palette) {
      options.extensions = {".json"};
    }
    return options;
  }
} // namespace pollen::parts
