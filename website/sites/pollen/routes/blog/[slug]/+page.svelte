<script lang="ts">
  import { blogHref, formatBlogDate } from '#lib/blog.js';
  import BlogCover from '#lib/BlogCover.svelte';
  import type { PageData } from './$types';
  let { data }: { data: PageData } = $props();
</script>

<svelte:head>
  <title>{data.post.title} | Pollen</title>
  <meta name="description" content={data.post.excerpt} />
  <meta property="og:title" content="{data.post.title} | Pollen" />
  <meta property="og:description" content={data.post.excerpt} />
  <meta property="og:type" content="article" />
</svelte:head>

<main id="main" class="post-page container">
  <a class="back-link" href="/blog">All posts</a>
  <header class="post-heading">
    <div class="post-meta"><span>{data.post.category}</span><time datetime={data.post.publishedAt}>{formatBlogDate(data.post.publishedAt)}</time><span>{data.post.readingMinutes} min read</span></div>
    <h1>{data.post.title}</h1>
    <p class="post-excerpt">{data.post.excerpt}</p>
    {#if data.post.sample}<p class="sample-note">Example article. This is placeholder copy for the blog.</p>{/if}
  </header>
  <div class="post-cover"><BlogCover kind={data.post.cover} image={data.post.image} alt={data.post.imageAlt} eager /></div>
  <article class="post-body prose" aria-label="Article content">{@html data.bodyHtml}</article>
  <nav class="post-pagination" aria-label="More posts">
    {#if data.previousPost}<a href={blogHref(data.previousPost.slug)}><span>Earlier post</span><strong>{data.previousPost.title}</strong></a>{/if}
    {#if data.nextPost}<a class="newer" href={blogHref(data.nextPost.slug)}><span>Later post</span><strong>{data.nextPost.title}</strong></a>{/if}
  </nav>
</main>

<style>
  .post-page { max-width: 48rem; padding-block: 3.5rem 6rem; }
  .back-link { display: inline-block; padding-block: .5rem; color: var(--muted); font-size: .875rem; text-decoration: underline; text-underline-offset: .3em; text-decoration-color: var(--line); }
  .back-link:hover { color: var(--accent-text); }
  .post-heading { padding-block: 2.5rem; border-bottom: 1px solid var(--line); }
  .post-meta { display: flex; flex-wrap: wrap; gap: .5rem 1.25rem; color: var(--muted); font-size: .875rem; line-height: 1.5; }
  .post-meta > span:first-child { color: var(--accent-text); }
  h1 { margin-top: 1.25rem; font-size: clamp(2.6rem, 5vw, 4rem); font-weight: 600; line-height: 1.1; letter-spacing: -.06em; text-wrap: balance; }
  .post-excerpt { margin-top: 1.5rem; color: var(--muted); font-size: 1.0625rem; line-height: 1.8; }
  .sample-note { margin-top: 1.5rem; padding-left: 1rem; border-left: 2px solid var(--icon-border); color: var(--muted); font-size: .875rem; line-height: 1.8; }
  .post-body { padding-block: 2.5rem; }
  .post-cover { height: 22rem; margin-top: 2.5rem; border: 1px solid var(--line); border-radius: var(--radius-panel); overflow: hidden; }
  .post-pagination { display: flex; justify-content: space-between; flex-wrap: wrap; gap: 1.5rem; padding-top: 1.75rem; border-top: 1px solid var(--line); }
  .post-pagination a { display: flex; flex-direction: column; gap: .4rem; max-width: 20rem; font-size: .875rem; }
  .post-pagination span { color: var(--muted); }
  .post-pagination strong { font-weight: 550; }
  .post-pagination a:hover strong { color: var(--accent-text); }
  .newer { margin-left: auto; text-align: right; }
  @media (max-width: 520px) { .post-page { padding-block: 2rem 3rem; } .post-heading { padding-block: 1.75rem; } .post-cover { height: 15rem; margin-top: 1.75rem; } }
</style>
