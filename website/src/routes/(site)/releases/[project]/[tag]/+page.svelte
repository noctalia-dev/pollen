<script lang="ts">
  import Icon from '#lib/Icon.svelte';
  import { formatReleaseDate, releaseHref, releaseProjectHref, summarizeRelease } from '#lib/releases.js';
  import type { PageData } from './$types';

  let { data }: { data: PageData } = $props();
</script>

<svelte:head>
  <title>{data.project.name} {data.release.tagName} | Releases</title>
  <meta name="description" content={summarizeRelease(data.release.body, data.project.name)} />
  <meta property="og:title" content="{data.project.name} {data.release.tagName}" />
  <meta property="og:description" content={summarizeRelease(data.release.body, data.project.name)} />
  <meta property="og:type" content="article" />
  <link rel="alternate" type="application/rss+xml" title="{data.project.name} releases" href="/releases/{data.project.id}/rss.xml" />
</svelte:head>

<main id="main" class="release-page container">
  <a class="back-link" href={releaseProjectHref(data.project.id)}>{data.project.name} releases</a>

  <header class="release-heading">
    <div class="release-meta">
      <span>{data.project.name}</span>
      <span class="version">{data.release.tagName}</span>
      <time datetime={data.release.publishedAt}>{formatReleaseDate(data.release.publishedAt)}</time>
      {#if data.release.prerelease}<span class="label">Pre-release</span>{/if}
    </div>
    <h1>{data.release.name || data.release.tagName}</h1>
    {#if data.release.sample}
      <p class="sample-note"><strong>Sample release.</strong> These changes are placeholder content. This version is not available to download.</p>
    {:else}
      <a class="github-link" href={data.release.htmlUrl} target="_blank" rel="noreferrer"><Icon name="github" size={19} />View on GitHub</a>
    {/if}
  </header>

  <article class="release-body prose" aria-label="Release notes">
    {@html data.bodyHtml}
  </article>

  {#if data.olderTag || data.newerTag}
    <nav class="release-pagination" aria-label="Other releases">
      {#if data.olderTag}<a href={releaseHref(data.olderTag, data.project.id)}><span>Older release</span><strong>{data.olderTag}</strong></a>{/if}
      {#if data.newerTag}<a class="newer" href={releaseHref(data.newerTag, data.project.id)}><span>Newer release</span><strong>{data.newerTag}</strong></a>{/if}
    </nav>
  {/if}
</main>

<style>
  .release-page { max-width: 48rem; padding-block: 3.5rem 6rem; }
  .back-link { display: inline-block; padding-block: .5rem; color: var(--muted); font-size: .875rem; text-decoration: underline; text-underline-offset: .3em; text-decoration-color: var(--line); }
  .back-link:hover { color: var(--accent-text); text-decoration-color: currentColor; }
  .release-heading { padding-block: 2.5rem; border-bottom: 1px solid var(--line); }
  .release-meta { display: flex; flex-wrap: wrap; align-items: center; gap: .8rem 1.25rem; color: var(--muted); font-size: .875rem; line-height: 1.5; }
  .version { color: var(--accent-text); font-weight: 550; overflow-wrap: anywhere; }
  .label { padding: .2rem .55rem; border: 1px solid var(--line); border-radius: .25rem; line-height: 1.4; }
  h1 { margin-top: 1.25rem; font-size: clamp(2.6rem, 5vw, 4rem); font-weight: 600; line-height: 1.1; letter-spacing: -.06em; text-wrap: balance; overflow-wrap: anywhere; }
  .sample-note { margin-top: 1.5rem; padding-left: 1rem; border-left: 2px solid var(--icon-border); color: var(--muted); font-size: .875rem; line-height: 1.8; }
  .sample-note strong { color: var(--text); font-weight: 550; }
  .github-link { display: inline-flex; align-items: center; gap: .6rem; margin-top: 1.5rem; color: var(--link-text); font-size: .875rem; }
  .github-link:hover { color: var(--accent-text); }
  .release-body { padding-block: 2.5rem; color: var(--muted); font-size: 1rem; line-height: 1.8; overflow-wrap: anywhere; }
  .release-pagination { display: flex; flex-wrap: wrap; justify-content: space-between; gap: 1.5rem; padding-top: 1.75rem; border-top: 1px solid var(--line); }
  .release-pagination a { display: flex; flex-direction: column; gap: .4rem; font-size: .875rem; }
  .release-pagination span { color: var(--muted); }
  .release-pagination strong { font-weight: 550; }
  .release-pagination a:hover strong { color: var(--accent-text); }
  .newer { margin-left: auto; text-align: right; }
  @media (max-width: 520px) { .release-page { padding-block: 2rem 3rem; } .release-heading { padding-block: 1.75rem; } .release-meta { gap: .6rem 1rem; } }
</style>
