export interface BlogPostSummary {
  slug: string;
  title: string;
  excerpt: string;
  publishedAt: string;
  category: string;
  readingMinutes: number;
  sample: boolean;
  cover: 'brand' | 'layouts';
  image?: string;
  imageAlt?: string;
}

export interface BlogPost extends BlogPostSummary {
  body: string;
  draft: boolean;
}

export function blogHref(slug: string): string {
  return `/blog/${encodeURIComponent(slug)}`;
}

export function formatBlogDate(date: string): string {
  return new Intl.DateTimeFormat('en', { year: 'numeric', month: 'long', day: 'numeric', timeZone: 'UTC' }).format(new Date(date));
}
