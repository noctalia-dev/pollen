#include "ui/picker_field.h"

#include "catalog/catalog.h"
#include "dialogs/picker_dialog.h"
#include "render/render_context.h"
#include "ui/controls/picker_field.h"
#include "ui/ui_parts.h"
#include "util/file_utils.h"

#include <cmath>
#include <filesystem>
#include <glib.h>
#include <ranges>
#include <unistd.h>

namespace pollen::parts {
  namespace fs = std::filesystem;

  // Fit the widest option so the trigger keeps its size when the selection changes.
  float selectWidth(Renderer& renderer, const StringList& labels, float maximum, float leading) {
    constexpr float chrome = 2 * Style::spaceMd + Style::controlHeight / 2;
    float widest = 0;
    for (const auto& label : labels) {
      const auto probe = text(label, Style::fontSizeCaption);
      probe->measure(renderer);
      widest = std::max(widest, probe->width());
    }
    return std::clamp(std::ceil(widest) + chrome + leading, 160.F, maximum);
  }

  std::unique_ptr<Node> themeField(
      Renderer& renderer, const std::map<std::string, std::string>& themes, const std::string& current, bool inherited,
      float width, bool active, std::function<void(const std::string&)> apply, std::function<void()> custom
  ) {
    StringList names{i18n::tr("settings.options.system-default")}, ids{""};
    for (const auto& [name, id] : themes) {
      names.push_back(name);
      ids.push_back(id);
    }
    if (custom) {
      names.push_back(i18n::tr("settings.controls.custom"));
    }
    // An unlisted theme lands on Custom, or past the end without it.
    const auto selected = static_cast<std::size_t>(std::ranges::find(ids, current) - ids.begin());
    const bool listed = selected < names.size();
    const auto fitted = selectWidth(renderer, names, width);
    return ui::select({
        .options = std::move(names),
        .selectedIndex = listed ? std::optional(selected) : std::nullopt,
        .clearSelection = !listed,
        .placeholder = current,
        .fontSize = Style::fontSizeCaption,
        .notifyOnReselect = inherited,
        .enabled = active,
        .width = fitted,
        .height = Style::controlHeight,
        .onSelectionChanged = [apply = std::move(apply), custom = std::move(custom),
                               ids = std::move(ids)](std::size_t index, std::string_view) {
          if (index < ids.size()) {
            apply(ids[index]);
          } else {
            custom();
          }
        },
    });
  }

  std::unique_ptr<Node> colorField(
      PickerDialog& picker, std::string title, const std::string& current, float width, bool active,
      std::function<void(const std::string&)> apply, Renderer* fit, bool hexOnly, bool allowCustom,
      std::string emptyLabel
  ) {
    ui::ColorFieldProps props{
        .value = current,
        .emptyLabel = emptyLabel.empty() ? i18n::tr("settings.controls.default-color") : std::move(emptyLabel),
        .customLabel = i18n::tr("settings.controls.custom-color"),
        .roleLabel =
            [](std::string_view token) { return i18n::tr("settings.controls.colors." + i18n::keySegment(token)); },
        .hexOnly = hexOnly,
        .enabled = active,
        .width = [fit, width](
                     const StringList& labels
                 ) { return fit ? selectWidth(*fit, labels, width, Style::fontSizeCaption + Style::spaceSm) : width; },
        .apply = std::move(apply),
    };
    if (allowCustom) {
      props.pick = [&picker, title = std::move(title), apply = props.apply](Color start) {
        picker.open(ColorRequest{.title = title, .color = start, .alpha = true, .apply = [apply](const Color& color) {
                                   apply(color.a < 1 ? formatRgbaHex(color) : formatRgbHex(color));
                                 }});
      };
    }
    return ui::colorField(std::move(props));
  }

  std::unique_ptr<Node> pickerField(
      const Setting& field, const std::string& value, float width, bool active,
      std::function<void(const std::string&)> apply, std::function<void()> pick
  ) {
    return ui::pickerField({
        .input =
            {
                .value = value,
                .placeholder = i18n::tr(
                    field.glyph                             ? "settings.picker.glyph.name"
                        : field.path == PathKind::Directory ? "settings.picker.folder-path"
                                                            : "settings.picker.file-path"
                ),
                .enabled = active,
                .onSubmit = std::move(apply),
                .submitOnFocusLoss = true,
                .configure = [](Input& control) { control.setSubmitOnEnter(true); },
            },
        .glyph = field.glyph,
        .tooltip = i18n::tr(field.glyph ? "settings.picker.glyph.browse" : "settings.picker.browse"),
        .focusKey = field.id,
        .width = width,
        .pick = [pick = std::move(pick)](const std::string&) { pick(); },
    });
  }

  FileChooser::Options imageChooserOptions(std::string title, fs::path start) {
    return {
        .title = std::move(title),
        .startDirectory = std::move(start),
        .extensions = {".png", ".jpg", ".jpeg", ".webp", ".jxl", ".bmp", ".gif", ".svg", ".tga"}
    };
  }

  FileChooser::Options folderChooserOptions(std::string title, const std::string& path) {
    auto start = FileUtils::expandUserPath(path);
    std::error_code ec;
    if (!start.is_absolute() || !fs::is_directory(start, ec)) {
      start.clear();
    }
    return {.title = std::move(title), .startDirectory = std::move(start), .directory = true};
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
    if (field.path == PathKind::Image) {
      return imageChooserOptions(field.title(), std::move(start));
    }
    FileChooser::Options options{
        .title = field.title(), .startDirectory = std::move(start), .directory = field.path == PathKind::Directory
    };
    if (field.path == PathKind::File) {
      options.extensions = field.widget->extensions;
    }
    return options;
  }
} // namespace pollen::parts
