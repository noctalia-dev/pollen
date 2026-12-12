import { error } from '@sveltejs/kit';
import { SITE_URL } from '$app/env/private';
import { getBlogFeedPosts } from './blog.server';
import { blogHref } from './blog';
import { getChangelogReleases } from './releases.server';
import { descriptiveReleaseName, releaseHref, releaseProjectHref, RELEASE_PROJECTS, summarizeRelease } from './releases';
import { renderMarkdown } from './markdown';
import { serializeRssFeed, type FeedOptions } from './rss';

function response(options: Omit<FeedOptions, 'siteUrl'>): Response {
  return new Response(serializeRssFeed({ ...options, siteUrl: SITE_URL }), {
    headers: { 'Content-Type': 'application/rss+xml; charset=utf-8', 'Cache-Control': 'public, max-age=3600' }
  });
}

export function blogFeed(): Response {
  return response({
    title: 'Pollen blog', description: 'Ideas, design decisions, and development notes from Pollen.',
    path: '/blog', feedPath: '/blog/rss.xml',
    items: getBlogFeedPosts().map(post => ({
      title: post.title, path: blogHref(post.slug), description: post.excerpt,
      publishedAt: post.publishedAt, category: post.category,
      contentHtml: renderMarkdown(post.body, new URL(blogHref(post.slug), SITE_URL).href)
    }))
  });
}

export async function releasesFeed(id?: string): Promise<Response> {
  const projects = id ? RELEASE_PROJECTS.filter(project => project.id === id) : RELEASE_PROJECTS;
  if (!projects.length) error(404, 'Project not found');
  const project = id ? projects[0] : null;
  const items = (await Promise.all(projects.map(async project =>
    (await getChangelogReleases(project.id)).map(release => {
      const name = descriptiveReleaseName(release.name, release.tagName, project.name);
      const path = releaseHref(release.tagName, project.id);
      const sample = release.sample ? 'Sample release. ' : '';
      return {
        title: `${project.name} ${release.tagName}${name ? `: ${name}` : ''}`,
        path, description: `${sample}${summarizeRelease(release.body, project.name)}`,
        publishedAt: release.publishedAt, category: project.name,
        contentHtml: `${release.sample ? '<p>This is sample release content, not an available download.</p>' : ''}${renderMarkdown(release.body || 'No release notes were provided for this version.', new URL(path, SITE_URL).href)}`
      };
    })
  ))).flat();
  return response({
    title: project ? `${project.name} releases` : 'Pollen — all project releases',
    description: project ? `Release notes for ${project.name}.` : 'Release notes for Pollen, Noctalia, Umbriel, and Luciole.',
    path: project ? releaseProjectHref(project.id) : '/releases',
    feedPath: project ? `/releases/${project.id}/rss.xml` : '/releases/rss.xml',
    items
  });
}
