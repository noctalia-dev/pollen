export interface FeedItem {
  title: string;
  path: string;
  description: string;
  publishedAt: string;
  category: string;
  contentHtml: string;
}

export interface FeedOptions {
  siteUrl: string;
  title: string;
  description: string;
  path: string;
  feedPath: string;
  items: FeedItem[];
}

function xml(value: string): string {
  return value.replace(/[\u0000-\u0008\u000B\u000C\u000E-\u001F\uFFFE\uFFFF]/g, '')
    .replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;').replace(/'/g, '&apos;');
}

function cdata(value: string): string {
  return `<![CDATA[${value.replace(/[\u0000-\u0008\u000B\u000C\u000E-\u001F\uFFFE\uFFFF]/g, '').replace(/\]\]>/g, ']]]]><![CDATA[>')}]]>`;
}

export function serializeRssFeed(options: FeedOptions): string {
  const absolute = (path: string) => new URL(path, options.siteUrl).href;
  const items = [...options.items].sort((a, b) => Date.parse(b.publishedAt) - Date.parse(a.publishedAt)).slice(0, 50);
  const updatedAt = items[0] ? new Date(items[0].publishedAt) : new Date();
  return `<?xml version="1.0" encoding="UTF-8"?>
<rss version="2.0" xmlns:atom="http://www.w3.org/2005/Atom" xmlns:content="http://purl.org/rss/1.0/modules/content/">
  <channel>
    <title>${xml(options.title)}</title>
    <link>${xml(absolute(options.path))}</link>
    <description>${xml(options.description)}</description>
    <language>en</language>
    <lastBuildDate>${updatedAt.toUTCString()}</lastBuildDate>
    <ttl>60</ttl>
    <atom:link href="${xml(absolute(options.feedPath))}" rel="self" type="application/rss+xml" />
${items.map(item => `    <item>
      <title>${xml(item.title)}</title>
      <link>${xml(absolute(item.path))}</link>
      <guid isPermaLink="true">${xml(absolute(item.path))}</guid>
      <pubDate>${new Date(item.publishedAt).toUTCString()}</pubDate>
      <category>${xml(item.category)}</category>
      <description>${xml(item.description)}</description>
      <content:encoded>${cdata(item.contentHtml)}</content:encoded>
    </item>`).join('\n')}
  </channel>
</rss>
`;
}
