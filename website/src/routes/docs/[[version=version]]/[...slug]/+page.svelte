<script lang="ts">
  import { afterNavigate } from '$app/navigation';
  import IconArrowRight from '@tabler/icons-svelte-runes/icons/arrow-right';
  import IconArrowLeft from '@tabler/icons-svelte-runes/icons/arrow-left';
  import IconChevronRight from '@tabler/icons-svelte-runes/icons/chevron-right';
  import IconHome from '@tabler/icons-svelte-runes/icons/home';
  import IconLink from '@tabler/icons-svelte-runes/icons/link';
  import IconList from '@tabler/icons-svelte-runes/icons/list';
  import IconMenu from '@tabler/icons-svelte-runes/icons/menu-2';
  import { markUrl as mark } from '#lib/brand.js';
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
  const index = $derived(data.navigation.findIndex(link => link.href === article.link.href));
  const previous = $derived(data.navigation[index - 1]);
  const next = $derived(data.navigation[index + 1]);

  let menu: HTMLDetailsElement;
  let outline = $state<HTMLDetailsElement>();
  afterNavigate(() => {
    menu.open = false;
    if (outline) outline.open = false;
  });
</script>

<svelte:head>
  <title>{article.title} | {article.link.program} Docs</title>
  <meta name="description" content={article.description} />
  <meta property="og:title" content="{article.title} | Pollen Docs" />
  <meta property="og:description" content={article.description} />
</svelte:head>

{#snippet sidebar()}
  <Sidebar current={article.link} pages={data.navigation} programs={data.programs}
    version={data.version} versions={data.versions} />
{/snippet}

<div class="frame layout">
  <aside class="sidebar" aria-label="All guides">
    {@render sidebar()}
  </aside>

  <div class="mobile">
    <details class="menu" name="navigation" bind:this={menu}>
      <summary><IconMenu size={18} aria-hidden="true" />Menu</summary>
      {@render sidebar()}
    </details>
    {#if article.headings.length}
      <details class="contents" name="navigation" bind:this={outline}>
        <summary><IconList size={18} aria-hidden="true" />On this page</summary>
        <Outline headings={article.headings} />
      </details>
    {/if}
  </div>

  <main id="main" tabindex="-1">
    <div class="context">
      <nav aria-label="Breadcrumb">
        <a href={data.home} aria-label="Docs home"><IconHome size={17} stroke={1.7} aria-hidden="true" /></a>
        <IconChevronRight size={14} aria-hidden="true" />
        <span>{home ? article.link.section : article.link.program}</span>
        <IconChevronRight size={14} aria-hidden="true" />
        <span aria-current="page">{article.link.label}</span>
      </nav>
      {#key article.file}<CopyButton />{/key}
    </div>

    <article>
      <h1>{article.title}</h1>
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
                <a class="permalink" href="#{block.heading.id}" aria-label="Link to {block.heading.title}">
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
                <a href={link.href}>
                  <span class="guide-icon"><NavIcon name={link.icon} size={22} /></span>
                  <strong>{link.label}</strong>
                  <IconArrowRight size={18} stroke={1.7} aria-hidden="true" />
                  <span class="description">{link.description}</span>
                </a>
              {/each}
            </div>
          {/if}
        {/each}
      {/snippet}
      {@render content(article.blocks)}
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
  </main>

  <aside class="rail" aria-label="Page links">
    {#if article.headings.length}
      <div class="rail-title"><IconList size={18} stroke={1.8} aria-hidden="true" />On this page</div>
      <Outline headings={article.headings} />
    {/if}
  </aside>
</div>
