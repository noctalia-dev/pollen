<script lang="ts">
  import Icon from '#lib/Icon.svelte';
  import { descriptiveReleaseName, formatReleaseDate, releaseHref, releaseProjectHref, type ReleaseIndexData } from '#lib/releases.js';

  let { data }: { data: ReleaseIndexData } = $props();
  const sampleOnly = $derived(data.releases.length > 0 && data.releases.every(release => release.sample));
</script>

<svelte:head>
  <title>{data.project.id === 'pollen' ? 'Releases' : `${data.project.name} releases`} | Pollen</title>
  <meta name="description" content="Release notes for Pollen, Noctalia, Luciole, and Umbriel." />
  <meta property="og:title" content="Releases | Pollen" />
  <meta property="og:description" content="Read what's new in the Pollen desktop." />
  <meta property="og:type" content="website" />
  <link rel="alternate" type="application/rss+xml" title="{data.project.name} releases" href="/releases/{data.project.id}/rss.xml" />
</svelte:head>

<main id="main" class="releases-page container">
  <header class="page-intro">
    <div>
      <h1>Releases</h1>
      <p>Updates to Pollen and the projects behind it.</p>
    </div>
    <div class="intro-links">
      <a class="github-link" href={sampleOnly ? 'https://github.com/noctalia-dev' : `https://github.com/${data.project.repository}${data.releases.length ? '/releases' : ''}`} target="_blank" rel="noreferrer">
        <Icon name="github" size={19} />{sampleOnly || !data.releases.length ? 'Follow development' : 'Releases on GitHub'}
      </a>
      <a class="feed-link" href="/releases/rss.xml" data-sveltekit-reload><Icon name="rss" size={18} />All releases RSS</a>
    </div>
  </header>

  <div class="archive-layout">
    <aside class="project-navigation">
      <p class="projects-label">Projects</p>
      <nav aria-label="Release projects">
        {#each data.projects as project (project.id)}
          <a href={releaseProjectHref(project.id)} aria-current={data.project.id === project.id ? 'page' : undefined}>
            <span>{project.name}</span><small>{project.description}</small>
          </a>
        {/each}
      </nav>
    </aside>
    <div class="project-releases">
      <div class="project-heading"><h2>{data.project.name}</h2><div class="project-actions"><span>{sampleOnly ? 'Preview' : `${data.releases.length} ${data.releases.length === 1 ? 'release' : 'releases'}`}</span><a class="feed-link" href="/releases/{data.project.id}/rss.xml" aria-label="Subscribe to {data.project.name} releases" data-sveltekit-reload><Icon name="rss" size={16} />RSS</a></div></div>
      {#if sampleOnly}
    <p class="sample-note"><strong>Sample release</strong> An example of how release notes will appear. This version is not available to download.</p>
      {/if}

  <section aria-label="Release history">
    <ol class="release-list">
      {#each data.releases as release, index (release.tagName)}
        <li>
          <article>
            <a class="release-entry" href={releaseHref(release.tagName, data.project.id)} aria-label="Read release notes for {data.project.name} {release.tagName}">
              <div class="entry-copy">
                <div class="entry-title">
                  <h3>{release.tagName}</h3>
                  {#if release.sample}<span class="label">Sample</span>
                  {:else if index === 0}<span class="label label-accent">Latest</span>{/if}
                  {#if release.prerelease}<span class="label">Pre-release</span>{/if}
                </div>
                {#if descriptiveReleaseName(release.name, release.tagName, data.project.name)}
                  <p>{descriptiveReleaseName(release.name, release.tagName, data.project.name)}</p>
                {/if}
              </div>
              <time datetime={release.publishedAt}>{formatReleaseDate(release.publishedAt)}</time>
              <span class="read-notes">Read notes</span>
            </a>
          </article>
        </li>
      {:else}
        <li class="empty-state"><h3>No releases to show yet.</h3><p>Release notes will appear here when they become available.</p></li>
      {/each}
    </ol>
  </section>
    </div>
  </div>
</main>

<style>
  .releases-page { min-height: calc(100svh - 12.5rem); padding-block: 5.5rem 6rem; }
  .page-intro { display: flex; justify-content: space-between; align-items: end; gap: 2rem; padding-bottom: 3rem; border-bottom: 1px solid var(--line); }
  h1 { font-size: clamp(3rem, 5.15vw, 4.75rem); font-weight: 600; line-height: 1.075; letter-spacing: -.065em; }
  .page-intro p { margin-top: 1.25rem; color: var(--muted); font-size: 1.0625rem; line-height: 1.8; }
  .github-link { display: inline-flex; align-items: center; flex-shrink: 0; gap: .6rem; padding-block: .5rem; color: var(--link-text); font-size: .875rem; }
  .github-link:hover { color: var(--accent-text); }
  .intro-links { display: flex; flex-direction: column; align-items: end; gap: .6rem; }
  .feed-link { display: inline-flex; align-items: center; gap: .5rem; color: var(--muted); font-size: .875rem; line-height: 1.5; }
  .feed-link:hover { color: var(--accent-text); }
  .project-actions { display: flex; align-items: center; gap: 1.25rem; color: var(--muted); font-size: .875rem; }
  .archive-layout { display: grid; grid-template-columns: 11rem minmax(0, 1fr); gap: 4rem; padding-top: 3rem; }
  .project-navigation { align-self: start; position: sticky; top: 2rem; }
  .projects-label { margin-bottom: 1rem; color: var(--muted); font-size: .875rem; }
  .project-navigation nav { display: flex; flex-direction: column; gap: .35rem; }
  .project-navigation a { display: flex; flex-direction: column; gap: .35rem; padding: .8rem 0 .8rem 1rem; border-left: 2px solid transparent; }
  .project-navigation a[aria-current] { border-left-color: var(--accent); }
  .project-navigation a[aria-current] > span, .project-navigation a:hover > span { color: var(--accent-text); }
  .project-navigation a > span { font-size: 1rem; font-weight: 500; }
  .project-navigation small { color: var(--muted); font-size: .875rem; line-height: 1.5; }
  .project-heading { display: flex; flex-wrap: wrap; align-items: baseline; justify-content: space-between; gap: 1rem; }
  .project-heading h2 { font-size: 1.5rem; font-weight: 550; letter-spacing: -.035em; }
  .empty-state { padding-block: 3rem; border-bottom: 1px solid var(--line); }
  .empty-state h3 { font-size: 1.25rem; }
  .empty-state p { margin-top: .75rem; color: var(--muted); line-height: 1.8; }
  .sample-note { margin-top: 2rem; padding-left: 1rem; border-left: 2px solid var(--icon-border); color: var(--muted); font-size: .875rem; line-height: 1.8; }
  .sample-note strong { margin-right: .55rem; color: var(--text); font-weight: 550; }
  .release-list { margin: 1.25rem 0 0; padding: 0; list-style: none; }
  .release-entry { display: grid; grid-template-columns: minmax(0, 1fr) auto auto; align-items: center; gap: 1rem 2rem; padding-block: 1.5rem; border-bottom: 1px solid var(--line); }
  .entry-title { display: flex; flex-wrap: wrap; align-items: center; gap: .6rem; }
  .release-entry:hover h3 { color: var(--accent-text); }
  time { color: var(--muted); font-size: .875rem; line-height: 1.5; }
  .label { padding: .2rem .55rem; border: 1px solid var(--line); border-radius: .25rem; color: var(--muted); font-size: .875rem; line-height: 1.4; }
  .label-accent { color: var(--accent-text); border-color: var(--icon-border); }
  h3 { font-size: 1.25rem; font-weight: 550; letter-spacing: -.035em; line-height: 1.4; overflow-wrap: anywhere; transition: color 160ms; }
  .entry-copy p { margin-top: .6rem; color: var(--muted); font-size: .9375rem; line-height: 1.6; }
  .read-notes { color: var(--accent-text); font-size: .875rem; font-weight: 500; }
  .release-entry:hover .read-notes { text-decoration: underline; text-underline-offset: .3em; }

  @media (max-width: 960px) { .releases-page { padding-top: 3.5rem; } .archive-layout { gap: 2.5rem; } .release-entry { grid-template-columns: minmax(0, 1fr) auto; gap: .8rem 1rem; } .entry-copy { grid-column: 1 / -1; } .read-notes { text-align: right; } }
  @media (max-width: 720px) {
    .page-intro { align-items: start; flex-direction: column; gap: 1.2rem; padding-bottom: 2rem; }
    .intro-links { align-items: start; }
    .archive-layout { grid-template-columns: 1fr; gap: 2rem; padding-top: 2rem; }
    .project-navigation { position: static; }
    .project-navigation nav { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: .5rem; }
    .project-navigation a { padding-block: .6rem; }
  }
  @media (max-width: 520px) { .releases-page { padding-block: 2.5rem 3rem; } .sample-note strong { display: block; } }
</style>
