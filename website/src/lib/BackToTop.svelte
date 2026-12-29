<script lang="ts">
  import { onMount } from 'svelte';
  import { afterNavigate } from '$app/navigation';
  import Icon from './Icon.svelte';

  let visible = $state(false);
  function update() { visible = window.scrollY > 320; }
  onMount(update);
  afterNavigate(update);
</script>

<svelte:window onscroll={update} />
{#if visible}
  <button class="action back-to-top" type="button" aria-label="Back to top" title="Back to top" onclick={() => window.scrollTo({ top: 0, behavior: 'auto' })}>
    <Icon name="arrow-up" size={23} />
  </button>
{/if}

<style>
  .back-to-top { position: fixed; z-index: 10; right: max(1.5rem, env(safe-area-inset-right)); bottom: max(1.5rem, env(safe-area-inset-bottom)); width: var(--control-large); height: var(--control-large); display: grid; place-items: center; padding: 0; border: 1px solid var(--grid-line); border-radius: var(--radius-control); --rest: var(--surface); color: var(--text); box-shadow: 0 3px 16px var(--floating-shadow); }
  @media (max-width: 520px) { .back-to-top { right: max(1rem, env(safe-area-inset-right)); bottom: max(1rem, env(safe-area-inset-bottom)); } }
</style>
