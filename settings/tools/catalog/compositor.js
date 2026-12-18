import { field, human as readable } from './fields.js';

function human(key) {
  return { overview: 'Workspace overview', overview_spread: 'Window overview' }[key] ?? readable(key);
}

const transitions = {
  windows_in: 'Opening windows',
  windows_out: 'Closing windows',
  windows_move: 'Moving windows',
  windows_drag: 'Window drag physics',
  windows_resize: 'Resizing windows',
  windows_opacity: 'Opacity changes',
  windows_minimize: 'Minimizing windows',
  workspaces: 'Switching workspaces',
  scratchpad: 'Scratchpads',
  overview: 'Overview',
  dialogs: 'Dialogs',
  dim_unfocused: 'Inactive windows',
  border: 'Window borders',
  layers: 'Panels',
};

const labels = {
  'layout.stacking.drop_zones': ['Snap windows to edges', 'Drag to a screen edge or corner to place a window.'],
  'layout.master.default_width_fraction': [
    'Main window width',
    'Share of the workspace reserved for the main window.',
  ],
  'layout.master.new_becomes_master': ['Promote new windows', 'Make the newest window the main one.'],
  'layout.master.new_on_top': ['Insert at the top', 'Place new windows above the others in the stack.'],
  'layout.master.position': ['Main window position', 'Choose which side holds the main window.'],
  'layout.dwindle.new_toward_cursor': [
    'Open near the pointer',
    'Place new windows on the side closest to the pointer.',
  ],
  'layout.dwindle.preserve_split': [
    'Keep split direction',
    'Keep each split horizontal or vertical as windows resize.',
  ],
  'layout.scrolling.center_underfull_strip': ['Center short rows', 'Center columns when they fit on the screen.'],
  'layout.scrolling.scroll_step': ['Scroll step', 'Distance to move along the row of windows.'],
  'layout.tabs.default_display': ['Column style', 'Show all windows in a column or one tab at a time.'],
  'layout.tabs.middle_click_closes': ['Middle-click to close', 'Close a window by middle-clicking its tab.'],
  'layout.tabs.scroll_switches_tabs': [
    'Scroll to change tabs',
    'Use the wheel over the tab bar to switch windows.',
  ],
  'layout.tabs.wrap_focus': ['Wrap around', 'Move from the last tab back to the first.'],
  'input.touchpad.enabled': ['Enable touchpad', 'Use the built-in pointing surface.'],
  'input.cursor.size': ['Pointer size', 'Set the cursor size in logical pixels.'],
  'input.cursor.hide_when_typing': ['Hide while typing', 'Show the pointer again when you move it.'],
  'input.cursor.theme': ['Pointer theme', 'Leave this blank to follow the system cursor theme.'],
  'input.keyboard.track_layout': [
    'Remember keyboard layout',
    'Use one layout everywhere or remember it for each window.',
  ],
  'input.middle_click_paste': [
    'Middle-click to paste',
    'Paste the current text selection with the middle mouse button.',
  ],
  'appearance.blur.enabled': ['Background blur', 'Soften the desktop behind translucent surfaces.'],
  'appearance.shadow.enabled': ['Window shadows', 'Draw shadows beneath windows.'],
  'appearance.border_width': ['Border width', 'Thickness of the frame around each window.'],
  'animation.workspaces.style': ['Style', 'Reveal requires an animation effect preset with a shader.'],
  'animation.windows_drag.max_displacement_px': ['Maximum displacement', 'Limit how far the window can stretch.'],
  'animation.windows_drag.settle_after_pause_s': [
    'Settle after a pause',
    'Stop the wobble if rendering pauses for this long.',
  ],
  'animation.duration_ms': ['Transition duration', 'Default timing for animations without spring motion.'],
  'overview.zoom': ['Overview size', 'Adjust the size of the workspace previews.'],
  'overview.background_blur': ['Blur the background', 'Soften the desktop behind the overview.'],
  'overview.close_buttons': ['Show close buttons', 'Close windows directly from their previews.'],
  'overview.right_button_pan': [
    'Pan with right-click',
    'Hold the right mouse button and drag to move around the overview.',
  ],
  'overview.titles': ['Window titles', 'Show the title of each window under its preview.'],
  'overview.workspace_wallpaper': ['Show wallpaper', 'Use the desktop background in each workspace preview.'],
  'overview.shortcuts': ['Keyboard shortcuts', 'Select windows using keys shown in the overview.'],
  'overview.spread.all_outputs': ['Include all displays', 'Show windows from every connected screen.'],
  'overview.spread.all_workspaces': ['Include all workspaces', 'Include windows outside the current workspace.'],
  'overview.spread.workspace_strip': ['Workspace strip', 'Show a row of workspaces alongside the window spread.'],
  'general.focus_on_activate': ['Allow apps to take focus', 'Switch to an app when it requests activation.'],
  'general.attach_modal_dialogs': ['Attach dialogs', 'Keep modal dialogs attached to their parent window.'],
  'general.honor_restored_maximize': ['Restore maximized windows', 'Respect the maximized state saved by an app.'],
};

function location(key, [section, group, sub, gesture]) {
  switch (section) {
    case 'animation':
      return sub ? ['animations', transitions[group] ?? human(group)] : ['effects', 'Desktop motion'];
    case 'appearance':
      if (['blur', 'shadow'].includes(group)) return ['effects', human(group)];
      return ['decorations', { title_bar: 'Title bar', tab_bar: 'Tab bar' }[group] ?? 'Window frame'];
    case 'colors':
      return sub ? ['decorations', human(group) + ' colors'] : ['appearance', 'Window colors'];
    case 'effects':
      return ['effects', 'Shader effects'];
    case 'general':
      return labels[key] ? ['layout', 'Window behavior'] : ['startup', 'Compatibility'];
    case 'input':
      if (key === 'input.touchpad.enabled') return ['touchpad', 'Touchpad'];
      if (group === 'touchpad' && sub === 'gestures' && gesture)
        return ['gestures', human(gesture).replaceAll(' ', '-') + ' swipes'];
      if (group === 'keyboard' && sub) return ['keyboard', 'Keyboard details'];
      if (['touch', 'tablet'].includes(group)) return ['tablet', human(group)];
      return ['pointer', sub ? human(group) : 'Input behavior'];
    case 'layout':
      if (group === 'tabs') return ['decorations', 'Tabbed windows'];
      if (group === 'struts') return ['layout', 'Screen margins'];
      return ['layout', sub ? human(group) + ' layout' : 'Layout behavior'];
    case 'overview':
      return ['overview', group === 'spread' ? 'Window spread' : 'Workspace overview'];
    case 'screencast':
      return ['privacy', 'Screen sharing'];
    case 'workspaces':
      return ['workspaces', 'Workspace behavior'];
    // Hot corners are paired with their actions in compositor.cpp.
  }
}

function control({ path, type, default: value, values, min, max }) {
  if (type === 'bool' && typeof value === 'boolean') return ['toggle', value];
  if (type === 'enum' && values?.includes(value)) {
    return ['choice', values.map(human), values.indexOf(value)];
  }
  if (type === 'string' && typeof value === 'string') return ['entry', value];
  if (type === 'color' && typeof value === 'string') return ['colorPicker', value];
  if (typeof value !== 'number' || !(min <= value && value <= max && min < max)) return;
  if (type === 'int' && Number.isInteger(value) && max <= 3600000) {
    if (path.startsWith('appearance.') && value === -1 && min === -1) {
      // A negative default derives the dimension from the surrounding decoration.
      const positive = path.endsWith('.button_size') || path.endsWith('.button_glyph_size');
      return ['optionalStepper', positive ? 1 : 0, max, 'px'];
    }
    if (path.endsWith('_ms')) return ['stepper', value, min, max, 1, 'ms'];
    if (path.startsWith('layout.struts.')) return ['stepper', value, min, max, 1, 'px'];
    if (path === 'effects.max_fps') return ['stepper', value, min, max, 1, 'fps'];
    if (path === 'appearance.tab_bar.max_tabs' || path === 'appearance.blur.passes')
      return ['stepper', value, min, max, 1];
    return ['range', value, min, max, 1, ' px'];
  }
  if (type === 'float' && Math.abs(max) <= 10000) {
    const [n, lo, hi] = [value, min, max].map((v) => Math.round(v * 100));
    if (path.endsWith('_s')) return ['stepper', n * 10, lo * 10, hi * 10, 10, 'ms'];
    let unit = Math.max(Math.abs(min), Math.abs(max)) <= 5 ? '%' : ' × 0.01';
    if (path.endsWith('_px') || path.endsWith('glyph_stroke')) unit = ' × 0.01 px';
    if (lo < hi) return ['range', n, lo, hi, 1, unit];
  }
}

export function compositor(options, seen) {
  const rows = ['// Generated from Umbriel config schema --json. Scalar keys only.'];
  for (const option of options) {
    const key = option.path;
    if (seen.has(key) || key.includes('<') || key.includes('[') || option.default == null) continue;
    const parts = key.split('.');
    const target = location(key, parts);
    if (!target) continue;
    const args = control(option);
    if (!args) continue;
    const [page, group] = target;
    const name = parts.at(-1);
    let [title, description] = labels[key] ?? [human(name), ''];
    if (page === 'animations') {
      title = { enabled: 'Animate', duration_ms: 'Duration', effect: 'Effect preset' }[name] ?? title;
    }
    if (page === 'gestures') {
      title = 'Swipe ' + name;
      description = `Choose what happens when you swipe ${name}.`;
    }
    rows.push(field([key, page, group, title, description], args, 'Compositor'));
    seen.add(key);
  }
  return rows;
}
