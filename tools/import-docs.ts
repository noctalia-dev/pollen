// TEMPORARY: one-time migration of the Umbriel and Luciole user docs into docs/.
// Run it once at the switch-over, commit the result, and delete this script in the same commit.
// Until then, fix the docs in the source projects: every run overwrites docs/umbriel/ and docs/luciole/.
//
// Usage: node tools/import-docs.ts [directory holding the umbriel and luciole checkouts, default ..]
import { cpSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, writeFileSync } from 'node:fs';
import { join, resolve } from 'node:path';

const root = resolve(import.meta.dirname, '..');
const sources = resolve(root, process.argv[2] ?? '..');

// Sidebar sections in order, each with its pages in order. index becomes the folder's README.md.
const projects: Record<string, Record<string, string[]>> = {
  umbriel: {
    'Getting started': ['index', 'installation', 'building', 'getting-started', 'keybinds', 'configuration', 'troubleshooting'],
    Layouts: ['layout', 'layout-scrolling', 'layout-dwindle', 'layout-master', 'layout-stacking'],
    Workspaces: ['workspaces', 'workspaces-switching', 'workspaces-moving', 'workspaces-setups', 'workspaces-configuration', 'workspaces-overview', 'spread-overview'],
    Windows: ['window-states', 'tab-groups', 'scratchpad', 'title-bars', 'pointer-and-focus', 'xwayland'],
    Rules: ['window-rules', 'window-rules-placement', 'window-rules-behavior', 'window-rules-appearance', 'layer-rules'],
    'Displays and input': ['outputs', 'display-features', 'input', 'streaming'],
    Appearance: ['appearance', 'animation', 'effects'],
    Advanced: ['actions', 'ipc', 'security']
  },
  luciole: {
    'Getting started': ['index', 'installation', 'building', 'getting-started', 'keybinds', 'troubleshooting'],
    Browsing: ['navigation', 'views', 'sidebar', 'tabs-and-windows', 'recent', 'preview-and-properties', 'opening-files'],
    Files: ['file-operations', 'undo-redo', 'trash', 'archives', 'disk-usage', 'network', 'file-picker'],
    Customizing: ['settings', 'configuration', 'theming', 'scripts']
  }
};

function convert(text: string, project: string): string {
  const repo = `https://github.com/noctalia-dev/${project}/blob/main/`;
  return text
    // Repository files outside docs/user/ are not on the site: link them on GitHub.
    .replace(/\]\(\.\.\/\.\.\/([^)]+)\)/g, `](${repo}$1)`)
    .replace(/\]\(\.\.\/design\/([^)]+)\)/g, `](${repo}docs/design/$1)`)
    .replace(/\]\(index\.md/g, '](README.md')
    // The site renders the H1 as the page title, without an anchor.
    .replace('](animation.md#animation)', '](animation.md)')
    // The old sync script's tab groups: a comment marker, then one #### heading per tab.
    .replace(/^<!-- tabs: [a-z-]+ -->\n+([\s\S]*?)\n*<!-- \/tabs -->$/gm,
      (_, body: string) => `::: tabs\n${body.replace(/^#### (.+)\n+/gm, '== $1\n')}\n:::`)
    // A plain block quote is the site's callout; drop the GitHub marker line.
    .replace(/^> \[!(NOTE|TIP|IMPORTANT|WARNING|CAUTION)\]\s*\n/gm, '');
}

let index = readFileSync(join(root, 'docs/README.md'), 'utf8');

for (const [project, sections] of Object.entries(projects)) {
  const src = join(sources, project, 'docs/user');
  if (!existsSync(src)) throw new Error(`${src} not found; pass the directory holding the ${project} checkout`);

  const listed = Object.values(sections).flat();
  const found = readdirSync(src).filter((f) => f.endsWith('.md')).map((f) => f.slice(0, -3));
  const unlisted = found.filter((name) => !listed.includes(name));
  const missing = listed.filter((name) => !found.includes(name));
  if (unlisted.length || missing.length) {
    throw new Error(`${project}: add ${unlisted.join(', ') || 'nothing'} to a section, remove ${missing.join(', ') || 'nothing'}`);
  }

  const dest = join(root, 'docs', project);
  rmSync(dest, { recursive: true, force: true });
  mkdirSync(dest, { recursive: true });
  cpSync(join(src, 'assets'), join(dest, 'assets'), { recursive: true });

  for (const [section, names] of Object.entries(sections)) {
    names.forEach((name, i) => {
      const body = convert(readFileSync(join(src, `${name}.md`), 'utf8'), project);
      const file = name === 'index' ? 'README.md' : `${name}.md`;
      writeFileSync(join(dest, file), `---\nsection: ${section}\norder: ${i + 1}\n---\n\n${body}`);
    });
  }

  const entry = new RegExp(`(- folder: ${project}\\n(?:\\s+\\w+: .*\\n)*?\\s+sections: ).*`);
  if (!entry.test(index)) throw new Error(`docs/README.md lists no ${project} program`);
  index = index.replace(entry, `$1[${Object.keys(sections).join(', ')}]`);
}

writeFileSync(join(root, 'docs/README.md'), index);
