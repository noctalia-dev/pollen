import assert from 'node:assert/strict';
import test from 'node:test';
import { parseBlogPost, publishedPosts } from '../sites/pollen/lib/blog-content.ts';

function post(date: string, extra = '') {
  return `---\ntitle: "A post"\ndate: "${date}"\nexcerpt: "A short introduction."\ncategory: "Design"\n${extra}\n---\n\n## Content\n\nA post body.`;
}

test('publication metadata comes from each Markdown file', () => {
  const parsed = parseBlogPost('/posts/a-new-post.md', post('2026-12-03', 'cover: layouts'));
  assert.equal(parsed.slug, 'a-new-post');
  assert.equal(parsed.publishedAt, '2026-12-03T00:00:00.000Z');
  assert.equal(parsed.category, 'Design');
  assert.equal(parsed.cover, 'layouts');
  assert.equal(parsed.title, 'A post');
  assert.equal(parsed.body, '## Content\n\nA post body.');
  assert.equal(parsed.sample, false);
});

test('drafts stay out of public pages and posts sort by their configured dates', () => {
  const published = publishedPosts({
    'earlier.md': post('2026-11-01'),
    'draft.md': post('2026-12-06', 'draft: true'),
    'latest.md': post('2026-12-04')
  });
  assert.deepEqual(published.map(item => item.slug), ['latest', 'earlier']);
});

test('invalid author metadata produces an actionable error', () => {
  assert.throws(() => parseBlogPost('example.md', post('not-a-date')), /example.md: a valid publication date/);
  assert.throws(() => parseBlogPost('example.md', post('2026-12-06', 'cover: missing')), /cover must be/);
  assert.throws(() => parseBlogPost('example.md', post('2026-12-06', 'draft: "false"')), /draft must be true or false/);
});

test('custom cover images and alt text are taken from the post metadata', () => {
  const parsed = parseBlogPost('custom.md', post('2026-12-06', 'image: /images/blog/custom.svg\nimageAlt: "A custom cover"'));
  assert.equal(parsed.image, '/images/blog/custom.svg');
  assert.equal(parsed.imageAlt, 'A custom cover');
  assert.throws(() => parseBlogPost('custom.md', post('2026-12-06', 'image: javascript:alert(1)')), /image must be/);
});
