<script lang="ts">
  import type { Snippet } from 'svelte';
  import type { Block } from './content';
  import { choose, chosen } from './tabs.svelte';

  let { tabs, content }: { tabs: { label: string; blocks: Block[] }[]; content: Snippet<[Block[]]> } = $props();

  const id = $props.id();
  const labels = $derived(tabs.map(tab => tab.label));
  const selected = $derived(chosen.labels.find(label => labels.includes(label)) ?? labels[0]);
  let list: HTMLDivElement;

  function keydown(event: KeyboardEvent) {
    const step = { ArrowRight: 1, ArrowLeft: -1 }[event.key];
    const index = event.key === 'Home' ? 0 : event.key === 'End' ? labels.length - 1
      : step === undefined ? -1 : (labels.indexOf(selected) + step + labels.length) % labels.length;
    if (index < 0) return;
    event.preventDefault();
    choose(labels[index]);
    list.querySelectorAll<HTMLElement>('[role="tab"]')[index].focus();
  }
</script>

<div class="tabs">
  <div class="list" role="tablist" tabindex="-1" bind:this={list} onkeydown={keydown}>
    {#each tabs as tab, i}
      <button role="tab" id="{id}-tab-{i}" aria-controls="{id}-panel-{i}" aria-selected={tab.label === selected}
        tabindex={tab.label === selected ? 0 : -1} onclick={() => choose(tab.label)}>{tab.label}</button>
    {/each}
  </div>
  {#each tabs as tab, i}
    <div role="tabpanel" id="{id}-panel-{i}" aria-labelledby="{id}-tab-{i}" hidden={tab.label !== selected}>
      {@render content(tab.blocks)}
    </div>
  {/each}
</div>

<style>
  .tabs { margin-block: 1.3rem; }
  .list { display: flex; flex-wrap: wrap; gap: .25rem; border-bottom: 1px solid var(--line); }
  button { padding: .5rem .8rem; margin-bottom: -1px; border-bottom: 2px solid transparent; color: var(--muted); font-size: .92rem; font-weight: 520; }
  button:hover { color: var(--text); }
  button[aria-selected='true'] { color: var(--accent-text); border-bottom-color: var(--accent-text); }
  [role='tabpanel'] > :global(:first-child) { margin-top: 1rem; }
</style>
