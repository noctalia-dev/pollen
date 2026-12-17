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
      <summary>{section}<IconChevronDown size={16} aria-hidden="true" /></summary>
      {#each links ?? [] as link (link.href)}
        <a href={link.href} aria-current={link.href === current.href ? 'page' : undefined}>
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
      <summary aria-label="Documentation version, current {version}">
        <IconTag size={18} aria-hidden="true" />{version}
        <IconChevronDown size={17} aria-hidden="true" />
      </summary>
      <nav aria-label="Versions">
        {#each ['Next', ...versions] as name (name)}
          <a href={name === 'Next' ? '/docs/' : `/docs/${name}/`} rel="external" aria-current={name === version ? 'true' : undefined}>{name}</a>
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
  .sections details + details { margin-top: .35rem; }
  .sections details[open] { margin-bottom: 1rem; }
  .group { margin: 1rem 0 .35rem; padding: 1.1rem .7rem 0; border-top: 1px solid var(--line); color: var(--muted); font-size: .78rem; font-weight: 600; letter-spacing: .06em; text-transform: uppercase; }
  summary, a { display: flex; align-items: center; gap: .7rem; border-radius: var(--radius-control); }
  summary { padding: .45rem .7rem; margin-bottom: .35rem; font-weight: 600; font-size: .89rem; letter-spacing: -.015em; }
  summary :global(svg:last-child) { margin-left: auto; color: var(--muted); }
  summary:hover :global(svg:last-child) { color: var(--text); }
  details:not([open]):not(.picker) summary :global(svg:last-child) { transform: rotate(-90deg); }
  a { color: var(--nav-text); font-size: .905rem; line-height: 1.45; letter-spacing: -.01em; min-height: 2.05rem; margin-block: .06rem; padding: .32rem .72rem; }
  a :global(svg) { color: var(--muted); }
  a :global(svg:last-child:not(:first-child)) { margin-left: auto; }
  a:hover, .picker summary:hover { background: var(--control-hover); color: var(--text); }
  a[aria-current] { color: var(--accent-text); background: var(--selected); font-weight: 560; }
  a[aria-current] :global(svg) { color: inherit; }
  .picker { margin-bottom: -.75rem; background: var(--surface); border-radius: var(--radius-control); border: 1px solid var(--line); }
  .picker summary { padding: .68rem .75rem; font-size: .97rem; margin: 0; }
  .picker[open] summary :global(svg:last-child) { transform: rotate(180deg); }
  .picker nav { border-top: 1px solid var(--line); padding: .2rem; }
  .picker a { min-height: 2.8rem; }
  .next { margin-left: auto; padding: .05rem .45rem; border-radius: 1rem; font-size: .72rem; font-weight: 600; color: var(--accent-text); background: var(--selected); }
</style>
