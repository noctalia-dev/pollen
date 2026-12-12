import assert from 'node:assert/strict';
import test from 'node:test';
import { pollen } from '../shared/links.ts';
import { serializeRssFeed, type FeedItem } from '../sites/pollen/lib/rss.ts';
import { renderMarkdown } from '../sites/pollen/lib/markdown.ts';

const item: FeedItem = {
  title: 'Pollen & desktop', path: '/blog/hello-pollen', description: 'A <new> desktop.',
  publishedAt: '2026-12-06T09:00:00Z', category: 'Project notes', contentHtml: '<p>A & B</p>'
};

function feed(items = [item]) {
  return serializeRssFeed({ siteUrl: pollen.url, title: 'Pollen blog', description: 'Notes & ideas.', path: '/blog', feedPath: '/blog/rss.xml', items });
}

test('RSS contains absolute links, a self link, stable GUIDs, and reader-friendly dates', () => {
  const xml = feed();
  assert.ok(xml.includes('<link>https://pollen.noctalia.dev/blog</link>'));
  assert.ok(xml.includes('href="https://pollen.noctalia.dev/blog/rss.xml" rel="self"'));
  assert.ok(xml.includes('<guid isPermaLink="true">https://pollen.noctalia.dev/blog/hello-pollen</guid>'));
  assert.match(xml, /<pubDate>Sun, 06 Dec 2026 09:00:00 GMT<\/pubDate>/);
});

test('RSS escapes XML text and safely includes full HTML content', () => {
  const xml = feed([{ ...item, contentHtml: '<p>text ]]> more</p>\u0001' }]);
  assert.match(xml, /Pollen &amp; desktop/);
  assert.match(xml, /A &lt;new&gt; desktop\./);
  assert.match(xml, /\]\]\]\]><!\[CDATA\[>/);
  assert.doesNotMatch(xml, /\u0001/);
});

test('combined feeds sort projects together by publication date and support empty categories', () => {
  const xml = feed([{ ...item, title: 'Older', publishedAt: '2026-12-01T09:00:00Z' }, { ...item, title: 'Newer' }]);
  assert.ok(xml.indexOf('<title>Newer</title>') < xml.indexOf('<title>Older</title>'));
  assert.doesNotMatch(feed([]), /<item>/);
});

test('feed Markdown resolves relative article links and images against the public website', () => {
  const html = renderMarkdown('[Releases](/releases)\n\n![Cover](/images/blog/cover.webp)', new URL(item.path, pollen.url).href);
  assert.ok(html.includes('href="https://pollen.noctalia.dev/releases"'));
  assert.ok(html.includes('src="https://pollen.noctalia.dev/images/blog/cover.webp"'));
});
