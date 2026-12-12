<script lang="ts">
  import { page } from '$app/state';
  import IconSearch from '@tabler/icons-svelte-runes/icons/search';
  import IconX from '@tabler/icons-svelte-runes/icons/x';
  import IconFile from '@tabler/icons-svelte-runes/icons/file-text';
  import IconHash from '@tabler/icons-svelte-runes/icons/hash';
  import { searchDocs } from './search';
  import type { SearchEntry } from './content';

  let dialog: HTMLDialogElement;
  let input: HTMLInputElement;
  let entries = $state<SearchEntry[]>([]);
  let query = $state('');
  let failed = $state(false);
  const dev = $derived(page.url.pathname.startsWith('/dev/'));
  const branch = $derived(entries.filter(entry => entry.href.startsWith('/dev/') === dev));
  const hits = $derived(searchDocs(branch, query));

  async function openSearch() {
    if (dialog.open) return;
    query = '';
    failed = false;
    dialog.showModal();
    input.focus();
    if (entries.length) return;
    try {
      const response = await fetch('/search.json');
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
<button class="trigger" aria-keyshortcuts="Control+k Meta+k" aria-haspopup="dialog" onclick={openSearch}>
  <IconSearch size={19} stroke={1.8} aria-hidden="true" />
  <span>Search documentation</span>
  <kbd>Ctrl K</kbd>
</button>
<dialog bind:this={dialog} aria-label="Search documentation" closedby="any">
  <div class="field">
    <IconSearch size={21} stroke={1.7} aria-hidden="true" />
    <input type="search" bind:this={input} bind:value={query} aria-label="Search documentation" placeholder="Search documentation" />
    <button class="icon" aria-label="Close search" onclick={() => dialog.close()}><IconX size={20} aria-hidden="true" /></button>
  </div>
  <p role="status">
    {#if failed}Couldn’t load search. Close and reopen to retry.
    {:else if !entries.length}Loading guides…
    {:else if !query.trim()}All guides · {dev ? 'Dev' : 'Release'}
    {:else if !hits.length}No matches. Try a different word.
    {:else}{hits.length} {hits.length === 1 ? 'result' : 'results'}{/if}
  </p>
  <ul>
    {#each hits as hit (hit.href)}
      <li>
        <a href={hit.href} onclick={() => dialog.close()}>
          {#if hit.heading}<IconHash size={18} aria-hidden="true" />
          {:else}<IconFile size={18} stroke={1.7} aria-hidden="true" />{/if}
          <span>{hit.heading || hit.page}
            <small>{hit.heading ? `${hit.program} / ${hit.page}` : hit.program}</small>
          </span>
        </a>
      </li>
    {/each}
  </ul>
</dialog>

<style>
  .trigger { display: flex; align-items: center; gap: .68rem; padding: 0 .7rem 0 .85rem; height: 2.65rem; color: var(--muted); font-size: .9rem; border: 1px solid var(--stroke); border-radius: .55rem; background: var(--surface); }
  .trigger:hover { color: var(--text); border-color: var(--muted); }
  kbd { font: inherit; font-size: .75rem; margin-left: auto; padding: .18rem .4rem; border: 1px solid var(--stroke); border-radius: .32rem; }
  dialog { background: var(--background); color: var(--text); border: 1px solid var(--stroke); border-radius: .9rem; padding: 0; width: min(36rem, 94vw); max-height: 77dvh; margin: 12dvh auto auto; box-shadow: 0 1.5rem 5rem #0005; }
  dialog[open] { display: flex; flex-direction: column; }
  dialog::backdrop { background: #080706a8; backdrop-filter: blur(4px); }
  .field { display: flex; align-items: center; gap: .75rem; padding: .65rem 1rem; border-bottom: 1px solid var(--line); color: var(--nav); }
  input { flex: 1; min-width: 0; padding: .65rem .25rem; background: transparent; color: var(--text); border: 0; font: inherit; }
  input::placeholder { color: var(--muted); }
  input:focus-visible { outline-offset: 0; border-radius: .3rem; }
  p { color: var(--muted); padding: 1rem 1.25rem .4rem; font-size: .85rem; }
  ul { overflow: auto; list-style: none; margin: 0; padding: .5rem; }
  a { display: flex; align-items: center; gap: .75rem; padding: .8rem; font-size: .925rem; border-radius: .45rem; outline-offset: -2px; }
  a:hover, a:focus-visible { background: var(--selected); color: var(--accent); }
  small { display: block; margin-top: .2rem; color: var(--nav); }
  @media (max-width: 44rem) {
    .trigger { width: 2.5rem; justify-content: center; padding: 0; border: 0; background: transparent; color: var(--nav); }
    .trigger span { position: absolute; clip-path: inset(50%); height: 1px; width: 1px; overflow: hidden; }
    kbd { display: none; }
  }
</style>
