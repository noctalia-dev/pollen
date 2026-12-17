import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { parseArgs } from 'node:util';
import { parse, stringify } from 'smol-toml';
import { bindings } from './snapshots/bindings.js';
import { compositor } from './snapshots/compositor.js';
import { desktopWidgets } from './snapshots/desktop-widgets.js';
import { lookup, read } from './snapshots/fields.js';
import { shell } from './snapshots/shell.js';
import { surfaces } from './snapshots/surfaces.js';
import { widgets } from './snapshots/widgets.js';

const { values, positionals } = parseArgs({ options: { check: { type: 'boolean' } }, allowPositionals: true });
if (positionals.length !== 4) {
  console.error('Usage: node settings/tools/snapshot.js [--check] NOCTALIA UMBRIEL DEFAULTS.toml SCHEMA.json');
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
const source = read(import.meta.dirname, '../src/catalog/catalog.cpp');
const curated = new Set(
  Array.from(
    source.matchAll(
      /\b(?:choice|segmented|fontFamily|fontWeight|toggle|range|stepper|length|optionalStepper|colorPicker|entry|list)\(\s*"([^"]+)"/g,
    ),
    (m) => m[1],
  ),
);

// This is the file Umbriel installs in its data directory. Never resolve a user's config or includes.
const { include, ...packaged } = parse(read(umbriel, 'examples/config.toml'));
if (include?.files?.length || include?.optional?.files?.length) {
  throw new Error('The packaged Umbriel defaults now require includes. Review the snapshot input.');
}

// Generate everything before replacing any files so a bad input leaves the catalog intact.
const snapshots = {
  bindings_data: bindings(umbriel),
  umbriel_defaults: [
    "// Generated from Umbriel's packaged examples/config.toml.",
    'R"toml(',
    stringify(packaged).trim(),
    ')toml"',
  ],
  compositor_settings: compositor(schema.options, new Set(curated)),
  shell_settings: shell(noctalia, defaults, tr, new Set(curated)),
  surface_settings: surfaces(defaults, translations.settings.schema),
  widget_settings: widgets(noctalia, tr),
  desktop_widget_settings: desktopWidgets(noctalia, tr),
};
for (const [name, lines] of Object.entries(snapshots)) {
  if (lines.length < 2) throw new Error(`Empty snapshot for ${name}. Check the source checkout and exports.`);
}
const english = new URL('../assets/translations/en.json', import.meta.url);
const catalog = JSON.parse(readFileSync(english, 'utf8'));
function render(row) {
  if (typeof row === 'string') return row;
  const { settings } = catalog;
  settings.navigation.groups[row.groupId] = row.group;
  const path = row.id.replaceAll('[]', '').replaceAll('_', '-').split('.');
  let node = settings.schema;
  if (path[0] === 'widget') {
    path.shift();
    node = settings.widgets.settings;
  }
  for (const key of path) node = (node[key] ??= {});
  node.label = row.label;
  if (row.description) node.description = row.description;
  else delete node.description;
  return row.line;
}

function update(file, output) {
  if (existsSync(file) && readFileSync(file, 'utf8') === output) return;
  const name = file.pathname.split('/').pop();
  if (values.check) {
    console.error(`Out of date: ${name}`);
    process.exitCode = 1;
  } else {
    writeFileSync(file, output);
    console.log(`Updated ${name}`);
  }
}

const outputs = Object.entries(snapshots).map(([name, lines]) =>
  [new URL(`../src/generated/${name}.inc`, import.meta.url), lines.map(render).join('\n') + '\n']
);
for (const [file, output] of outputs) update(file, output);
update(english, JSON.stringify(catalog, null, 2) + '\n');
