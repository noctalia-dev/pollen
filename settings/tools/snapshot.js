import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { parseArgs } from 'node:util';
import { parse } from 'smol-toml';
import { bindings } from './snapshots/bindings.js';
import { compositor } from './snapshots/compositor.js';
import { desktopWidgets } from './snapshots/desktop-widgets.js';
import { lookup, read } from './snapshots/fields.js';
import { shell } from './snapshots/shell.js';
import { surfaces } from './snapshots/surfaces.js';
import { widgets } from './snapshots/widgets.js';

const { values, positionals } = parseArgs({ options: { check: { type: 'boolean' } }, allowPositionals: true });
if (positionals.length !== 4) {
  console.error('Usage: node tools/snapshot.js [--check] NOCTALIA UMBRIEL DEFAULTS.toml SCHEMA.json');
  process.exit(1);
}
const [noctalia, umbriel, toml, json] = positionals;
const defaults = parse(read(toml));
const schema = JSON.parse(read(json));
const translations = JSON.parse(read(noctalia, 'assets/translations/en.json'));
function tr(key) {
  const value = lookup(translations, key);
  return typeof value === 'string' ? value : '';
}

// Keep the controls explicitly authored in catalog.cpp in their original positions.
const catalog = read(import.meta.dirname, '../src/catalog.cpp');
const curated = new Set(
  Array.from(
    catalog.matchAll(
      /\b(?:choice|toggle|range|stepper|length|optionalStepper|colorPicker|entry|list)\(\s*"([^"]+)"/g,
    ),
    (m) => m[1],
  ),
);

// Generate everything before replacing any files so a bad input leaves the catalog intact.
const snapshots = {
  bindings_data: bindings(umbriel),
  compositor_settings: compositor(schema.options, new Set(curated)),
  shell_settings: shell(noctalia, defaults, tr, new Set(curated)),
  surface_settings: surfaces(defaults, translations.settings.schema),
  widget_settings: widgets(noctalia, tr),
  desktop_widget_settings: desktopWidgets(noctalia, tr),
};
for (const [name, lines] of Object.entries(snapshots)) {
  if (lines.length < 2) throw new Error(`Empty snapshot for ${name}. Check the source checkout and exports.`);
}
for (const [name, lines] of Object.entries(snapshots)) {
  const file = new URL(`../src/${name}.inc`, import.meta.url);
  const output = lines.join('\n') + '\n';
  if (existsSync(file) && readFileSync(file, 'utf8') === output) continue;
  if (values.check) {
    console.error(`Out of date: ${name}.inc`);
    process.exitCode = 1;
  } else {
    writeFileSync(file, output);
    console.log(`Updated ${name}.inc`);
  }
}
