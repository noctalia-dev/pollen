<script lang="ts">
  import IconSearch from '@tabler/icons-svelte-runes/icons/search';
  import IconX from '@tabler/icons-svelte-runes/icons/x';
  import IconFile from '@tabler/icons-svelte-runes/icons/file-text';
  import IconHash from '@tabler/icons-svelte-runes/icons/hash';
  import { searchDocs } from './search';
  import type { SearchEntry } from './content';

  let { url }: { url: string } = $props();
  let dialog: HTMLDialogElement;
  let input: HTMLInputElement;
  let entries = $state<SearchEntry[]>([]);
  let query = $state('');
  let failed = $state(false);
  const hits = $derived(searchDocs(entries, query));

  async function openSearch() {
    if (dialog.open) return;
    query = '';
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
      const links = Array.from(dialog.querySelectorAll('a'));
      if (event.key === 'Enter' && event.target === input) {
        links[0]?.click();
      } else if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
        event.preventDefault();
        const index = links.indexOf(document.activeElement as HTMLAnchorElement);
        const next = index + (event.key === 'ArrowDown' ? 1 : -1);
        (links[next] ?? input).focus();
      }
    }
  }
</script>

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
      <input type="search" bind:this={input} bind:value={query} aria-label="Search documentation" placeholder="Search documentation" />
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
  <ul>
    {#each hits as hit (hit.href)}
      <li>
        <a class="action" href={hit.href} onclick={() => dialog.close()}>
          {#if hit.heading}<IconHash size={18} aria-hidden="true" />
          {:else}<IconFile size={18} stroke={1.7} aria-hidden="true" />{/if}
          <span>{hit.heading || hit.page}
            <small>{hit.heading ? `${hit.section} / ${hit.page}` : hit.section}</small>
          </span>
        </a>
      </li>
    {/each}
  </ul>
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
  ul { overflow: auto; list-style: none; margin: 0; padding: 0; }
  a { --rest: var(--surface); display: flex; align-items: center; gap: .75rem; padding: .625rem .75rem; font-size: .875rem; font-weight: 550; outline-offset: -2px; }
  small { display: block; margin-top: .25rem; font-size: .8125rem; font-weight: 400; color: var(--muted); }
  @media (max-width: 50rem) { kbd { display: none; } }
  @media (max-width: 760px) {
    .trigger { width: var(--control-height); flex-shrink: 0; justify-content: center; padding: 0; --rest: var(--surface); color: var(--text); }
    .trigger span { position: absolute; clip-path: inset(50%); height: 1px; width: 1px; overflow: hidden; }
  }
</style>
