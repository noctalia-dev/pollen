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
    '<g transform="translate(201 73) rotate(39)">',
    '<path class="ink stroke-glow" d="M-7 -13 Q-6 -44 -3 -68 A3 3 0 0 1 3 -68 Q6 -44 7 -13Z"/>',
    panel(-8, -14, 16, 14, 3, 'base', 'glow'),
    line(-7, -7, 7, -7, 2, 'glow'),
    '<path class="ink stroke-glow" d="M-6 0 C-22 13 -7 22 -6 33 C9 24 16 11 6 0Z"/>',
    '</g>',
    spark(75, 38, 6),
    spark(252, 76, 7),
  ];
}

function surfaces() {
  return [
    panel(79, 16, 173, 85, 11),
    line(91, 28, 239, 28, 9, 'shade'),
    dot(94, 28, 2),
    dot(102, 28, 2, 'glow'),
    dot(110, 28, 2, 'glow'),
    line(223, 28, 234, 28, 2, 'glow'),
    panel(99, 43, 78, 43, 6, 'shade', 'shade'),
    dot(116, 58, 8),
    line(133, 56, 159, 56, 4, 'glow'),
    line(133, 63, 149, 63, 2, 'glow', 0.4),
    line(109, 77, 164, 77, 3),
    panel(192, 41, 85, 31, 8, 'ink', 'glow'),
    dot(208, 56, 7, 'base'),
    line(223, 53, 262, 53, 4, 'base'),
    line(223, 61, 243, 61, 3, 'base', 0.55),
    spark(61, 62, 7),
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

function devices() {
  const sound = [];
  for (let i = -21; i <= 21; i++) {
    const x = 169 + i * 6;
    const amplitude = 2 + Math.exp(-0.005 * i * i) * (11 + 14 * Math.cos(i * 0.69) ** 2);
    sound.push(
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
  return [
    panel(104, 19, 131, 75, 8),
    line(169, 94, 169, 102, 7),
    line(148, 103, 190, 103, 4),
    ...sound,
    spark(265, 34, 6),
  ];
}

function connections() {
  return [
    '<path class="stroke-muted" stroke-dasharray="3 6" d="M92 67 Q106 100 149 93 M181 23 Q228 19 242 54"/>',
    dot(110, 87, 3, 'glow'),
    dot(219, 28, 3, 'glow'),
    '<g transform="translate(165 58) rotate(-17)">',
    '<circle r="44" class="shade stroke-ink" stroke-width="2.5"/>',
    '<ellipse rx="21" ry="44" class="stroke-ink"/>',
    '<path class="stroke-ink" d="M-44 0H44 M0 -44V44 M-37 -24Q0 -13 37 -24 M-37 24Q0 13 37 24"/>',
    dot(21, 0, 4, 'glow'),
    dot(-19, 20, 4, 'glow'),
    '</g>',
    panel(75, 15, 59, 45, 13, 'base', 'glow'),
    '<path class="stroke-ink" stroke-width="4" d="M88 33Q104 19 120 33 M94 40Q104 31 114 40"/>',
    dot(104, 47, 3, 'glow'),
    panel(196, 53, 46, 49, 13, 'ink', 'glow'),
    '<path class="stroke-base" stroke-width="3" d="M211 69L228 85L218 93V62L228 70L211 86"/>',
    spark(68, 80, 6),
    spark(260, 42, 7),
  ];
}

function system() {
  const pins = [];
  for (const i of [-1, 0, 1]) {
    for (const side of [-1, 1]) {
      const x = 161 + side * 49;
      const y = 58 + i * 19;
      pins.push(
        line(x, y, x + side * 35, y, 2, 'ink', 0.56),
        line(x + side * 35, y, x + side * 52, 58 + i * 33, 2, 'ink', 0.56),
        dot(x + side * 52, 58 + i * 33, 4, 'glow'),
      );
    }
  }
  for (let x = 125; x <= 197; x += 12) pins.push(line(x, 4, x, 112, 3, 'ink', 0.55));
  return [
    ...pins,
    panel(111, 13, 100, 90, 14),
    panel(126, 26, 70, 64, 9, 'shade', 'shade'),
    panel(140, 37, 17, 17, 4, 'glow', 'glow'),
    panel(165, 37, 17, 17, 4, 'ink'),
    panel(140, 62, 17, 17, 4, 'glow', 'glow'),
    panel(165, 62, 17, 17, 4, 'glow', 'glow'),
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
  // A 2×2 puzzle with its last piece lifted out and about to drop in.
  return [
    piece(105, 18, [0, 1, -1, 0], 'base', 'ink'),
    piece(145, 18, [0, 0, 1, -1], 'shade', 'ink'),
    piece(105, 58, [1, -1, 0, 0], 'shade', 'ink'),
    piece(145, 58, [-1, 0, 0, 1], 'none', 'muted', 'stroke-dasharray="4 4"'),
    piece(205, 34, [-1, 0, 0, 1], 'ink', 'glow', 'transform="rotate(-10 225 54)"'),
    '<path class="stroke-glow" stroke-width="2" opacity="0.6" d="M199 92 Q190 100 180 101 M207 96 Q200 104 192 106"/>',
    spark(80, 34, 6),
    spark(262, 30, 7),
    spark(250, 100, 5),
  ];
}

mkdirSync(directory, { recursive: true });
const styles = Object.entries(colors).map(
  ([role, color]) => `.${role} { fill: ${color} } .stroke-${role} { stroke: ${color} }`,
);
for (const [id, draw] of Object.entries({ personal, surfaces, workflow, input, devices, connections, system, extensions })) {
  // Leave vertical bleed for a center crop at narrow window sizes.
  const svg = [
    '<!-- Generated by tools/generate-banners.js -->',
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="-140 -42 460 200" fill="none" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round">',
    '  <style>',
    ...styles.map((rule) => '    ' + rule),
    '  </style>',
    ...[
      dot(165, 58, 184, 'ink', 0.05),
      dot(165, 58, 122, 'ink', 0.06),
      dot(165, 58, 86, 'ink', 0.07),
      ...draw(),
    ].map((shape) => '  ' + shape),
    '</svg>',
    '',
  ];
  writeFileSync(new URL(id + '.svg', directory), svg.join('\n'));
}
