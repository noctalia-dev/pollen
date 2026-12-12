import { error } from '@sveltejs/kit';
import { renderMarkdown } from './markdown';
import type { BlogPostSummary } from './blog';
import { publishedPosts } from './blog-content';

const sources = import.meta.glob<string>('../content/blog/*.md', { query: '?raw', import: 'default', eager: true });
const posts = publishedPosts(sources);

function summary(post: typeof posts[number]): BlogPostSummary {
  const { body: _body, draft: _draft, ...metadata } = post;
  return metadata;
}

export function getBlogPosts(): BlogPostSummary[] {
  return posts.map(summary);
}

export function getBlogFeedPosts() {
  return posts;
}

export function getBlogPost(slug: string) {
  const index = posts.findIndex(post => post.slug === slug);
  if (index === -1) error(404, 'Post not found');
  const post = posts[index];
  return {
    post: summary(post), bodyHtml: renderMarkdown(post.body),
    nextPost: posts[index - 1] ? summary(posts[index - 1]) : null,
    previousPost: posts[index + 1] ? summary(posts[index + 1]) : null
  };
}
