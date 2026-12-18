import { existsSync, readdirSync } from 'node:fs';
import { join } from 'node:path';
import { bounds, contents, field, human, read, widgetRange } from './fields.js';

function control(type, value, block, tr) {
  const values = [
    ...block.matchAll(
      /\.value\s*=\s*(\w+::\w+)\s*,\s*\.configValue\s*=\s*"([^"]+)"\s*,\s*\.labelKey\s*=\s*"([^"]+)"/g,
    ),
  ];
  const index = values.findIndex(([, option]) => option === value);
  if (index >= 0) {
    const kind = /\.segmented\s*=\s*true\b/.test(block) ? 'segmented' : 'choice';
    return [kind, values.map(([, , key, label]) => tr(label) || human(key)), index];
  }
  if (type === 'bool' && ['true', 'false'].includes(value)) return ['toggle', value === 'true'];
  if (type === 'std::string') {
    if (value === undefined) return ['entry', ''];
    if (/^"[^"\\]*"$/.test(value)) return ['entry', value.slice(1, -1)];
  }
  if (type === 'ColorSpec') {
    const role = value?.match(/ColorRole::(\w+)/)?.[1];
    if (role) return ['colorPicker', role.replace(/(?!^)([A-Z])/g, '_$1').toLowerCase()];
  }
  if (['int', 'float', 'double', 'std::size_t'].includes(type) && /^[-\d.]+F?$/.test(value)) {
    const limits = bounds(block);
    if (limits) return widgetRange(Number.parseFloat(value), ...limits);
  }
}

function group(key) {
  if (/^(hide_|show_|enable_|interactive|peek)/.test(key)) return 'Behavior';
  return /color|scale|size|opacity|spacing/.test(key) ? 'Appearance' : 'Content';
}

export function widgets(repo, tr) {
  const rows = ['// Generated from Noctalia typed WidgetDefinition fields and Options defaults.'];
  const folder = join(repo, 'src/shell/bar/widgets');
  for (const name of readdirSync(folder)
    .filter((name) => name.endsWith('_widget_definition.cpp'))
    .sort()) {
    const source = read(folder, name);
    const type = source.match(/\.type\s*=\s*"([^"]+)"/)?.[1];
    const header = join(folder, name.replace('_definition.cpp', '.h'));
    if (!type || type === 'test' || !existsSync(header)) continue;

    // Join each field pointer to the corresponding default member initializer in Options.
    const members = new Map();
    for (const [, kind, member, value] of read(header).matchAll(/^\s*([\w:]+)\s+(\w+)\s*(?:=\s*([^;\n]+))?;/gm)) {
      members.set(member, [kind, value]);
    }
    const seen = new Set();
    for (const match of source.matchAll(/field<&Options::(\w+)>\s*\(\s*\{/g)) {
      const block = contents(source, match.index + match[0].length - 1);
      const key = block.match(/\.key\s*=\s*"([^"]+)"/)?.[1];
      const member = members.get(match[1]);
      if (!key || !member || seen.has(key)) continue;
      const args = control(...member, block, tr);
      if (!args) continue;
      seen.add(key);
      const base = 'settings.widgets.settings.' + key.replaceAll('_', '-');
      const label = block.split('.presentation')[1]?.match(/\.labelKey\s*=\s*"([^"]+)"/)?.[1];
      const desc = block.match(/\.descriptionKey\s*=\s*"([^"]+)"/)?.[1];
      const title = (label && tr(label)) || tr(base + '.label') || human(key);
      const description = (desc && tr(desc)) || tr(base + '.description') || human(key) + ' for this widget.';
      rows.push(field([`widget.${type}.${key}`, 'widget', group(key), title, description], args));
    }
  }
  return rows;
}
