import { mkdirSync, writeFileSync } from 'node:fs';

const directory = new URL('../assets/banners/', import.meta.url);

// Standalone previews use Pollen dark. Settings overrides these classes with the live palette.
const colors = { base: '#242424', ink: '#fd9900', glow: '#f2d69c', shade: '#443216', muted: '#916012' };

function dot(x, y, r, color = 'ink', opacity = 1) {
  return `<circle cx="${x}" cy="${y}" r="${r}" class="${color}" opacity="${opacity}"/>`;
}

function line(x, y, x2, y2, width, color = 'ink', opacity = 1) {
  return `<path d="M${x} ${y} L${x2} ${y2}" class="stroke-${color}" stroke-width="${width}" opacity="${opacity}"/>`;
}

function panel(x, y, width, height, radius, fill = 'base', stroke = 'ink') {
  return `<rect x="${x}" y="${y}" width="${width}" height="${height}" rx="${radius}" class="${fill} stroke-${stroke}"/>`;
}

function spark(x, y, r) {
  return `<path transform="translate(${x} ${y})" class="glow" d="M0 -${r} Q1 -1 ${r} 0 Q1 1 0 ${r} Q-1 1 -${r} 0 Q-1 -1 0 -${r}Z"/>`;
}

function personal() {
  return [
    '<path class="base stroke-ink" d="M92 60 C92 33 118 14 150 14 S201 29 201 46 C201 70 157 51 157 73 C157 82 169 99 143 101 C116 102 92 85 92 60Z"/>',
    dot(118, 79, 7, 'muted'),
    dot(111, 55, 8),
    dot(128, 34, 8, 'glow'),
    dot(154, 30, 8, 'muted'),
    dot(180, 41, 8),
    dot(140, 62, 8, 'shade'),
    '<circle cx="140" cy="62" r="8" class="stroke-ink"/>',
    spark(75, 38, 6),
    spark(252, 76, 7),
  ];
}

function barsPanels() {
  return [
    // The bar: workspaces, clock and a status icon.
    panel(65, 14, 200, 23, 11.5),
    line(81, 25.5, 91, 25.5, 6),
    dot(103, 25.5, 3, 'muted'),
    line(152, 25.5, 178, 25.5, 4, 'glow'),
    dot(250, 25.5, 3.5, 'glow'),
    // The launcher.
    panel(65, 48, 92, 54, 12),
    panel(76, 57, 70, 12, 6, 'shade', 'shade'),
    ...[84, 102, 120, 138].map((x, i) => dot(x, 86, 6, ['ink', 'muted', 'glow', 'muted'][i])),
    // The control center.
    panel(169, 48, 96, 54, 12),
    panel(181, 59, 33, 16, 8, 'ink'),
    panel(220, 59, 33, 16, 8, 'shade', 'shade'),
    line(184, 88, 250, 88, 5, 'shade'),
    line(184, 88, 224, 88, 5),
    dot(224, 88, 5, 'glow'),
    spark(44, 66, 6),
    spark(286, 50, 7),
  ];
}

function desktop() {
  const days = [0, 1, 2].flatMap((week) =>
    [0, 1, 2, 3].map((day) => {
      const today = week === 1 && day === 2;
      return dot(95 + 16 * day, 60 + 14 * week, today ? 5 : 3, today ? 'ink' : 'muted');
    }),
  );
  return [
    // A calendar.
    panel(78, 28, 82, 74, 10),
    line(92, 42, 124, 42, 4, 'glow'),
    ...days,
    // A notification.
    panel(142, 14, 118, 34, 10, 'ink', 'glow'),
    dot(160, 31, 7, 'base'),
    line(176, 26, 240, 26, 4, 'base'),
    line(176, 36, 214, 36, 3, 'base', 0.55),
    // A clock on the desktop.
    '<circle cx="216" cy="80" r="23" class="shade stroke-ink" stroke-width="2"/>',
    line(216, 80, 216, 66, 3, 'glow'),
    line(216, 80, 226, 85, 3, 'glow'),
    spark(60, 52, 6),
    spark(280, 66, 7),
  ];
}

function workflow() {
  const windows = [];
  for (let i = 0; i < 3; i++) {
    const x = 68 + 43 * i;
    const y = 12 + 15 * i;
    const edge = i === 2 ? 'ink' : 'muted';
    windows.push(
      panel(x, y, 105, 61, 8, 'base', edge),
      dot(x + 10, y + 9, 1.7),
      dot(x + 17, y + 9, 1.7, 'glow'),
      dot(x + 24, y + 9, 1.7, 'glow'),
      line(x + 1, y + 17, x + 104, y + 17, 1.5, edge),
    );
  }
  return [
    ...windows,
    panel(163, 67, 24, 27, 3, 'shade', 'shade'),
    line(197, 72, 236, 72, 4),
    line(197, 82, 248, 82, 3, 'glow', 0.6),
    line(197, 91, 226, 91, 3, 'glow', 0.4),
    spark(59, 89, 6),
    spark(256, 21, 7),
  ];
}

function input() {
  const keys = ['<g transform="translate(72 57) rotate(-7)">'];
  for (const [x, y, angle] of [
    [20, 24, -90],
    [62, 24, 180],
    [104, 24, 90],
    [62, -16, 0],
  ]) {
    keys.push(
      `<g transform="translate(${x} ${y})">`,
      panel(-18, -16, 36, 36, 7, 'shade'),
      panel(-18, -18, 36, 34, 7, angle ? 'base' : 'ink'),
      `<path transform="rotate(${angle})" class="stroke-${angle ? 'glow' : 'base'}" stroke-width="2.4" d="M0 7 V-8 M-6 -2 L0 -8 6 -2"/>`,
      '</g>',
    );
  }
  return [
    ...keys,
    '</g>',
    '<path class="ink stroke-glow" stroke-width="2" d="M211 20 L254 44 237 48 249 69 239 74 227 52 216 65Z"/>',
    spark(78, 39, 7),
    spark(269, 82, 5),
  ];
}

function displays() {
  return [
    panel(104, 19, 131, 75, 8),
    line(169, 94, 169, 102, 7),
    line(148, 103, 190, 103, 4),
    spark(78, 70, 5),
    spark(265, 34, 6),
  ];
}

function sound() {
  const bars = [];
  for (let i = -21; i <= 21; i++) {
    const x = 169 + i * 6;
    const amplitude = 2 + Math.exp(-0.005 * i * i) * (11 + 14 * Math.cos(i * 0.69) ** 2);
    bars.push(
      line(
        x,
        (56 - amplitude).toFixed(2),
        x,
        (56 + amplitude).toFixed(2),
        3.5,
        i % 3 ? 'ink' : 'glow',
        Math.abs(i) > 10 ? 0.5 : 1,
      ),
    );
  }
  return [...bars, spark(91, 83, 5), spark(244, 27, 7)];
}

function connections() {
  return [
    line(75, 67, 112, 26, 3, 'muted'),
    line(112, 26, 169, 58, 3),
    line(169, 58, 122, 93, 3),
    line(169, 58, 222, 24, 3),
    line(169, 58, 239, 85, 3),
    line(239, 85, 270, 49, 3, 'muted'),
    dot(75, 67, 6, 'glow'),
    dot(112, 26, 10),
    dot(122, 93, 8, 'glow'),
    dot(169, 58, 20, 'base'),
    dot(169, 58, 14),
    dot(169, 58, 7, 'glow'),
    dot(222, 24, 8, 'glow'),
    dot(239, 85, 11),
    dot(270, 49, 6, 'glow'),
    spark(80, 23, 5),
    spark(195, 96, 6),
  ];
}

function onlineAccounts() {
  return [
    line(117, 58, 209, 58, 4, 'muted'),
    panel(89, 30, 54, 56, 15, 'shade'),
    dot(116, 49, 8, 'glow'),
    '<path d="M101 72a15 13 0 0 1 30 0Z" class="ink"/>',
    panel(178, 23, 64, 68, 12),
    line(179, 43, 241, 43, 2),
    line(194, 17, 194, 31, 5, 'glow'),
    line(226, 17, 226, 31, 5, 'glow'),
    '<path d="M196 65l10 10 19-20" class="stroke-ink" stroke-width="5"/>',
    spark(157, 25, 8),
    spark(160, 88, 5),
  ];
}

function security() {
  return [
    '<path class="stroke-muted" stroke-dasharray="3 6" d="M83 82 Q62 40 104 20 M226 98 Q268 74 247 32"/>',
    dot(83, 82, 3, 'glow'),
    dot(247, 32, 3, 'glow'),
    '<path class="shade stroke-ink" stroke-width="2.5" d="M165 8 Q184 22 211 23 V56 Q211 91 165 110 Q119 91 119 56 V23 Q146 22 165 8Z"/>',
    '<path class="stroke-glow" stroke-width="5" d="M152 53 V43 A13 13 0 0 1 178 43 V53"/>',
    panel(143, 52, 44, 34, 8, 'ink', 'glow'),
    dot(165, 66, 4, 'base'),
    line(165, 68, 165, 76, 3, 'base'),
    spark(72, 52, 6),
    spark(262, 72, 7),
  ];
}

function system() {
  const rows = [true, false, true].flatMap((on, i) => {
    const y = 35 + 23 * i;
    return [
      line(137, y, 137 + [34, 26, 30][i], y, 4, 'glow'),
      panel(177, y - 6, 24, 12, 6, on ? 'ink' : 'shade', on ? 'ink' : 'muted'),
      dot(on ? 195 : 183, y, 3.5, on ? 'base' : 'glow'),
    ];
  });
  return [
    panel(111, 14, 108, 88, 12),
    ...rows,
    // Language and region.
    '<circle cx="104" cy="42" r="23" class="shade stroke-ink" stroke-width="2"/>',
    '<path class="stroke-glow" d="M104 19 V65 M81 42 H127 M85 30 H123 M85 54 H123"/>',
    '<ellipse cx="104" cy="42" rx="11" ry="23" class="stroke-glow"/>',
    // Clipboard.
    panel(213, 53, 41, 50, 7, 'ink', 'glow'),
    panel(224, 48, 19, 10, 4, 'base', 'glow'),
    line(222, 70, 245, 70, 3, 'base'),
    line(222, 79, 245, 79, 3, 'base'),
    line(222, 88, 236, 88, 3, 'base'),
    spark(82, 88, 6),
    spark(251, 27, 7),
  ];
}

// One 40 px puzzle piece at (x, y). Each edge is 1 (knob out), -1 (socket in) or 0 (flat), clockwise from the top.
function piece(x, y, [top, right, bottom, left], fill, stroke, extra = '') {
  const s = 40;
  const edge = ([dx, dy], kind) => {
    // Offsets along the edge and outward from it (the outward normal of a clockwise outline).
    const p = (along, out) => `${dx * along + dy * out * kind} ${dy * along - dx * out * kind}`;
    if (!kind) return `l${p(s, 0)}`;
    // A symmetric knob between 14 and 26 along the edge, 13 px tall.
    return `l${p(14, 0)} c${p(-2, 6)} ${p(-6, 13)} ${p(6, 13)} c${p(12, 0)} ${p(8, -7)} ${p(6, -13)} l${p(14, 0)}`;
  };
  const d = `M${x} ${y} ${edge([1, 0], top)} ${edge([0, 1], right)} ${edge([-1, 0], bottom)} ${edge([0, -1], left)}Z`;
  return `<path ${extra} class="${fill} stroke-${stroke}" stroke-width="2" d="${d}"/>`;
}

function extensions() {
  // A 2×2 puzzle with its last piece about to drop in.
  return [
    piece(110, 10, [0, 1, -1, 0], 'base', 'ink'),
    piece(150, 10, [0, 0, 1, -1], 'shade', 'ink'),
    piece(110, 50, [1, -1, 0, 0], 'shade', 'ink'),
    piece(181, 63, [-1, 0, 0, 1], 'ink', 'glow', 'transform="rotate(10 201 83)"'),
    spark(84, 40, 6),
    spark(240, 32, 7),
    spark(246, 96, 5),
  ];
}

// The welcome screen places the brand mark in the middle of the scene.
function welcome() {
  return [
    dot(165, 58, 84, 'ink', 0.045),
    dot(165, 58, 67, 'ink', 0.07),
    dot(165, 58, 50, 'ink', 0.095),
    dot(165, 58, 39, 'base'),
    '<circle cx="165" cy="58" r="39" class="stroke-ink" opacity=".38"/>',
    // Color swatches.
    '<g transform="translate(59 57) rotate(-17)">',
    panel(-35, -20, 54, 40, 6),
    panel(-29, -14, 42, 18, 3, 'shade', 'shade'),
    '<path class="ink" d="M-29 1L-19 -9L-8 1L0 -5L13 4H-26Q-29 4-29 1Z"/>',
    dot(5, -9, 2.5, 'glow'),
    line(-27, 12, -15, 12, 3, 'muted'),
    line(-8, 12, -4, 12, 3, 'glow'),
    '</g>',
    '<g transform="translate(77 74) rotate(9)">',
    panel(-20, -8, 40, 16, 8, 'base', 'glow'),
    dot(-11, 0, 4), dot(0, 0, 4, 'glow'), dot(11, 0, 4, 'muted'),
    '</g>',
    // A window on the new desktop.
    '<g transform="translate(271 56) rotate(12)">',
    panel(-27, -20, 54, 40, 6),
    line(-20, -13, -15, -13, 3),
    dot(-9, -13, 1.5, 'muted'),
    line(9, -13, 20, -13, 2, 'glow'),
    panel(-20, -6, 14, 19, 3, 'shade', 'shade'),
    line(1, -3, 17, -3, 3),
    line(1, 4, 12, 4, 3, 'muted'),
    line(1, 11, 19, 11, 3, 'muted'),
    '</g>',
    '<path class="ink stroke-base" stroke-width="2.5" d="M272 57L294 71L284 73L281 84Z"/>',
    spark(99, 22, 6), spark(11, 85, 4), spark(229, 83, 6),
    spark(314, 32, 4), spark(302, 95, 3), spark(211, 13, 3),
    dot(83, 33, 2), dot(106, 92, 3, 'muted'), dot(222, 38, 2.4, 'glow'),
    dot(241, 17, 1.8), dot(324, 58, 2, 'muted'), dot(13, 22, 2, 'muted'),
  ];
}

function badge() {
  return [
    dot(165, 58, 95, 'ink', 0.06),
    dot(165, 58, 70, 'ink', 0.09),
    spark(58, 43, 13), spark(253, 113, 10),
    dot(85, 125, 6, 'shade'), dot(271, 8, 6, 'ink'),
  ];
}

mkdirSync(directory, { recursive: true });
const styles = Object.entries(colors).map(
  ([role, color]) => `.${role} { fill: ${color} } .stroke-${role} { stroke: ${color} }`,
);
for (const [id, draw] of Object.entries({
  personal, 'bars-panels': barsPanels, desktop, workflow, input, displays, sound, connections,
  'online-accounts': onlineAccounts, security, system, extensions, welcome, badge,
})) {
  // Leave vertical bleed for a center crop at narrow window sizes.
  const centered = draw === welcome || draw === badge;
  const left = centered ? -65 : -140;
  const svg = [
    '<!-- Generated by tools/generate-banners.js -->',
    `<svg xmlns="http://www.w3.org/2000/svg" viewBox="${left} -42 460 200" fill="none" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round">`,
    '  <style>',
    ...styles.map((rule) => '    ' + rule),
    '  </style>',
    ...(centered ? draw() : [
      dot(165, 58, 184, 'ink', 0.05),
      dot(165, 58, 122, 'ink', 0.06),
      dot(165, 58, 86, 'ink', 0.07),
      ...draw(),
    ]).map((shape) => '  ' + shape),
    '</svg>',
    '',
  ];
  writeFileSync(new URL(id + '.svg', directory), svg.join('\n'));
}
