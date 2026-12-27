#pragma once

#include "cli/schema.h"
#include "theme/builtin_palette_names.h"
#include "theme/scheme.h"

#include <array>

namespace pollen::desktop::cli {

  inline constexpr std::array<std::string_view, 2> kThemeModes{"dark", "light"};
  inline constexpr std::array<std::string_view, 2> kTerminalModes{"palette", "standard"};
  inline constexpr std::array<std::string_view, 2> kGtkTemplates{"gtk3", "gtk4"};
  inline constexpr std::array kThemeFlags{
      Flag{"--builtin", {}, "<name>", "Use a built-in palette", theme::kBuiltinPaletteNames},
      Flag{"--community", {}, "<name>", "Use a downloaded community palette"},
      Flag{"--custom", {}, "<name>", "Use a custom palette"},
      Flag{"--list-palettes", {}, {}, "List built-in and custom palettes"},
      Flag{"--list-templates", {}, {}, "List built-in templates"},
      Flag{"--scheme", {}, "<name>", "Color scheme", theme::kSchemeNames, theme::kDefaultSchemeName},
      Flag{"--preview-schemes", {}, {}, "List the main colors of every scheme for the image"},
      Flag{"--dark", {}, {}, "Emit only the dark variant"},
      Flag{"--light", {}, {}, "Emit only the light variant"},
      Flag{"--both", {}, {}, "Emit both variants (default)"},
      Flag{"--default-mode", {}, "<mode>", "Default mode for templates", kThemeModes, "dark"},
      Flag{"--pure-black", {}, {}, "Anchor dark surfaces to pure black"},
      Flag{"--high-contrast", {}, {}, "Boost contrast against surfaces"},
      Flag{"--terminal-colors", {}, "<mode>", "Terminal colors", kTerminalModes, "palette"},
      Flag{"--icon-theme", {}, "<name>", "Icon theme name for templates"},
      Flag{
          "--desktop-context",
          {},
          "<path>",
          "Read desktop template inputs and report variable usage instead of the palette",
          {},
          {},
          false,
          false,
          Completion::Path
      },
      Flag{
          "--palette-json",
          {},
          "<path>",
          "Load precomputed dark/light palette JSON",
          {},
          {},
          false,
          false,
          Completion::Path
      },
      Flag{
          "--image-path", {}, "<path>", "Wallpaper path metadata for templates", {}, {}, false, false, Completion::Path
      },
      Flag{"--scheme-type", {}, "<name>", "Template scheme_type metadata (defaults to --scheme)"},
      Flag{"--render", "-r", "<in>:<out>", "Render a template file (repeatable)", {}, {}, true},
      Flag{"--apply-templates", {}, {}, "Render built-in templates to pollen-theme.<ext>"},
      Flag{"--builtin-id", {}, "<id>", "Filter built-in templates (repeatable)", {}, {}, true},
      Flag{
          "--gtk-extension",
          {},
          "<id>",
          "Apply extensions of this GTK template from --config (repeatable)",
          kGtkTemplates,
          {},
          true
      },
      Flag{"--undo-builtin", {}, "<id>", "Run one built-in template's undo hook instead of rendering"},
      Flag{
          "--undo-config",
          {},
          "<path>",
          "Run undo hooks from a template config instead of rendering",
          {},
          {},
          false,
          false,
          Completion::Path
      },
      Flag{"--skip-hooks-when-unchanged", {}, {}, "Skip template hooks whose output did not change"},
      Flag{
          "--base-dir",
          {},
          "<path>",
          "Base directory for relative paths in --config",
          {},
          {},
          false,
          false,
          Completion::Path
      },
      Flag{
          "--config-table",
          {},
          "<path>",
          "Effective config TOML snapshot for {{ config.* }}",
          {},
          {},
          false,
          false,
          Completion::Path
      },
      Flag{
          "--config",
          "-c",
          "<path>",
          "Render templates declared in a user TOML file",
          {},
          {},
          false,
          false,
          Completion::Path
      },
  };
  inline constexpr std::array kThemePositionals{
      Positional{"image", "Image used to generate the palette", {}, false, false, false, Completion::Path},
  };
  inline constexpr Command kThemeCmd{
      "pollen-theme",
      "Generate colors and render templates",
      "Provide exactly one of <image>, --builtin, --community, --custom or --palette-json, or list palettes or "
      "templates.",
      {},
      kThemeFlags,
      kThemePositionals,
  };
  static_assert(validateCommand(kThemeCmd));

} // namespace pollen::desktop::cli
