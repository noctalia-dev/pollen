import { field, human } from './fields.js';

// The panel editor groups controls independently of the order in the TOML export.
const bar = {
  Behavior:
    'enabled position auto_hide_mode auto_hide_delay_ms show_on_workspace_switch reserve_space auto_hide_reserve_space layer dead_zone.click_through',
  'Layout & Spacing': 'thickness scale margin_ends margin_edge margin_opposite_edge padding widget_spacing',
  Shape:
    'radius radius_top_left radius_top_right radius_bottom_left radius_bottom_right concave_edge_corners border border_width',
  Effects: 'background_opacity compositor_blur shadow contact_shadow panel_overlap',
  'Widget defaults':
    'font_family font_weight font_scale color icon_color hover_highlight show_tooltip capsule capsule_thickness capsule_radius capsule_fill capsule_foreground capsule_border capsule_border_width capsule_padding capsule_opacity',
  'Widget sections': 'start center end',
};

const dock = {
  Behavior:
    'enabled active_monitor_only auto_hide_mode auto_hide_reveal_delay_ms reserve_space layer show_running show_dots show_instance_count',
  'Layout & Spacing':
    'position icon_size main_axis_padding cross_axis_padding item_spacing margin_ends margin_edge',
  Launcher: 'launcher_position launcher_icon launcher_custom_image launcher_custom_image_colorize',
  Shape:
    'radius radius_top_left radius_top_right radius_bottom_left radius_bottom_right concave_edge_corners border border_width',
  Effects: 'background_opacity compositor_blur shadow icon_shadow colorize_icons icon_saturation',
  'Icon focus styling':
    'magnification magnification_scale active_scale inactive_scale active_opacity inactive_opacity',
  'Pinned applications': 'pinned',
};

const labels = {
  enabled: 'Enabled',
  position: 'Screen edge',
  auto_hide_mode: 'Auto-hide',
  auto_hide_delay_ms: 'Hide delay',
  auto_hide_reveal_delay_ms: 'Reveal delay',
  show_on_workspace_switch: 'Reveal on workspace switch',
  reserve_space: 'Reserve screen space',
  auto_hide_reserve_space: 'Reserve space only while visible',
  layer: 'Surface layer',
  thickness: 'Thickness',
  scale: 'Content scale',
  margin_ends: 'End margins',
  margin_edge: 'Edge margin',
  margin_opposite_edge: 'Opposite edge margin',
  padding: 'Content padding',
  widget_spacing: 'Widget spacing',
  radius: 'Corner radius',
  border: 'Border color',
  border_width: 'Border width',
  background_opacity: 'Background opacity',
  compositor_blur: 'Compositor blur',
  contact_shadow: 'Contact shadow',
  panel_overlap: 'Attached panel overlap',
  font_family: 'Font family',
  font_weight: 'Font weight',
  font_scale: 'Font scale',
  color: 'Widget text color',
  icon_color: 'Widget icon color',
  capsule: 'Widget capsules',
  start: 'Start section',
  center: 'Center section',
  end: 'End section',
  pinned: 'Pinned applications',
  'dead_zone.click_through': 'Click through empty bar space',
};

// Minimum, maximum, increment, suffix and conversion factor for integer controls.
const numeric = {
  auto_hide_delay_ms: [0, 600000, 1000, ' ms', 1],
  auto_hide_reveal_delay_ms: [0, 2000, 50, ' ms', 1],
  thickness: [10, 120, 1, ' px', 1],
  scale: [50, 400, 5, '%', 100],
  margin_ends: [0, 500, 1, ' px', 1],
  margin_edge: [0, 100, 1, ' px', 1],
  margin_opposite_edge: [0, 100, 1, ' px', 1],
  padding: [0, 80, 1, ' px', 1],
  widget_spacing: [0, 32, 1, ' px', 1],
  radius: [0, 80, 1, ' px', 1],
  radius_top_left: [0, 80, 1, ' px', 1],
  radius_top_right: [0, 80, 1, ' px', 1],
  radius_bottom_left: [0, 80, 1, ' px', 1],
  radius_bottom_right: [0, 80, 1, ' px', 1],
  border_width: [0, 200, 5, ' × 0.1 px', 10],
  background_opacity: [0, 100, 1, '%', 100],
  panel_overlap: [-2, 3, 1, 'px', 1],
  font_scale: [20, 250, 1, '%', 100],
  capsule_thickness: [10, 100, 1, '%', 100],
  capsule_radius: [0, 80, 1, ' px', 1],
  capsule_border_width: [0, 80, 5, ' × 0.1 px', 10],
  capsule_padding: [0, 48, 1, ' px', 1],
  capsule_opacity: [0, 100, 1, '%', 100],
  icon_size: [16, 128, 1, ' px', 1],
  main_axis_padding: [0, 100, 1, ' px', 1],
  cross_axis_padding: [0, 100, 1, ' px', 1],
  item_spacing: [0, 100, 1, ' px', 1],
  icon_saturation: [0, 100, 1, '%', 100],
  magnification_scale: [100, 200, 5, '%', 100],
  active_scale: [10, 175, 5, '%', 100],
  inactive_scale: [10, 100, 5, '%', 100],
  active_opacity: [0, 100, 1, '%', 100],
  inactive_opacity: [0, 100, 1, '%', 100],
};

const choices = {
  position: ['Top', 'Bottom', 'Left', 'Right'],
  layer: ['Top', 'Overlay', 'Auto'],
  launcher_position: ['None', 'Start', 'End'],
  auto_hide_mode: ['Off', 'On', 'Smart'],
};

const descriptions = {
  font_family: 'Choose Inherit to use the interface font for widgets on this bar.',
  auto_hide_mode: 'On hides when the pointer leaves. Smart hides while the active workspace has windows.',
  start: 'Widgets on the leading side of the bar.',
  center: 'Widgets centered on the bar.',
  end: 'Widgets on the trailing side of the bar.',
  pinned: 'Desktop entries displayed even when the apps are not running.',
  'dead_zone.click_through': 'Allow clicks in empty bar space to reach the window below.',
};

const fallback = {
  font_family: '',
  color: 'on_surface',
  icon_color: 'on_surface',
  capsule_foreground: 'on_surface',
  capsule_border: '',
  'dead_zone.click_through': false,
};

function control(section, key, value) {
  const isBar = section === 'bar';
  if (choices[key]) {
    const options = !isBar && key === 'layer' ? ['Top', 'Overlay'] : choices[key];
    return ['segmented', options, key === 'auto_hide_mode' ? 0 : options.indexOf(human(value))];
  }
  if (key === 'font_family') return ['fontFamily', value];
  if (key === 'font_weight') return ['fontWeight', value];
  if (typeof value === 'boolean') return ['toggle', value];
  if (isBar && key === 'margin_ends') return ['length', value];
  if (isBar && key === 'capsule_radius') return ['optionalStepper', 0, 80, 'px'];
  if (numeric[key]) {
    const [min, max, step, unit, scale] = numeric[key];
    const edge = isBar && ['margin_edge', 'margin_opposite_edge'].includes(key);
    const stepper = edge || (isBar && key === 'panel_overlap') || key.endsWith('_delay_ms');
    return [
      stepper ? 'stepper' : 'range',
      Math.round(value * scale),
      min,
      edge ? 4096 : max,
      step,
      stepper ? unit.trim() : unit,
    ];
  }
  if (Array.isArray(value)) return ['list', value];
  const color = ['border', 'color', 'icon_color', 'capsule_fill', 'capsule_foreground', 'capsule_border'].includes(
    key,
  );
  return [color ? 'colorPicker' : 'entry', value ?? ''];
}

export function surfaces(defaults, translations) {
  const rows = ["// Generated from Noctalia's settings registries and isolated config export full.\n"];
  for (const [section, groups] of Object.entries({ bar, dock })) {
    const page = section === 'bar' ? 'panels' : 'dock';
    const values = section === 'bar' ? defaults.bar.default : defaults.dock;
    for (const [group, keys] of Object.entries(groups)) {
      for (const key of keys.split(' ')) {
        const tr = translations[section][key.replaceAll('_', '-')];
        const title = labels[key] ?? tr?.label ?? human(key);
        const description = descriptions[key] ?? tr?.description ?? `${title} for this ${section}.`;
        const args = control(section, key, values[key] ?? fallback[key]);
        rows.push(field([section + '.' + key, page, group, title, description], args));
      }
    }
  }
  return rows;
}
