import assert from 'node:assert/strict';
import test from 'node:test';
import { buildDocs } from '../sites/docs/lib/content.ts';
import { searchDocs } from '../sites/docs/lib/search.ts';

const sources = {
  'README.md': '# Home\n\nWelcome.\n\n- [Layouts](umbriel/layout.md "Compare layouts")',
  'umbriel/layout.md': '---\nprogram: Umbriel\norder: 1\n---\n# Layouts\n\nSee [keys](input/keys.md#bind).',
  'umbriel/input/keys.md': '---\nprogram: Umbriel\norder: 2\n---\n# Keys\n\n## Bind\n\nUse Super.',
  'dev/umbriel/input/keys.md': '---\nprogram: Umbriel\norder: 2\n---\n# Keys\n\n## Bind\n\nUse Alt.',
  'dev/umbriel/tabs.md': '---\nprogram: Umbriel\norder: 3\n---\n# Tabs',
  'luciole/files.md': '---\nprogram: Luciole\n---\n# Files\n\n## Open a tab\n\nPress Ctrl+T.'
};

test('page order, project links and guide cards come from Markdown', () => {
  const { articles } = buildDocs(sources);
  const home = articles.get('')!;
  assert.equal(home.article.link.href, '/');
  assert.equal(home.devHref, '/dev/');
  assert.deepEqual(home.article.blocks, [{ type: 'guides', links: [
    { ...articles.get('umbriel/layout')!.article.link, description: 'Compare layouts' }
  ] }]);
  assert.deepEqual(home.programs.map(page => page.program).sort(), ['Luciole', 'Pollen', 'Umbriel']);
  const layout = articles.get('umbriel/layout')!;
  assert.deepEqual(layout.navigation.map(page => page.label), ['Layouts', 'Keys']);
  assert.match(layout.article.lead, /href="\/umbriel\/input\/keys\/#bind"/);
});

test('Dev inherits pages, resolves links inside the branch and keeps overrides out of Release', () => {
  const { articles } = buildDocs(sources);
  const dev = articles.get('dev/umbriel/layout')!;
  assert.equal(dev.releaseHref, '/umbriel/layout/');
  assert.match(dev.article.lead, /href="\/dev\/umbriel\/input\/keys\/#bind"/);
  assert.deepEqual(dev.navigation.map(page => page.label), ['Layouts', 'Keys', 'Tabs']);
  assert.match(JSON.stringify(articles.get('dev/umbriel/input/keys')!.article.blocks), /Use Alt/);
  assert.match(JSON.stringify(articles.get('umbriel/input/keys')!.article.blocks), /Use Super/);
  assert.equal(articles.has('umbriel/tabs'), false);
  assert.equal(articles.get('dev/umbriel/tabs')!.releaseHref, '/umbriel/layout/');
});

test('local images, code fences and repeated heading anchors render independently', () => {
  const { articles } = buildDocs({
    'guide/README.md': '# Files\n\nA tour.\n\n## View\n\n![Pane](pane.webp)\n\n## View\n\n```sh\nls -l\n```'
  }, { 'guide/pane.webp': '/images/pane.webp', 'dev/guide/pane.webp': '/images/new.webp' });
  const guide = articles.get('guide')!.article;
  assert.deepEqual(guide.headings.map(h => h.id), ['view', 'view-2']);
  assert.match(JSON.stringify(guide.blocks), /images\/pane.webp/);
  assert.match(JSON.stringify(articles.get('dev/guide')!.article.blocks), /images\/new.webp/);
  assert.deepEqual(guide.blocks.at(-1), { type: 'code', language: 'sh', text: 'ls -l' });
});

test('search finds headings, page names and body text across programs', () => {
  const { search } = buildDocs(sources);
  const release = search.filter(entry => !entry.href.startsWith('/dev/'));
  assert.equal(searchDocs(release, 'LUCIOLE ctrl')[0].href, '/luciole/files/#open-a-tab');
  assert.equal(searchDocs(release, 'umbriel keys')[0].href, '/umbriel/input/keys/');
  assert.equal(searchDocs(release, 'no match').length, 0);
  assert.equal(searchDocs(release, '').length, 4);
});

test('invalid input fails with a useful message and raw HTML is escaped', () => {
  assert.throws(() => buildDocs({ 'intro.md': 'No title' }), /intro.md/);
  assert.throws(() => buildDocs({ 'intro.md': '# Intro\n\n[Bad](missing.md)' }), /missing.md/);
  assert.throws(() => buildDocs({ 'intro.md': '# A', 'intro/README.md': '# B' }), /Duplicate/);
  const { articles } = buildDocs({ 'intro.md': '# Intro\n\n<p>Text</p>' });
  assert.match(JSON.stringify(articles.get('intro')!.article.blocks), /&lt;p&gt;/);
});
