<script lang="ts">
  import { blogHref, formatBlogDate } from '#lib/blog.js';
  import BlogCover from '#lib/BlogCover.svelte';
  import Icon from '#lib/Icon.svelte';
  import type { PageData } from './$types';
  let { data }: { data: PageData } = $props();
</script>

<svelte:head>
  <title>Blog | Pollen</title>
  <meta name="description" content="Ideas, design decisions, and development notes from the Pollen desktop project." />
  <meta property="og:title" content="Blog | Pollen" />
  <meta property="og:description" content="Notes on building the Pollen desktop." />
  <meta property="og:type" content="website" />
</svelte:head>

<main id="main" class="blog-page container">
  <header class="page-intro">
    <div><h1>Blog</h1><p>Notes on building Pollen.</p></div>
    <a class="feed-link" href="/blog/rss.xml" data-sveltekit-reload><Icon name="rss" size={18} />Subscribe via RSS</a>
  </header>
  <section class="post-list" aria-label="Blog posts">
    {#each data.posts as post, index (post.slug)}
      <article class:featured={index === 0}>
        <a class="action post-card" href={blogHref(post.slug)} aria-label="Read {post.title}">
          <div class="post-cover"><BlogCover kind={post.cover} image={post.image} alt={post.imageAlt} eager={index === 0} /></div>
          <div class="post-copy">
            <div class="post-meta"><span>{post.category}</span><time datetime={post.publishedAt}>{formatBlogDate(post.publishedAt)}</time><span>{post.readingMinutes} min read</span></div>
            <h2>{post.title}</h2>
            <p>{post.excerpt}</p>
            <span class="read-post">Read article</span>
          </div>
        </a>
      </article>
    {:else}
      <div class="empty-state">
        <h2>No posts yet</h2>
        <p>Subscribe via RSS to get the first post when it’s published.</p>
      </div>
    {/each}
  </section>
</main>

<style>
  .feed-link { display: inline-flex; align-items: center; gap: .6rem; padding-block: .5rem; color: var(--muted); font-size: .875rem; }
  .feed-link:hover { color: var(--accent); }
  .post-list { padding-top: 2rem; }
  article + article { margin-top: 1rem; }
  .post-card { display: grid; grid-template-columns: minmax(0, .8fr) minmax(0, 1.2fr); border: 1px solid var(--line); border-radius: var(--radius-panel); overflow: hidden; --rest: var(--surface); }
  .post-cover { min-height: 16rem; }
  .post-copy { align-self: center; min-width: 0; padding: 1.5rem; }
  .featured .post-card { grid-template-columns: minmax(0, 1.1fr) minmax(0, .9fr); }
  .featured .post-cover { grid-column: 2; grid-row: 1; min-height: 18rem; }
  .featured .post-copy { grid-column: 1; grid-row: 1; padding: 2rem; }
  .post-meta { display: flex; flex-wrap: wrap; gap: .5rem 1.25rem; color: var(--muted); font-size: .875rem; line-height: 1.5; }
  .post-meta > span:first-child { color: var(--accent); }
  h2 { margin-top: .75rem; font-size: 1.375rem; }
  .featured h2 { font-size: clamp(1.5rem, 2.5vw, 2rem); }
  article p { max-width: 39rem; margin-top: .625rem; color: var(--muted); font-size: 1rem; line-height: 1.6; }
  .post-card:is(:hover, :focus-visible) :is(p, .post-meta, .read-post) { color: var(--text); }
  .read-post { display: inline-block; margin-top: 1.5rem; padding-block: .25rem; color: var(--accent); font-size: .875rem; font-weight: 500; text-decoration: underline; text-underline-offset: .3em; text-decoration-color: var(--icon-border); }
  .post-card:hover .read-post { text-decoration-color: currentColor; }
  @media (max-width: 760px) {
    .post-card, .featured .post-card { grid-template-columns: 1fr; }
    .post-cover, .featured .post-cover { grid-column: 1; grid-row: 1; min-height: 0; height: 16rem; }
    .post-copy, .featured .post-copy { grid-column: 1; grid-row: 2; padding: 1.75rem; }
  }
  @media (max-width: 520px) { .post-copy, .featured .post-copy { padding: 1.4rem; } .post-cover, .featured .post-cover { height: 14rem; } }
</style>
