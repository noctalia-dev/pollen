<script lang="ts">
  import { onDestroy } from 'svelte';
  import IconCopy from '@tabler/icons-svelte-runes/icons/copy';
  import IconCheck from '@tabler/icons-svelte-runes/icons/check';
  import IconLink from '@tabler/icons-svelte-runes/icons/link';

  let { code }: { code?: string } = $props();
  let status = $state('');
  let reset: ReturnType<typeof setTimeout>;
  onDestroy(() => clearTimeout(reset));

  async function copy() {
    try {
      await navigator.clipboard.writeText(code ?? location.href);
      status = 'Copied';
    } catch { status = 'Copy failed'; }
    clearTimeout(reset);
    reset = setTimeout(() => { status = ''; }, 2500);
  }
</script>

<button onclick={copy}>
  {#if status === 'Copied'}<IconCheck size={16} aria-hidden="true" />
  {:else if code !== undefined}<IconCopy size={16} stroke={1.7} aria-hidden="true" />
  {:else}<IconLink size={16} stroke={1.8} aria-hidden="true" />{/if}
  <span aria-live="polite">{status || (code !== undefined ? 'Copy code' : 'Copy link')}</span>
</button>

<style>
  button { display: inline-flex; gap: .4rem; align-items: center; padding: .35rem 0; color: var(--muted); font-size: .82rem; font-weight: 480; }
  button:hover { color: var(--accent-text); }
</style>
