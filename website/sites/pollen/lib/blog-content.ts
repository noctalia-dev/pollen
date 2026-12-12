import matter from 'gray-matter';
import type { BlogPost } from './blog';

export function parseBlogPost(filename: string, source: string): BlogPost {
  const { data, content } = matter(source);
  const slug = filename.split('/').pop()!.replace(/\.md$/, '');
  const date = data.date instanceof Date ? data.date.toISOString() : data.date;
  if (typeof data.title !== 'string' || !data.title.trim()) throw new Error(`${filename}: a title is required`);
  if (typeof data.excerpt !== 'string' || !data.excerpt.trim()) throw new Error(`${filename}: an excerpt is required`);
  if (typeof date !== 'string' || !Number.isFinite(Date.parse(date))) throw new Error(`${filename}: a valid publication date is required`);
  if (data.cover !== undefined && data.cover !== 'brand' && data.cover !== 'layouts') throw new Error(`${filename}: cover must be brand or layouts`);
  if (data.image !== undefined && (typeof data.image !== 'string' || !/^(?:\/(?!\/)|https:\/\/)/.test(data.image))) throw new Error(`${filename}: image must be a site path or HTTPS URL`);
  if (data.imageAlt !== undefined && typeof data.imageAlt !== 'string') throw new Error(`${filename}: imageAlt must be text`);
  for (const field of ['draft', 'sample']) {
    if (data[field] !== undefined && typeof data[field] !== 'boolean') throw new Error(`${filename}: ${field} must be true or false`);
  }
  return {
    slug, title: data.title.trim(), excerpt: data.excerpt.trim(),
    publishedAt: new Date(date).toISOString(),
    category: typeof data.category === 'string' ? data.category : 'Project notes',
    cover: data.cover ?? 'brand', draft: data.draft ?? false, sample: data.sample ?? false,
    image: data.image, imageAlt: data.imageAlt,
    readingMinutes: Math.max(1, Math.ceil(content.trim().split(/\s+/).length / 200)), body: content.trim()
  };
}

export function publishedPosts(sources: Record<string, string>): BlogPost[] {
  return Object.entries(sources).map(([filename, source]) => parseBlogPost(filename, source))
    .filter(post => !post.draft)
    .sort((a, b) => Date.parse(b.publishedAt) - Date.parse(a.publishedAt) || a.slug.localeCompare(b.slug));
}
