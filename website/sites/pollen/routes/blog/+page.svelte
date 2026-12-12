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
        <a class="post-card" href={blogHref(post.slug)} aria-label="Read {post.title}">
          <div class="post-cover"><BlogCover kind={post.cover} image={post.image} alt={post.imageAlt} eager={index === 0} /></div>
          <div class="post-copy">
            <div class="post-meta"><span>{post.category}</span><time datetime={post.publishedAt}>{formatBlogDate(post.publishedAt)}</time><span>{post.readingMinutes} min read</span></div>
            <h2>{post.title}</h2>
            <p>{post.excerpt}</p>
            <span class="read-post">Read article</span>
          </div>
        </a>
      </article>
    {/each}
  </section>
</main>

<style>
  .blog-page { min-height: calc(100svh - 12.5rem); padding-block: 5.5rem 5rem; }
  .page-intro { display: flex; align-items: end; justify-content: space-between; gap: 1.5rem; padding-bottom: 3rem; border-bottom: 1px solid var(--line); }
  .feed-link { display: inline-flex; align-items: center; gap: .6rem; padding-block: .5rem; color: var(--muted); font-size: .875rem; }
  .feed-link:hover { color: var(--accent-text); }
  h1 { font-size: clamp(3rem, 5.15vw, 4.75rem); font-weight: 600; line-height: 1.075; letter-spacing: -.065em; }
  .page-intro p { margin-top: 1.25rem; color: var(--muted); font-size: 1.0625rem; line-height: 1.8; }
  .post-list { padding-top: 2.5rem; }
  article + article { margin-top: 2.5rem; }
  .post-card { display: grid; grid-template-columns: minmax(0, .8fr) minmax(0, 1.2fr); border: 1px solid var(--line); border-radius: var(--radius-panel); overflow: hidden; transition: border-color 180ms; }
  .post-card:hover { border-color: var(--icon-border); }
  .post-cover { min-height: 16rem; }
  .post-copy { align-self: center; min-width: 0; padding: 2.25rem; }
  .featured .post-card { grid-template-columns: minmax(0, 1.1fr) minmax(0, .9fr); background: var(--visual-background); }
  .featured .post-cover { grid-column: 2; grid-row: 1; min-height: 24rem; }
  .featured .post-copy { grid-column: 1; grid-row: 1; padding: 3rem; }
  .post-meta { display: flex; flex-wrap: wrap; gap: .5rem 1.25rem; color: var(--muted); font-size: .875rem; line-height: 1.5; }
  .post-meta > span:first-child { color: var(--accent-text); }
  h2 { margin-top: 1.15rem; font-size: clamp(1.75rem, 3vw, 2.25rem); font-weight: 550; line-height: 1.2; letter-spacing: -.045em; }
  .featured h2 { font-size: clamp(2.2rem, 4vw, 3rem); }
  .post-card:hover h2 { color: var(--accent-text); }
  article p { max-width: 39rem; margin-top: 1rem; color: var(--muted); font-size: 1rem; line-height: 1.8; }
  .read-post { display: inline-block; margin-top: 1.5rem; padding-block: .25rem; color: var(--accent-text); font-size: .875rem; font-weight: 500; text-decoration: underline; text-underline-offset: .3em; text-decoration-color: var(--icon-border); }
  .post-card:hover .read-post { text-decoration-color: currentColor; }
  @media (max-width: 960px) { .blog-page { padding-top: 3.5rem; } }
  @media (max-width: 760px) {
    .page-intro { align-items: start; flex-direction: column; }
    .post-card, .featured .post-card { grid-template-columns: 1fr; }
    .post-cover, .featured .post-cover { grid-column: 1; grid-row: 1; min-height: 0; height: 16rem; }
    .post-copy, .featured .post-copy { grid-column: 1; grid-row: 2; padding: 1.75rem; }
  }
  @media (max-width: 520px) { .blog-page { padding-block: 2.5rem 3rem; } .page-intro { padding-bottom: 2rem; } .post-copy, .featured .post-copy { padding: 1.4rem; } .post-cover, .featured .post-cover { height: 14rem; } }
</style>
