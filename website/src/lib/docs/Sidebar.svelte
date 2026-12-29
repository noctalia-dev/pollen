<script lang="ts">
  import IconChevronDown from '@tabler/icons-svelte-runes/icons/chevron-down';
  import IconTag from '@tabler/icons-svelte-runes/icons/tag';
  import type { PageLink } from './content';

  let { pages, current, version, versions }: {
    pages: PageLink[];
    current: PageLink;
    version: string;
    versions: string[];
  } = $props();
  const id = $props.id();
  const guides = $derived(Object.entries(Object.groupBy(pages.filter(page => !page.reference), page => page.section)));
  const reference = $derived(Object.entries(Object.groupBy(pages.filter(page => page.reference), page => page.section)));
</script>

{#snippet sections(entries: [string, PageLink[] | undefined][])}
  {#each entries as [section, links] (section)}
    <!-- The incoming and outgoing page can briefly share the same sidebar. -->
    <details name="{id}-{current.href}" open={section === current.section}>
      <summary class="action"><IconChevronDown size={16} aria-hidden="true" />{section}</summary>
      <div class="pages">
        {#each links ?? [] as link (link.href)}
          <a class="action" href={link.href} aria-current={link.href === current.href ? 'page' : undefined}>
            {link.label}
            {#if link.unreleased}<span class="next" title="Coming in the next release">Next</span>{/if}
          </a>
        {/each}
      </div>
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

  {#key current.href}
    <nav aria-label="Documentation" class="sections">
      <p class="group">Guides</p>
      {@render sections(guides)}
      {#if reference.length}
        <p class="group">Configuration reference</p>
        {@render sections(reference)}
      {/if}
    </nav>
  {/key}
</div>

<style>
  .navigation { display: grid; gap: 1.4rem; }
  .group { margin: 0 .625rem .25rem; color: var(--muted); font-size: .8125rem; font-weight: 500; }
  .sections details + .group { margin-top: .875rem; padding-top: 1rem; border-top: 1px solid var(--grid-line); }
  .sections details[open] { margin-bottom: .5rem; }
  summary, a { --rest: var(--surface); display: flex; align-items: center; gap: .5rem; min-height: var(--control-height); padding: .375rem .625rem; font-size: .875rem; line-height: 1.35; }
  summary { font-weight: 600; }
  .sections summary :global(svg) { color: var(--muted); }
  .sections details:not([open]) summary :global(svg) { transform: rotate(-90deg); }
  .pages { margin-inline-start: 1.125rem; padding-inline-start: 1rem; border-inline-start: 1px solid var(--grid-line); }
  .pages a { min-height: var(--control-small); color: var(--muted); overflow-wrap: anywhere; }
  .pages a:is(:hover, :focus-visible, [aria-current]) { color: var(--text); }
  .pages a[aria-current] { font-weight: 500; }
  @media (pointer: coarse) {
    .pages a { min-height: var(--control-height); }
  }
  a[aria-current] { --rest: var(--background); }
  .picker { margin-bottom: -.75rem; background: var(--surface); border-radius: var(--radius-control); border: 1px solid var(--line); }
  .picker summary { padding: .68rem .75rem; font-size: .97rem; margin: 0; }
  .picker summary :global(svg:last-child) { margin-left: auto; color: var(--muted); }
  .picker[open] summary :global(svg:last-child) { transform: rotate(180deg); }
  .picker nav { border-top: 1px solid var(--line); padding: .2rem; }
  .picker a { min-height: 2.8rem; margin-block: .125rem; }
  .next { flex-shrink: 0; margin-left: auto; padding: .05rem .45rem; border-radius: var(--radius-small); font-size: .72rem; font-weight: 600; color: var(--text); background: var(--selected); }
</style>
