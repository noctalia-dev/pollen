<script lang="ts">
  import { afterNavigate } from '$app/navigation';
  import { page } from '$app/state';
  import IconArrowRight from '@tabler/icons-svelte-runes/icons/arrow-right';
  import IconArrowLeft from '@tabler/icons-svelte-runes/icons/arrow-left';
  import IconBook from '@tabler/icons-svelte-runes/icons/book';
  import IconChevronRight from '@tabler/icons-svelte-runes/icons/chevron-right';
  import IconHome from '@tabler/icons-svelte-runes/icons/home';
  import IconLink from '@tabler/icons-svelte-runes/icons/link';
  import IconList from '@tabler/icons-svelte-runes/icons/list';
  import IconMenu from '@tabler/icons-svelte-runes/icons/menu-2';
  import { markUrl as mark } from '#lib/brand.js';
  import { discordUrl, githubUrl, pollenRepositoryUrl, redditUrl } from '#lib/links.js';
  import NavIcon from '#lib/docs/NavIcon.svelte';
  import Sidebar from '#lib/docs/Sidebar.svelte';
  import Outline from '#lib/docs/Outline.svelte';
  import CopyButton from '#lib/docs/CopyButton.svelte';
  import Tabs from '#lib/docs/Tabs.svelte';
  import type { Block } from '#lib/docs/content.ts';
  import type { PageData } from './$types';

  let { data }: { data: PageData } = $props();
  const article = $derived(data.article);
  const home = $derived(article.file === 'README.md');
  // Previous and Next stay within the guides or within the reference.
  const group = $derived(data.navigation.filter(link => link.reference === article.link.reference));
  const index = $derived(group.findIndex(link => link.href === article.link.href));
  const previous = $derived(group[index - 1]);
  const next = $derived(group[index + 1]);
  const referenceHome = $derived(data.navigation.find(link => link.reference));

  let menu: HTMLDetailsElement;
  let outline = $state<HTMLDetailsElement>();
  afterNavigate(() => {
    menu.open = false;
    if (outline) outline.open = false;
  });

  // Client-side navigation can scroll to a setting without updating :target.
  $effect(() => {
    const hash = page.url.hash.slice(1);
    if (!hash || !article.configFile) return;
    const cell = document.getElementById(hash);
    if (!(cell instanceof HTMLTableCellElement)) return;
    cell.setAttribute('aria-current', 'location');
    return () => cell.removeAttribute('aria-current');
  });
</script>

<svelte:head>
  <title>{article.title} | Pollen Docs</title>
  <meta name="description" content={article.description} />
  <meta property="og:title" content="{article.title} | Pollen Docs" />
  <meta property="og:description" content={article.description} />
</svelte:head>

{#snippet sidebar()}
  <Sidebar current={article.link} pages={data.navigation} version={data.version} versions={data.versions} />
{/snippet}

<div class="frame layout">
  <aside class="sidebar" aria-label="All guides">
    {@render sidebar()}
  </aside>

  <div class="mobile">
    <details class="menu" name="navigation" bind:this={menu}>
      <summary class="action"><IconMenu size={18} aria-hidden="true" />Menu</summary>
      {@render sidebar()}
    </details>
    {#if article.headings.length}
      <details class="contents" name="navigation" bind:this={outline}>
        <summary class="action"><IconList size={18} aria-hidden="true" />On this page</summary>
        <Outline headings={article.headings} />
      </details>
    {/if}
  </div>

  <main id="main" tabindex="-1">
    <div class="context">
      <nav aria-label="Breadcrumb">
        <a href={data.home} aria-label="Docs home"><IconHome size={17} stroke={1.7} aria-hidden="true" /></a>
        {#if article.link.reference && referenceHome}
          <a href={referenceHome.href}><IconChevronRight size={14} aria-hidden="true" />Reference</a>
        {/if}
        <span><IconChevronRight size={14} aria-hidden="true" />{article.link.section}</span>
        <span aria-current="page"><IconChevronRight size={14} aria-hidden="true" />{article.link.label}</span>
      </nav>
      {#key article.file}<CopyButton />{/key}
    </div>

    <article>
      <h1>{article.title}</h1>
      {#if article.configFile}
        <div class="config-file">
          {#key article.configFile}<CopyButton path={article.configFile} />{/key}
        </div>
      {/if}
      {#if article.lead}<div class="lead" class:unreleased={article.leadUnreleased}>{@html article.lead}</div>{/if}
      {#if home}
        <div class="cover" aria-hidden="true">
          <div class="seal"><img src={mark} width="100" height="100" alt="" /></div>
        </div>
      {/if}

      {#snippet content(blocks: Block[])}
        {#each blocks as block}
          {#if block.type === 'heading'}
            <div class="prose" class:unreleased={block.unreleased}>
              <div class="section-heading">
                {@html block.html}
                <a class="action permalink" href="#{block.heading.id}" aria-label="Link to {block.heading.title}">
                  <IconLink size={20} stroke={1.8} aria-hidden="true" />
                </a>
              </div>
            </div>
          {:else if block.type === 'html'}
            <div class="prose" class:unreleased={block.unreleased}>{@html block.html}</div>
          {:else if block.type === 'code'}
            <div class="code" class:unreleased={block.unreleased}>
              <div class="toolbar">
                <span>{block.language || 'Code'}</span>
                <CopyButton code={block.text} />
              </div>
              <pre><code>{@html block.html}</code></pre>
            </div>
          {:else if block.type === 'tabs'}
            <div class:unreleased={block.unreleased}><Tabs tabs={block.tabs} {content} /></div>
          {:else}
            <div class="guides">
              {#each block.links as link}
                <a class="action tile" href={link.href}>
                  <span class="tile-icon"><NavIcon name={link.icon} size={20} /></span>
                  <strong class="tile-title">{link.label}</strong>
                  <IconChevronRight size={16} stroke={1.7} aria-hidden="true" />
                  <span class="tile-description">{link.description}</span>
                </a>
              {/each}
            </div>
          {/if}
        {/each}
      {/snippet}
      {@render content(article.blocks)}
      {#if article.references.length}
        <nav class="reference-links" aria-label="Configuration reference">
          <span><IconBook size={17} stroke={1.7} aria-hidden="true" />Configuration reference</span>
          <ul>
            {#each article.references as reference}
              <li><a href={reference.href}>{reference.label}</a></li>
            {/each}
          </ul>
        </nav>
      {/if}
    </article>

    {#if previous || next}
      <nav class="pagination" aria-label="More guides">
        {#if previous}
          <a href={previous.href} rel="prev">
            <span><IconArrowLeft size={16} aria-hidden="true" />Previous</span>{previous.label}
          </a>
        {/if}
        {#if next}
          <a href={next.href} rel="next">
            <span>Next<IconArrowRight size={16} aria-hidden="true" /></span>{next.label}
          </a>
        {/if}
      </nav>
    {/if}
    <nav class="site-links" aria-label="Pollen">
      <a href="/privacy">Privacy</a>
      <a href="/ethos">Our ethos</a>
      <a href={pollenRepositoryUrl ?? githubUrl} target="_blank" rel="noreferrer">GitHub</a>
      <a href={discordUrl} target="_blank" rel="noreferrer">Discord</a>
      <a href={redditUrl} target="_blank" rel="noreferrer">Reddit</a>
    </nav>
  </main>

  <aside class="rail" aria-label="Page links">
    {#if article.headings.length}
      <div class="rail-title"><IconList size={18} stroke={1.8} aria-hidden="true" />On this page</div>
      <Outline headings={article.headings} />
    {/if}
  </aside>
</div>
