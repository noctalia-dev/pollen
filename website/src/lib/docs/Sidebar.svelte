<script lang="ts">
  import IconChevronDown from '@tabler/icons-svelte-runes/icons/chevron-down';
  import IconTag from '@tabler/icons-svelte-runes/icons/tag';
  import NavIcon from './NavIcon.svelte';
  import type { PageLink } from './content';

  let { pages, current, version, versions }: {
    pages: PageLink[];
    current: PageLink;
    version: string;
    versions: string[];
  } = $props();
  const guides = $derived(Object.entries(Object.groupBy(pages.filter(page => !page.reference), page => page.section)));
  const reference = $derived(Object.entries(Object.groupBy(pages.filter(page => page.reference), page => page.section)));
</script>

{#snippet sections(entries: [string, PageLink[] | undefined][])}
  {#each entries as [section, links] (section)}
    <details open={section === current.section}>
      <summary class="action">{section}<IconChevronDown size={16} aria-hidden="true" /></summary>
      {#each links ?? [] as link (link.href)}
        <a class="action" href={link.href} aria-current={link.href === current.href ? 'page' : undefined}>
          <NavIcon name={link.icon} />{link.label}
          {#if link.unreleased}<span class="next" title="Coming in the next release">Next</span>{/if}
        </a>
      {/each}
    </details>
  {/each}
{/snippet}

<div class="navigation">
  {#if versions.length}
    <!-- Other versions are separate builds, so their links are external to this one. -->
    <details class="picker">
      <summary class="action" aria-label="Documentation version, current {version}">
        <IconTag size={18} aria-hidden="true" />{version}
        <IconChevronDown size={17} aria-hidden="true" />
      </summary>
      <nav aria-label="Versions">
        {#each ['Next', ...versions] as name (name)}
          <a class="action" href={name === 'Next' ? '/docs/' : `/docs/${name}/`} rel="external" aria-current={name === version ? 'true' : undefined}>{name}</a>
        {/each}
      </nav>
    </details>
  {/if}

  <nav aria-label="Documentation" class="sections">
    {@render sections(guides)}
    {#if reference.length}
      <p class="group">Configuration reference</p>
      {@render sections(reference)}
    {/if}
  </nav>
</div>

<style>
  .navigation { display: grid; gap: 1.4rem; }
  .sections details + details { margin-top: .125rem; }
  .sections details[open] { margin-bottom: .75rem; }
  .group { margin: .875rem .625rem .25rem; padding-top: 1rem; border-top: 1px solid var(--grid-line); color: var(--muted); font-size: .8125rem; font-weight: 500; }
  summary, a { --rest: var(--surface); display: flex; align-items: center; gap: .5rem; min-height: var(--control-height); padding: .375rem .625rem; font-size: .875rem; line-height: 1.35; }
  summary { font-weight: 600; }
  summary :global(svg:last-child) { margin-left: auto; color: var(--muted); }
  details:not([open]):not(.picker) summary :global(svg:last-child) { transform: rotate(-90deg); }
  a { margin-block: .125rem; }
  a[aria-current] { --rest: var(--background); }
  .picker { margin-bottom: -.75rem; background: var(--surface); border-radius: var(--radius-control); border: 1px solid var(--line); }
  .picker summary { padding: .68rem .75rem; font-size: .97rem; margin: 0; }
  .picker[open] summary :global(svg:last-child) { transform: rotate(180deg); }
  .picker nav { border-top: 1px solid var(--line); padding: .2rem; }
  .picker a { min-height: 2.8rem; }
  .next { margin-left: auto; padding: .05rem .45rem; border-radius: var(--radius-small); font-size: .72rem; font-weight: 600; color: var(--text); background: var(--selected); }
</style>
