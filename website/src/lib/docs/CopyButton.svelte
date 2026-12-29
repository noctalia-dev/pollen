<script lang="ts">
  import { onDestroy } from 'svelte';
  import IconCopy from '@tabler/icons-svelte-runes/icons/copy';
  import IconCheck from '@tabler/icons-svelte-runes/icons/check';
  import IconLink from '@tabler/icons-svelte-runes/icons/link';
  import IconFileSettings from '@tabler/icons-svelte-runes/icons/file-settings';

  let { code, path }: { code?: string; path?: string } = $props();
  let status = $state('');
  let reset: ReturnType<typeof setTimeout>;
  onDestroy(() => clearTimeout(reset));

  async function copy() {
    try {
      await navigator.clipboard.writeText(path ?? code ?? location.href);
      status = 'Copied';
    } catch { status = 'Copy failed'; }
    clearTimeout(reset);
    reset = setTimeout(() => { status = ''; }, 2500);
  }
</script>

<button class="action" onclick={copy} class:file={path} title={path ? 'Copy file path' : undefined}>
  {#if path}
    <IconFileSettings size={17} stroke={1.8} aria-hidden="true" />
    <code>{path}</code>
  {/if}
  {#if status === 'Copied'}<IconCheck size={16} aria-hidden="true" />
  {:else if path || code !== undefined}<IconCopy size={16} stroke={1.7} aria-hidden="true" />
  {:else}<IconLink size={16} stroke={1.8} aria-hidden="true" />{/if}
  <span aria-live="polite" class:sr-only={path && status !== 'Copy failed'}>{status || (path ? 'Copy file path' : code !== undefined ? 'Copy code' : 'Copy link')}</span>
</button>

<style>
  button { --rest: var(--copy-background, var(--background)); display: inline-flex; gap: .375rem; align-items: center; padding: .375rem .5rem; min-height: var(--control-small); color: var(--muted); font-size: .8125rem; }
  button:is(:hover, :focus-visible) { color: var(--text); }
  .file { --rest: var(--surface); max-width: 100%; gap: .5rem; border: 1px solid var(--grid-line); }
  .file :global(svg:first-child) { color: var(--accent); }
  .file code { font-size: clamp(.72rem, 3.6vw, .82rem); color: var(--text); text-align: left; overflow-wrap: anywhere; }
  .sr-only { position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); }
</style>
