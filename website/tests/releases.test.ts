import assert from 'node:assert/strict';
import test from 'node:test';
import {
  decodeReleaseSnapshot, descriptiveReleaseName, fetchReleasePages, formatReleaseDate,
  prepareReleases, releaseHref, summarizeRelease, type GithubRelease
} from '../sites/pollen/lib/releases.ts';
import { renderMarkdown } from '../sites/pollen/lib/markdown.ts';

const release: GithubRelease = {
  tagName: 'v0.1.0', name: 'First release', publishedAt: '2026-12-01T22:30:00Z',
  htmlUrl: 'https://github.com/noctalia-dev/pollen/releases/tag/v0.1.0',
  body: '## Pollen v0.1.0\n\nA complete **desktop**.\n\n## Added\n\n- Panels', prerelease: false
};

function raw(tag: string, extra = {}) {
  return { tag_name: tag, name: tag, published_at: release.publishedAt, html_url: release.htmlUrl, body: '', prerelease: false, draft: false, ...extra };
}

test('follows GitHub pagination and excludes drafts and malformed releases', async () => {
  const requests: string[] = [];
  const releases = await fetchReleasePages(async url => {
    requests.push(url);
    return requests.length === 1
      ? Response.json([raw('v0.2.0'), raw('v0.3.0', { draft: true }), { tag_name: 'broken' }], { headers: { Link: '<https://api.github.com/next>; rel="next"' } })
      : Response.json([raw('v0.1.0')]);
  });
  assert.deepEqual(releases.map(item => item.tagName), ['v0.2.0', 'v0.1.0']);
  assert.equal(requests.length, 2);
  assert.match(requests[0], /repos\/noctalia-dev\/pollen\/releases\?per_page=100&page=1$/);
  assert.match(requests[1], /page=2$/);
});

test('rejects a failed later page rather than returning a truncated archive', async () => {
  let page = 0;
  await assert.rejects(fetchReleasePages(async () => ++page === 1
    ? Response.json([raw('v0.2.0')], { headers: { Link: '<https://api.github.com/next>; rel="next"' } })
    : new Response('Rate limited', { status: 429 })), /429/);
});

test('rejects unexpected API payloads and accepts an empty release list', async () => {
  await assert.rejects(fetchReleasePages(async () => Response.json({ message: 'Unexpected payload' })), /invalid release list/);
  assert.deepEqual(await fetchReleasePages(async () => Response.json([])), []);
});

test('normalizes prereleases, removes a repeated version heading, and sorts newest first', () => {
  const prepared = prepareReleases([
    release,
    { ...release, tagName: 'v0.2.0-rc.1', publishedAt: '2026-12-04T10:00:00Z' },
    { ...release, tagName: 'v0.2.0-alpha.1', publishedAt: '2026-12-03T10:00:00Z' }
  ]);
  assert.deepEqual(prepared.map(item => item.tagName), ['v0.2.0-rc.1', 'v0.2.0-alpha.1', 'v0.1.0']);
  assert.deepEqual(prepared.map(item => item.prerelease), [true, true, false]);
  assert.equal(prepared[0].body, 'A complete **desktop**.\n\n## Added\n\n- Panels');
  assert.match(release.body, /^## Pollen/);
});

test('keeps content headings that are not version headings', () => {
  const body = '## Added\n\n- Panels';
  assert.equal(prepareReleases([{ ...release, body }])[0].body, body);
});

test('release rows omit titles that repeat the version while keeping descriptive names', () => {
  assert.equal(descriptiveReleaseName('v5.6.0', 'v5.6.0', 'Noctalia'), '');
  assert.equal(descriptiveReleaseName('Noctalia 5.6.0', 'v5.6.0', 'Noctalia'), '');
  assert.equal(descriptiveReleaseName('A first look at Pollen', 'v0.1.0-alpha.1', 'Pollen'), 'A first look at Pollen');
});

test('saved snapshots exclude sample entries and invalid records', () => {
  assert.deepEqual(decodeReleaseSnapshot([release, { ...release, sample: true }, { ...release, publishedAt: 'invalid' }, null]), [release]);
  assert.deepEqual(decodeReleaseSnapshot({}), []);
});

test('summaries and links display cleanly and dates stay in UTC', () => {
  assert.equal(summarizeRelease('A **desktop** with [shared settings](https://example.com).\n\n## Added'), 'A desktop with shared settings.');
  assert.equal(formatReleaseDate('2026-12-01T23:30:00-03:00'), 'December 2, 2026');
  assert.equal(releaseHref('v0.1.0+preview/test'), '/releases/pollen/v0.1.0%2Bpreview%2Ftest');
  assert.equal(releaseHref('v5.6.0', 'noctalia'), '/releases/noctalia/v5.6.0');
});

test('fetches the selected project and keeps Noctalia legacy releases out of its archive', async () => {
  let requested = '';
  await fetchReleasePages(async url => { requested = url; return Response.json([]); }, 'luciole');
  assert.match(requested, /repos\/noctalia-dev\/luciole\/releases/);
  assert.deepEqual(prepareReleases([
    { ...release, tagName: 'v4.7.0' }, { ...release, tagName: 'v5.0.0' }
  ], 'noctalia').map(item => item.tagName), ['v5.0.0']);
  assert.equal(prepareReleases([{ ...release, body: '# Luciole v1.0.0\n\nFiles.' }], 'luciole')[0].body, 'Files.');
});

test('release Markdown renders formatting while neutralizing executable content', () => {
  const html = renderMarkdown('## Added\n\n- **Panels** and `themes`\n\n<script>alert(1)</script>\n\n[bad](javascript:alert%281%29)');
  assert.match(html, /<h2>Added<\/h2>/);
  assert.match(html, /<strong>Panels<\/strong>/);
  assert.match(html, /<code>themes<\/code>/);
  assert.doesNotMatch(html, /<script>|href="javascript:/);
  assert.match(html, /&lt;script&gt;/);
});
