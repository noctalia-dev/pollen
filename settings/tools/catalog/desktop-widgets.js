import { contents, field, human, read, widgetRange } from './fields.js';

function control(kind, args) {
  if (kind === 'bool') {
    const flag = args.match(/^(true|false)\b/);
    if (flag) return ['toggle', flag[1] === 'true'];
    return;
  }
  if (['int', 'double', 'stepperInt'].includes(kind)) {
    const numbers = args.match(/^([-\d.]+)\s*,\s*([-\d.]+)\s*,\s*([-\d.]+)(?:\s*,\s*([-\d.]+))?/);
    if (!numbers) return;
    const [, value, min, max, step = 1] = numbers;
    return widgetRange(+value, +min, +max, +step, kind === 'stepperInt' ? 'stepper' : 'range');
  }
  const value = args.match(/^"([^"]*)"/)?.[1] ?? '';
  if (['string', 'color', 'glyph'].includes(kind)) return [kind === 'color' ? 'colorPicker' : 'entry', value];
  const choices = Array.from(
    args.matchAll(/\{"([^"]+)",\s*"desktop-widgets\.editor\.settings\.[^"]+"\}/g),
    (m) => m[1],
  );
  if (choices.includes(value))
    return [kind === 'segmented' ? 'segmented' : 'choice', choices.map(human), choices.indexOf(value)];
}

export function desktopWidgets(repo, tr) {
  const rows = ['// Generated from Noctalia desktop_widget_settings_registry.cpp typed definitions.'];
  const source = read(repo, 'src/shell/desktop/desktop_widget_settings_registry.cpp');
  const registry = source.split('std::vector<WidgetSettingSpec> specs;')[1];
  if (!registry) throw new Error('Missing desktop widget registry');
  // Multiple widgets reuse the same shadow declaration, including the digital clock.
  const shadow = registry.match(/auto shadowSpec\s*=.*?(boolSpec\("shadow",\s*(?:true|false)\))/s)?.[1];
  if (!shadow && registry.includes('shadowSpec()')) throw new Error('Missing desktop widget shadow definition');
  for (const branch of registry.matchAll(/if \(type == "(\w+)"\) \{/g)) {
    const type = branch[1];
    if (type === 'login_box') continue;
    const body = contents(registry, branch.index + branch[0].length - 1);
    const specs = shadow ? body.replaceAll('shadowSpec()', shadow) : body;
    const seen = new Set();
    for (const call of specs.matchAll(
      /\b(bool|int|stepperInt|double|string|color|glyph|select|segmented)Spec\(/g,
    )) {
      const params = contents(specs, call.index + call[0].length - 1);
      const match = params.match(/^\s*"([^"]+)"\s*(?:,\s*([\s\S]*))?$/);
      if (!match) continue;
      const [, key, args = ''] = match;
      if (seen.has(key)) continue;
      const values = control(call[1], args);
      if (!values) continue;
      seen.add(key);
      const group = /color|font|radius|size|alpha|opacity|spacing|scale/.test(key) ? 'Appearance' : 'Content';
      const title = tr('desktop-widgets.editor.settings.' + key.replaceAll('_', '-')) || human(key);
      const labels = [
        `desktop_widget.${type}.${key}`,
        'desktop-widget',
        group,
        title,
        human(key) + ' for this widget.',
      ];
      rows.push(field(labels, values));
    }
  }
  return rows;
}
