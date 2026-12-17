import { readFileSync } from 'node:fs';
import { join } from 'node:path';

export function read(...path) {
  return readFileSync(join(...path), 'utf8');
}

export function lookup(root, path) {
  return path.split('.').reduce((value, part) => value?.[part], root);
}

export function human(key) {
  const title = key.replace(/[_-]/g, ' ');
  return title.charAt(0).toUpperCase() + title.slice(1).toLowerCase();
}

// Read a C++ initializer or argument list, skipping delimiters inside string literals.
export function contents(source, start) {
  const open = source[start];
  const close = open === '{' ? '}' : ')';
  let depth = 1;
  let quoted = false;
  for (let i = start + 1; i < source.length; i++) {
    const ch = source[i];
    if (quoted && ch === '\\') i++;
    else if (ch === '"') quoted = !quoted;
    else if (!quoted && ch === open) depth++;
    else if (!quoted && ch === close && --depth === 0) return source.slice(start + 1, i);
  }
  throw new Error(`Unclosed initializer near ${source.slice(start, start + 80)}`);
}

export function bounds(text) {
  const values = ['minValue', 'maxValue', 'step'].map((name) =>
    Number(text.match(new RegExp(`\\.${name}\\s*=\\s*([-\\d.]+)F?\\s*,`))?.[1]),
  );
  return values.every(Number.isFinite) ? values : undefined;
}

// The prototype stores fractional slider values as integer hundredths.
export function widgetRange(value, min, max, step = 1, kind = 'range') {
  const input = [value, min, max, step];
  const scale = input.every(Number.isInteger) ? 1 : 100;
  const [n, lo, hi, increment] = input.map((v) => Math.round(v * scale));
  if (increment < 1 || n < lo || n > hi) return;
  return [kind, n, lo, hi, increment, scale === 1 ? '' : max <= 5 ? '%' : ' × 0.01'];
}

function literal(value) {
  if (Array.isArray(value)) return '{' + value.map(literal).join(',') + '}';
  if (typeof value === 'string' || typeof value === 'boolean' || Number.isSafeInteger(value))
    return JSON.stringify(value);
  throw new Error(`Unsupported field value: ${value}`);
}

export function field([id, page, group, label, description], [kind, ...args], owner = 'Shell', binding) {
  if (['choice', 'segmented'].includes(kind) && args[1] < 0) throw new Error(`Unknown default choice for ${id}`);
  const groupId = group.toLowerCase().replace(/[^a-z0-9]+/g, '-');
  const values = [literal(id), literal(page), literal(groupId), 'O::' + owner, ...args.map(literal)];
  const control = `${kind}(${values.join(', ')})`;
  const entry = binding ? `bindScalar(${control}, ${binding})` : control;
  return { id, groupId, group, label, description, line: `    ${entry},` };
}
