#include "ui/picker_field.h"

#include "catalog/catalog.h"
#include "dialogs/picker_dialog.h"
#include "render/render_context.h"
#include "render/text/glyph_registry.h"
#include "ui/controls/input.h"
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
      Renderer& renderer, std::map<std::string, std::string> themes, const std::string& current, bool inherited,
      float width, bool active, std::function<void(const std::string&)> apply
  ) {
    StringList names, ids;
    std::optional<std::size_t> selected;
    for (auto& [name, id] : themes) {
      if (id == current) {
        selected = names.size();
      }
      names.push_back(name);
      ids.push_back(std::move(id));
    }
    const auto system = i18n::tr("settings.options.system-default");
    const auto fitted = selectWidth(renderer, names, width);
    auto controls = row(Style::spaceXs);
    controls->addChild(
        ui::select({
            .options = std::move(names),
            .selectedIndex = selected,
            .clearSelection = !selected,
            .placeholder = current.empty() ? system : current,
            .fontSize = Style::fontSizeCaption,
            .notifyOnReselect = inherited,
            .enabled = active && !themes.empty(),
            .width = fitted,
            .height = Style::controlHeight,
            .onSelectionChanged = [apply, ids = std::move(ids)](std::size_t index, std::string_view) {
              apply(ids.at(index));
            },
        })
    );
    auto reset =
        button("", "refresh", [apply = std::move(apply)] { apply(""); }, ButtonVariant::Ghost, Style::controlHeightSm);
    reset->setEnabled(active && !inherited);
    reset->setTooltip(system);
    controls->addChild(std::move(reset));
    return controls;
  }

  std::unique_ptr<Node> colorField(
      PickerDialog& picker, std::string title, const std::string& current, float width, bool active,
      std::function<void(const std::string&)> apply, Renderer* fit, bool hexOnly, bool allowCustom,
      std::string emptyLabel
  ) {
    StringList labels{emptyLabel.empty() ? i18n::tr("settings.controls.default-color") : std::move(emptyLabel)},
        tokens{""};
    std::vector<ColorSpec> indicators{clearColorSpec()};
    Color start = palette.primary;
    if (current.starts_with('#') && tryParseHexColor(current, start)) {
      labels.push_back(current);
      tokens.push_back(current);
      indicators.push_back(fixedColorSpec(start));
    }
    const auto custom = tokens.size();
    if (allowCustom) {
      labels.push_back(i18n::tr("settings.controls.custom-color"));
      tokens.emplace_back("custom");
      indicators.push_back(clearColorSpec());
    }
    for (const auto& role : kColorRoleTokens) {
      labels.push_back(i18n::tr("settings.controls.colors." + i18n::keySegment(role.token)));
      tokens.emplace_back(
          hexOnly ? formatRgbaHex(resolveColorSpec(colorSpecFromRole(role.role))) : std::string(role.token)
      );
      indicators.push_back(colorSpecFromRole(role.role));
    }
    const auto it = std::ranges::find(tokens, current);
    const auto selected = it == tokens.end() ? 0 : static_cast<std::size_t>(it - tokens.begin());
    if (selected > custom) {
      start = resolveColorSpec(indicators[selected]);
    }
    if (fit) {
      width = selectWidth(*fit, labels, width, Style::fontSizeCaption + Style::spaceSm);
    }
    auto select = ui::select({
        .options = std::move(labels),
        .selectedIndex = selected,
        .fontSize = Style::fontSizeCaption,
        .optionIndicators = std::move(indicators),
        .enabled = active,
        .width = width,
        .height = Style::controlHeight,
    });
    select->setOnSelectionChanged([&picker, title = std::move(title), ptr = select.get(), tokens = std::move(tokens),
                                   selected, custom, allowCustom, start,
                                   apply = std::move(apply)](std::size_t i, std::string_view) {
      if (!allowCustom || i != custom) {
        apply(tokens[i]);
        return;
      }
      ptr->setSelectedIndexSilently(selected);
      picker.open(ColorRequest{.title = title, .color = start, .alpha = true, .apply = [apply](const Color& color) {
                                 apply(color.a < 1 ? formatRgbaHex(color) : formatRgbHex(color));
                               }});
    });
    return select;
  }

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
    } else if (field.path == PathKind::File) {
      options.extensions = field.widget->extensions;
    } else if (field.path == PathKind::Palette) {
      options.extensions = {".json"};
    }
    return options;
  }
} // namespace pollen::parts
