import assert from 'node:assert/strict';
import test from 'node:test';
import { buildDocs, unreleasedLines } from '#lib/docs/content.ts';
import { searchDocs } from '#lib/docs/search.ts';

const home = `---
section: Start
sections: [Start, Basics, Input, Files]
reference: [Options]
---
# Home`;

const sources = {
  'README.md': `${home}\n\nWelcome.\n\n- [Layouts](umbriel/layout.md "Compare layouts")`,
  'umbriel/layout.md': '---\nsection: Basics\n---\n# Layouts\n\nSee [keys](input/keys.md#bind).',
  'umbriel/input/keys.md': '---\nsection: Input\norder: 1\n---\n# Keys\n\n## Bind\n\nUse Super.',
  'luciole/files.md': '---\nsection: Files\nicon: folder\n---\n# Files\n\n## Open a tab\n\nPress Ctrl+T.'
};

test('page order, project links and guide cards come from Markdown', () => {
  const { articles } = buildDocs(sources);
  const home = articles.get('')!;
  assert.equal(home.article.link.href, '/');
  assert.deepEqual(home.article.blocks, [{ type: 'guides', links: [
    { ...articles.get('umbriel/layout')!.article.link, description: 'Compare layouts' }
  ] }]);
  const layout = articles.get('umbriel/layout')!;
  assert.deepEqual(layout.navigation.map(page => page.label), ['Home', 'Layouts', 'Keys', 'Files']);
  assert.match(layout.article.lead, /href="\/umbriel\/input\/keys\/#bind"/);
});

test('reference pages resolve the editable file independently of the docs tab', () => {
  const index = home.replace('sections:', 'configFiles:\n  windows: ~/.config/umbriel/config.toml\n  colors: ~/.config/luciole/colors.toml\nsections:');
  const reference = (key: string) => `---\nsection: Start\nconfig: ${key}\n---\n# Preferences`;
  const { articles } = buildDocs({
    'README.md': index, 'windows.md': reference('windows'), 'palette.md': reference('colors')
  });
  assert.equal(articles.get('')!.article.configFile, undefined);
  assert.equal(articles.get('windows')!.article.configFile, '~/.config/umbriel/config.toml');
  assert.equal(articles.get('palette')!.article.configFile, '~/.config/luciole/colors.toml');
  assert.throws(() => buildDocs({ 'README.md': index, 'test.md': reference('missing') }), /test.md: unknown config/);
});

test('a task can link to an individual reference key in the current docs version', () => {
  const index = home.replace('sections:', 'configFiles:\n  files: ~/.config/luciole/config.toml\nsections:');
  const task = '---\nsection: Files\nreferences:\n  Folder view: reference/files.md#browser.view_mode\n---\n# Browse';
  const file = '---\nsection: Files\nconfig: files\n---\n# Options\n\n## `[browser]`\n\n| Key | Type | Default | Meaning |\n| --- | --- | --- | --- |\n| `view_mode` | enum | `"list"` | List or grid. |';
  const { articles } = buildDocs({
    'README.md': index, 'luciole/browse.md': task, 'luciole/reference/files.md': file
  }, {}, { base: '/docs/0.4' });
  assert.deepEqual(articles.get('luciole/browse')!.article.references, [
    { label: 'Folder view', href: '/docs/0.4/luciole/reference/files/#browser.view_mode' }
  ]);
  const table = articles.get('luciole/reference/files')!.article.blocks[1];
  assert.equal(table.type, 'html');
  assert.match(table.html, /<td id="browser\.view_mode"><code>view_<wbr>mode<\/code>/);
  assert.throws(() => buildDocs({ 'README.md': index, 'luciole/browse.md': task }), /browse.md: unknown reference target/);
});

test('reference key tables need a type and a default', () => {
  const index = home.replace('sections:', 'configFiles:\n  files: ~/.config/luciole/config.toml\nsections:');
  const options = (table: string) => buildDocs({
    'README.md': index, 'reference/files.md': `---\nsection: Options\nconfig: files\n---\n# Options\n\n## \`[browser]\`\n\n${table}`
  });
  assert.throws(() => options('| Key | Meaning |\n| --- | --- |\n| `view_mode` | List or grid. |'),
    /reference\/files.md: a Key table needs Key, Type, Default and description columns/);
  assert.throws(() => options('| Key | Type | Default | Meaning |\n| --- | --- | --- | --- |\n| `view_mode` |  | `"list"` | List or grid. |'),
    /give `view_mode` a type/);
});

test('reference pages follow the guides and are labeled in search', () => {
  const { articles, search } = buildDocs({ ...sources, 'reference/options.md': '---\nsection: Options\n---\n# Options' });
  const options = articles.get('reference/options')!;
  assert.equal(options.article.link.reference, true);
  assert.equal(articles.get('luciole/files')!.article.link.reference, false);
  assert.equal(articles.get('')!.navigation.at(-1), options.article.link);
  assert.equal(searchDocs(search, 'options')[0].section, 'Options reference');
});

test('an index page can link to task guides while ordinary lists stay lists', () => {
  const { articles } = buildDocs({
    ...sources,
    'umbriel/README.md': '---\nsection: Basics\norder: 1\n---\n# Start\n\n- [Use the keyboard](input/keys.md "Try a shortcut")\n\n## More\n\n- [Layouts](layout.md)'
  }, {}, { base: '/docs' });
  const blocks = articles.get('umbriel')!.article.blocks;
  assert.equal(blocks[0].type, 'guides');
  assert.equal(blocks[0].links[0].href, '/docs/umbriel/input/keys/');
  assert.equal(blocks[2].type, 'html');
  assert.match(blocks[2].html, /<ul>/);
});

test('table names keep underscores in the outline and search without changing existing links', () => {
  const { articles, search } = buildDocs({
    'README.md': home + '\n\nTry searching for `control_center.show_avatar_border`.\n\n## `[control_center]`\n\n| Key | Purpose |\n| --- | --- |\n| `show_avatar_border` | Outline the avatar. |'
  });
  assert.deepEqual(articles.get('')!.article.headings[0], { id: 'controlcenter', title: '[control_center]', depth: 2 });
  for (const query of ['show_avatar_border', 'control_center.show_avatar_border', 'control_center show_avatar_border']) {
    assert.equal(searchDocs(search, query)[0].href, '/#controlcenter');
  }
});

test('search puts names before mentions and links to the setting or command', () => {
  const key = (name: string, text: string) => `| Key | Type | Default | Meaning |\n| --- | --- | --- | --- |\n| \`${name}\` | string |  | ${text} |`;
  const { search } = buildDocs({
    'README.md': home.replace('sections:', 'configFiles:\n  files: ~/.config/x.toml\nsections:'),
    'sound.md': '---\nsection: Basics\n---\n# Sound\n\nPick a device.\n\n## Devices\n\nChoose an output.\n\n## More\n\nAnother output.',
    'wireless.md': '---\nsection: Basics\n---\n# Connect to Wi-Fi',
    'reference/icons.md': `---\nsection: Options\nconfig: files\n---\n# Icons\n\n## \`[icons]\`\n\n${key('output', 'Preferred display.')}`,
    'reference/screens.md': `---\nsection: Options\nconfig: files\n---\n# Screens\n\n## \`[output.<name>]\`\n\n${key('scale', 'Zoom.')}`,
    'reference/commands.md': '---\nsection: Options\n---\n# Commands\n\n## Volume up\n\n| Command | Meaning |\n| --- | --- |\n| `mic-volume-up [step]` | Raise the microphone. |\n| `volume-up [step]` | Raise it. |'
  });
  const hrefs = (query: string) => searchDocs(search, query).map(hit => hit.href);
  assert.deepEqual(hrefs('output').slice(0, 2), ['/reference/screens/#output-name', '/reference/icons/#icons.output']);
  assert.deepEqual(hrefs('output').filter(href => href.startsWith('/sound/')), ['/sound/#devices']);
  assert.equal(hrefs('outputs')[0], '/reference/screens/#output-name');
  assert.equal(hrefs('icons.output')[0], '/reference/icons/#icons.output');
  assert.deepEqual(hrefs('volume up').slice(0, 2), ['/reference/commands/#volume-up', '/reference/commands/#command-volume-up']);
  assert.equal(hrefs('how to pick a device')[0], '/sound/');
  assert.equal(hrefs('wifi')[0], '/wireless/');
  assert.equal(hrefs('wi-fi')[0], '/wireless/');
  const mention = searchDocs(search, 'another')[0];
  assert.deepEqual(mention.excerpt.filter(part => part.marked).map(part => part.text), ['Another']);
});

test('blocks changed since the latest release are marked, new pages get a badge', () => {
  const unreleased = unreleasedLines([
    'diff --git a/docs/umbriel/input/keys.md b/docs/umbriel/input/keys.md',
    '--- a/docs/umbriel/input/keys.md',
    '+++ b/docs/umbriel/input/keys.md',
    '@@ -9 +9 @@',
    '-Use Alt.',
    '+Use Super.',
    'diff --git a/docs/luciole/files.md b/docs/luciole/files.md',
    'new file mode 100644',
    '--- /dev/null',
    '+++ b/docs/luciole/files.md',
    '@@ -0,0 +1,3 @@'
  ].join('\n'));
  assert.deepEqual(unreleased, new Map<string, Set<number> | 'page'>([['umbriel/input/keys.md', new Set([9])], ['luciole/files.md', 'page']]));
  const { articles } = buildDocs(sources, {}, { unreleased });
  const keys = articles.get('umbriel/input/keys')!;
  assert.deepEqual(keys.article.blocks.map(block => 'html' in block && [block.html, block.unreleased]),
    [['<h2 id="bind">Bind</h2>', false], ['<p>Use Super.</p>\n', true]]);
  assert.equal(keys.article.link.unreleased, false);
  assert.equal(articles.get('luciole/files')!.article.link.unreleased, true);
});

test('a release snapshot serves every link under its base path', () => {
  const { articles, versions } = buildDocs({ ...sources, 'README.md': sources['README.md'].replace('section: Start', 'section: Start\nversions: ["0.3", "0.2"]') }, {}, { base: '/0.3' });
  assert.deepEqual(versions, ['0.3', '0.2']);
  assert.equal(articles.get('')!.article.link.href, '/0.3/');
  assert.match(articles.get('umbriel/layout')!.article.lead, /href="\/0.3\/umbriel\/input\/keys\/#bind"/);
});

test('section order comes from README.md, page order applies inside a section', () => {
  const { articles } = buildDocs({
    'README.md': home,
    'umbriel/b.md': '---\nsection: Input\norder: 1\n---\n# B',
    'umbriel/a.md': '---\nsection: Basics\norder: 9\n---\n# A',
    'umbriel/c.md': '---\nsection: Basics\norder: 2\n---\n# C'
  });
  assert.deepEqual(articles.get('umbriel/a')!.navigation.map(page => page.label), ['Home', 'C', 'A', 'B']);
});

test('local images, code fences and repeated heading anchors render independently', () => {
  const { articles } = buildDocs({
    'README.md': home,
    'umbriel/README.md': '---\nsection: Basics\n---\n# Files\n\nA tour.\n\n## View\n\n![Pane](pane.webp)\n\n## View\n\n```sh\nls -l\n```'
  }, { 'umbriel/pane.webp': '/images/pane.webp' });
  const guide = articles.get('umbriel')!.article;
  assert.deepEqual(guide.headings.map(h => h.id), ['view', 'view-2']);
  assert.match(JSON.stringify(guide.blocks), /images\/pane.webp/);
  assert.partialDeepStrictEqual(guide.blocks.at(-1), { type: 'code', language: 'sh', text: 'ls -l', unreleased: false });
});

test('code highlighting preserves source and escapes markup', () => {
  const source = '[workspaces]\nback_and_forth = true\ncross_output_switch = "<focus> & more"';
  const code = (language: string) => {
    const { articles } = buildDocs({ 'README.md': home + '\n\n```' + language + '\n' + source + '\n```' });
    const block = articles.get('')!.article.blocks[0];
    assert.equal(block.type, 'code');
    assert.equal(block.text, source);
    assert.match(block.html, /&lt;focus.*&amp; more/);
    return block.html;
  };
  const html = code('TOML');
  assert.match(html, /class="token table[^"]*">workspaces</);
  for (const language of ['', 'text', 'unknown']) assert.doesNotMatch(code(language), /<span/);
});

test('each table scrolls independently of the surrounding prose', () => {
  const table = '| Key | Default | Description |\n| --- | --- | --- |\n| `back_and_forth` | `false` | Switch back. |';
  const { articles } = buildDocs({ 'README.md': [home, 'Settings.', table, 'More settings.', table].join('\n\n') });
  const block = articles.get('')!.article.blocks[0];
  assert.equal(block.type, 'html');
  assert.match(block.html, /<div class="table-scroll key-list"><table>[\s\S]*<th>Default<\/th>/);
  assert.match(block.html, /<\/table>\s*<\/div>\s*<p>More settings\.<\/p>\s*<div class="table-scroll key-list"><table>/);
});

test('section links share IDs with formatted headings, the outline and versioned search results', () => {
  const { articles, search } = buildDocs({
    'README.md': home,
    'guide.md': '---\nsection: Start\n---\n# Guide\n\n## Open `Files`\n\n### Open Files\n\n#### More options'
  }, {}, { base: '/docs/0.3' });
  const { article } = articles.get('guide')!;
  const sections = article.blocks.filter(block => block.type === 'heading');
  assert.deepEqual(sections.map(block => block.heading.id), ['open-files', 'open-files-2', 'more-options']);
  assert.equal(sections[0].html, '<h2 id="open-files">Open <code>Files</code></h2>');
  assert.deepEqual(article.headings, sections.slice(0, 2).map(block => block.heading));
  assert.deepEqual(search.filter(entry => entry.heading).map(entry => entry.href),
    ['/docs/0.3/guide/#open-files', '/docs/0.3/guide/#open-files-2']);
});

test('tabs hold code blocks and resolved links, and reject outline headings', () => {
  const page = (body: string) => `---\nsection: Start\n---\n# Install\n\nPick yours.\n\n${body}`;
  const tabs = '::: tabs\n== Tumbleweed\n```sh\nzypper in umbriel\n```\n== Leap 16.1\nSee [home](README.md).\n\n#### Repository\n\nAdd it first.\n:::\n\nAfter the tabs.';
  const { articles } = buildDocs({ 'README.md': home, 'install.md': page(tabs) });
  const [block, after] = articles.get('install')!.article.blocks;
  assert.equal(block.type, 'tabs');
  if (block.type !== 'tabs') return;
  assert.deepEqual(block.tabs.map(tab => tab.label), ['Tumbleweed', 'Leap 16.1']);
  const command = block.tabs[0].blocks[0];
  assert.equal(command.type, 'code');
  assert.equal(command.language, 'sh');
  assert.equal(command.text, 'zypper in umbriel');
  assert.equal(command.unreleased, false);
  assert.match(JSON.stringify(block.tabs[1].blocks), /href=\\"\/\\".*<h4 id=\\"repository\\">/);
  assert.match(JSON.stringify(after), /After the tabs/);
  assert.deepEqual(articles.get('install')!.article.headings, []);

  const build = (body: string) => buildDocs({ 'README.md': home, 'install.md': page(body) });
  assert.throws(() => build('::: tabs\n== A\nText'), /install.md: close the tabs/);
  assert.throws(() => build('::: tabs\nText\n== A\nMore\n:::'), /install.md: start each tab/);
  assert.throws(() => build('::: tabs\n== A\n## Heading\n:::'), /install.md: use #### or smaller/);
  assert.throws(() => build('::: tabs\n== A\n[Bad](missing.md)\n:::'), /missing.md/);
});

test('search finds headings, page names and body text', () => {
  const { search } = buildDocs(sources);
  assert.equal(searchDocs(search, 'TAB ctrl')[0].href, '/luciole/files/#open-a-tab');
  assert.equal(searchDocs(search, 'keys')[0].href, '/umbriel/input/keys/');
  assert.equal(searchDocs(search, 'no match').length, 0);
  assert.equal(searchDocs(search, '').length, 4);
});

test('invalid input fails with a useful message and raw HTML is escaped', () => {
  const page = (body: string) => `---\nsection: Start\n---\n${body}`;
  const build = (files: Record<string, string>, icons?: string[]) => buildDocs({ 'README.md': home, ...files }, {}, { icons });
  assert.throws(() => build({ 'intro.md': page('No title') }), /intro.md/);
  assert.throws(() => build({ 'intro.md': page('# Intro\n\n[Bad](missing.md)') }), /missing.md/);
  assert.throws(() => build({ 'umbriel/a.md': '---\nsection: Basics\n---\n# A', 'umbriel/a/README.md': '---\nsection: Basics\n---\n# B' }), /Duplicate/);
  assert.throws(() => buildDocs({ 'intro.md': page('# Intro') }), /README.md: list the guide sections and the reference sections/);
  assert.throws(() => buildDocs({ 'README.md': home.replace('[Options]', '[Start]') }), /README.md: section "Start" is listed twice/);
  assert.throws(() => build({ 'reference/a.md': page('# A') }), /reference\/a.md: section "Start" is not listed under reference in README.md/);
  assert.throws(() => build({ 'a.md': '---\nsection: Options\n---\n# A' }), /a.md: section "Options" is not listed under sections in README.md/);
  assert.throws(() => build({ 'intro.md': '---\nsection: Start\nicon: nope\n---\n# Intro' }, ['home', 'layers', 'folder', 'book']),
    /intro.md: unknown icon "nope"/);
  const { articles } = build({ 'intro.md': page('# Intro\n\n<p>Text</p>') });
  assert.match(JSON.stringify(articles.get('intro')!.article.blocks), /&lt;p&gt;/);
});
