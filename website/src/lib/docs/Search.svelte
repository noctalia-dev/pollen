<script lang="ts">
  import IconSearch from '@tabler/icons-svelte-runes/icons/search';
  import IconX from '@tabler/icons-svelte-runes/icons/x';
  import IconFile from '@tabler/icons-svelte-runes/icons/file-text';
  import IconCode from '@tabler/icons-svelte-runes/icons/code';
  import type { Snippet } from 'svelte';
  import { searchDocs, type SearchHit } from './search';
  import type { SearchEntry } from './content';

  let { url }: { url: string } = $props();
  let dialog: HTMLDialogElement;
  let input: HTMLInputElement;
  let entries = $state<SearchEntry[]>([]);
  let query = $state('');
  let failed = $state(false);
  let list: HTMLDivElement;
  let picked = $state<number>();
  const hits = $derived(searchDocs(entries, query));
  // Results sit under their page. The page's own row opens it, so a page that matched is not repeated below.
  const results = $derived.by(() => {
    const groups = new Map<string, { page: SearchHit; hits: SearchHit[] }>();
    for (const hit of hits) {
      const href = hit.href.split('#')[0];
      let group = groups.get(href);
      if (!group) groups.set(href, group = { page: { ...hit, href, heading: '', item: undefined, excerpt: [] }, hits: [] });
      if (hit.heading || hit.item) group.hits.push(hit);
      else group.page = hit;
    }
    let index = 0;
    return [...groups.values()].map(({ page, hits }) => ({ page, index: index++, rows: hits.map(hit => ({ hit, index: index++ })) }));
  });
  // Enter opens the best match, which may be a row below its page.
  const best = $derived(hits[0] && (hits[0].heading || hits[0].item) ? 1 : 0);
  const selected = $derived(picked ?? best);

  function reset() {
    picked = undefined;
    list.scrollTop = 0;
  }

  async function openSearch() {
    if (dialog.open) return;
    query = '';
    reset();
    failed = false;
    dialog.showModal();
    input.focus();
    if (entries.length) return;
    try {
      const response = await fetch(url);
      if (!response.ok) throw new Error();
      entries = await response.json();
    } catch { failed = true; }
  }

  function keydown(event: KeyboardEvent) {
    if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === 'k') {
      event.preventDefault();
      openSearch();
    } else if (dialog.open && event.key === 'Escape') {
      event.preventDefault();
      dialog.close();
    } else if (dialog.open) {
      if (event.target !== input || event.isComposing) return;
      const links = list.querySelectorAll('a');
      if (event.key === 'Enter') {
        // Closing returns focus to the trigger, and the same key press would open the search again.
        event.preventDefault();
        links[selected]?.click();
      } else if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
        event.preventDefault();
        if (!links.length) return;
        picked = (selected + (event.key === 'ArrowDown' ? 1 : -1) + links.length) % links.length;
        links[picked].scrollIntoView({ block: 'nearest' });
      }
    }
  }
</script>

{#snippet option(hit: SearchHit, index: number, content: Snippet<[SearchHit]>)}
  <a class="action" id="search-result-{index}" role="option" aria-selected={index === selected} tabindex="-1"
    href={hit.href} onclick={() => dialog.close()} onpointermove={() => picked = index}>
    {@render content(hit)}
  </a>
{/snippet}

{#snippet excerpt(hit: SearchHit)}
  {#if hit.excerpt.length}
    <small class="excerpt">{#each hit.excerpt as part}{#if part.marked}<mark>{part.text}</mark>{:else}{part.text}{/if}{/each}</small>
  {/if}
{/snippet}

{#snippet pageRow(hit: SearchHit)}
  {#if hit.reference}<IconCode size={18} stroke={1.7} aria-hidden="true" />
  {:else}<IconFile size={18} stroke={1.7} aria-hidden="true" />{/if}
  <span class="hit"><strong>{hit.page}</strong> <small>{hit.section}</small>{@render excerpt(hit)}</span>
{/snippet}

{#snippet matchRow(hit: SearchHit)}
  <span class="hit">
    {#if hit.item}<code>{hit.item}</code>{:else}{hit.heading}{/if}
    {#if hit.item && hit.heading.startsWith('[')}<small>{hit.heading}</small>{/if}
    {@render excerpt(hit)}
  </span>
{/snippet}

<svelte:window onkeydown={keydown} />
<button class="action trigger" aria-keyshortcuts="Control+k Meta+k" aria-haspopup="dialog" onclick={openSearch}>
  <IconSearch size={19} stroke={1.8} aria-hidden="true" />
  <span>Search documentation</span>
  <kbd>Ctrl K</kbd>
</button>
<dialog bind:this={dialog} aria-label="Search documentation" closedby="any">
  <div class="search-bar">
    <div class="field">
      <IconSearch size={21} stroke={1.7} aria-hidden="true" />
      <input type="search" bind:this={input} bind:value={query} oninput={reset}
        role="combobox" aria-expanded={hits.length > 0} aria-controls="search-results" aria-autocomplete="list"
        aria-activedescendant={hits.length ? `search-result-${selected}` : undefined}
        aria-label="Search documentation" placeholder="Search documentation" />
    </div>
    <button class="action icon" aria-label="Close search" onclick={() => dialog.close()}><IconX size={20} aria-hidden="true" /></button>
  </div>
  <p role="status">
    {#if failed}Couldn’t load search. Close and reopen to retry.
    {:else if !entries.length}Loading guides…
    {:else if !query.trim()}All guides
    {:else if !hits.length}No matches. Try a different word.
    {:else}{hits.length} {hits.length === 1 ? 'result' : 'results'}{/if}
  </p>
  <div class="results" id="search-results" role="listbox" aria-label="Results" bind:this={list}>
    {#each results as { page, index, rows } (page.href)}
      <div class="group" role="group" aria-label={page.page}>
        {@render option(page, index, pageRow)}
        {#if rows.length}
          <div class="rows" role="presentation">
            {#each rows as row}{@render option(row.hit, row.index, matchRow)}{/each}
          </div>
        {/if}
      </div>
    {/each}
  </div>
</dialog>

<style>
  .trigger { display: flex; align-items: center; gap: .75rem; width: min(28.75rem, 34vw); padding: 0 .75rem; height: var(--control-height); color: var(--muted); font-size: .875rem; border-radius: var(--radius-card); }
  .trigger:hover { color: var(--text); }
  kbd { font: inherit; font-size: .6875rem; white-space: nowrap; margin-left: auto; padding: .25rem .5rem; background: var(--surface); border-radius: var(--radius-control); }
  dialog { background: var(--surface); color: var(--text); border: 1px solid var(--grid-line); border-radius: var(--radius-panel); padding: .875rem; width: min(36rem, 94vw); max-height: 77dvh; margin: 12dvh auto auto; box-shadow: 0 1.5rem 5rem var(--floating-shadow); }
  dialog[open] { display: flex; flex-direction: column; }
  dialog::backdrop { background: color-mix(in srgb, var(--pollen-shadow) 60%, transparent); backdrop-filter: blur(4px); }
  .search-bar { display: flex; gap: .5rem; }
  .search-bar button { --rest: var(--surface); }
  .field { flex: 1; min-width: 0; display: flex; align-items: center; gap: .75rem; padding-inline: .75rem; background: var(--background); border-radius: var(--radius-card); color: var(--muted); }
  input { flex: 1; min-width: 0; height: var(--control-height); background: transparent; color: var(--text); border: 0; font-size: .9375rem; }
  input::placeholder { color: var(--muted); }
  .field:has(input:focus-visible) { outline: 2px solid var(--focus); }
  input:focus-visible { outline: none; }
  p { color: var(--muted); padding: 1rem .75rem .5rem; font-size: .8125rem; }
  .results { overflow: auto; }
  .group:has(.rows) { padding-bottom: .5rem; }
  .rows { margin-inline-start: 1.25rem; padding-inline-start: .75rem; border-inline-start: 1px solid var(--grid-line); }
  a { --rest: var(--surface); display: flex; align-items: center; gap: .75rem; padding: .5rem .75rem; font-size: .875rem; line-height: 1.4; }
  a[aria-selected="true"] { --rest: var(--selected); }
  a :global(svg) { flex-shrink: 0; color: var(--muted); }
  .hit { min-width: 0; overflow-wrap: anywhere; }
  strong { font-weight: 600; }
  small { margin-inline-start: .375rem; font-size: .8125rem; color: var(--muted); }
  .excerpt { display: block; margin: .125rem 0 0; overflow: hidden; white-space: nowrap; text-overflow: ellipsis; }
  a[aria-selected="true"] small { color: var(--text); }
  mark { background: none; color: var(--text); font-weight: 600; }
  @media (max-width: 50rem) { kbd { display: none; } }
  @media (max-width: 760px) {
    .trigger { width: var(--control-height); flex-shrink: 0; justify-content: center; padding: 0; --rest: var(--surface); color: var(--text); }
    .trigger span { position: absolute; clip-path: inset(50%); height: 1px; width: 1px; overflow: hidden; }
  }
</style>
