<script lang="ts">
  import IconChevronDown from '@tabler/icons-svelte-runes/icons/chevron-down';
  import IconChevronRight from '@tabler/icons-svelte-runes/icons/chevron-right';
  import IconBranch from '@tabler/icons-svelte-runes/icons/git-branch';
  import IconTag from '@tabler/icons-svelte-runes/icons/tag';
  import NavIcon from './NavIcon.svelte';
  import type { PageLink } from './content';

  let { pages, current, programs, releaseHref, devHref }: {
    pages: PageLink[];
    current: PageLink;
    programs: PageLink[];
    releaseHref: string;
    devHref: string;
  } = $props();
  const programIcons: Record<string, string> = {
    Pollen: 'home', 'Desktop shell': 'monitor', Luciole: 'folder', Umbriel: 'layers'
  };
  const sections = $derived(Object.groupBy(pages, page => page.section));
  const dev = $derived(current.href === devHref);
  const home = $derived(current.program === 'Pollen');
</script>

{#snippet programLinks()}
  {#each programs as { program, href } (program)}
    {#if program !== current.program}
      <a {href}>
        <NavIcon name={programIcons[program]} size={20} />{program}
        <IconChevronRight size={15} aria-hidden="true" />
      </a>
    {/if}
  {/each}
{/snippet}

<div class="navigation">
  {#if !home}
    {#key current.href}
      <details class="picker">
        <summary aria-label="Switch program, current program {current.program}">
          <NavIcon name={programIcons[current.program]} size={20} />{current.program}
          <IconChevronDown size={17} aria-hidden="true" />
        </summary>
        <nav aria-label="Programs">{@render programLinks()}</nav>
      </details>
    {/key}
  {/if}
  <nav class="branches" aria-label="Documentation branch">
    <a href={releaseHref} aria-current={!dev ? 'true' : undefined}>
      <IconTag size={16} aria-hidden="true" />Release
    </a>
    <a href={devHref} aria-current={dev ? 'true' : undefined}>
      <IconBranch size={16} aria-hidden="true" />Dev
    </a>
  </nav>

  <nav aria-label="Documentation">
    {#each Object.entries(sections) as [section, links] (section)}
      <details open>
        <summary>{section}<IconChevronDown size={16} aria-hidden="true" /></summary>
        {#each links ?? [] as link (link.href)}
          <a href={link.href} aria-current={link.href === current.href ? 'page' : undefined}>
            <NavIcon name={link.icon} />{link.label}
          </a>
        {/each}
      </details>
    {/each}
    {#if home}
      <details class="programs" open>
        <summary>Programs<IconChevronDown size={16} aria-hidden="true" /></summary>
        {@render programLinks()}
      </details>
    {/if}
  </nav>
</div>

<style>
  .navigation { display: grid; gap: 1.4rem; }
  details + details { margin-top: 1.25rem; }
  summary, a { display: flex; align-items: center; gap: .7rem; border-radius: .5rem; }
  summary { padding: .45rem .7rem; margin-bottom: .35rem; font-weight: 600; font-size: .89rem; letter-spacing: -.015em; }
  summary :global(svg:last-child) { margin-left: auto; color: var(--muted); }
  summary:hover :global(svg:last-child) { color: var(--text); }
  details:not([open]):not(.picker) summary :global(svg:last-child) { transform: rotate(-90deg); }
  a { color: var(--nav); font-size: .905rem; line-height: 1.45; letter-spacing: -.01em; min-height: 2.45rem; margin-block: .12rem; padding: .5rem .72rem; }
  a :global(svg) { color: var(--muted); }
  a :global(svg:last-child:not(:first-child)) { margin-left: auto; }
  a:hover, .picker summary:hover { background: var(--hover); color: var(--text); }
  a[aria-current] { color: var(--accent); background: var(--selected); font-weight: 560; }
  a[aria-current] :global(svg) { color: inherit; }
  .picker { margin-bottom: -.75rem; background: var(--surface); border-radius: .55rem; border: 1px solid var(--stroke); }
  .picker summary { padding: .68rem .75rem; font-size: .97rem; margin: 0; }
  .picker[open] summary :global(svg:last-child) { transform: rotate(180deg); }
  .picker nav { border-top: 1px solid var(--line); padding: .2rem; }
  .picker a, .programs a { min-height: 2.8rem; }
  .branches { display: flex; padding: .2rem; background: var(--surface); border: 1px solid var(--line); border-radius: .55rem; }
  .branches a { flex: 1; justify-content: center; font-size: .83rem; gap: .4rem; min-height: 2.1rem; margin: 0; padding: .35rem; border-radius: .38rem; outline-offset: -2px; }
  .branches a[aria-current] { box-shadow: inset 0 0 0 1px color-mix(in srgb, var(--accent) 23%, transparent); }
</style>
