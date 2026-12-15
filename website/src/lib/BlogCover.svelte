<script lang="ts">
  import PollenLogo from './PollenLogo.svelte';
  let { kind = 'brand', image, alt = '', eager = false }: { kind?: 'brand' | 'layouts'; image?: string; alt?: string; eager?: boolean } = $props();
</script>

<div class="cover" class:brand={!image && kind === 'brand'} class:layouts={!image && kind === 'layouts'} aria-hidden={image ? undefined : true}>
  {#if image}
    <img src={image} {alt} loading={eager ? 'eager' : 'lazy'} decoding="async" />
  {:else if kind === 'brand'}
    <div class="cover-mark"><PollenLogo /></div>
  {:else}
    <div class="window window-back"><span></span></div>
    <div class="window window-front"><span></span><div class="window-grid"><i></i><i></i><i></i></div></div>
  {/if}
</div>

<style>
  .cover { position: relative; display: grid; place-items: center; width: 100%; height: 100%; overflow: hidden; background: var(--visual-background); }
  .brand { background: var(--brand-orange); }
  img { display: block; width: 100%; height: 100%; object-fit: contain; }
  .cover-mark { position: absolute; inset: 10%; --logo-petals: var(--brand-charcoal); --logo-frame: color-mix(in srgb, var(--brand-charcoal) 45%, transparent); }
  .cover-mark :global(svg) { width: 100%; height: 100%; }
  .layouts { background: var(--project-background); }
  .window { position: absolute; width: 61%; height: 63%; border: 1px solid var(--diagram-window-border); border-radius: .55rem; background: var(--visual-background); overflow: hidden; }
  .window > span { display: block; height: 14%; min-height: .75rem; border-bottom: 1px solid var(--line); }
  .window-back { left: 12%; top: 16%; transform: rotate(-9deg); }
  .window-front { left: 28%; top: 28%; transform: rotate(5deg); border-color: var(--icon-border); }
  .window-grid { display: grid; grid-template-columns: 1.15fr 1fr; grid-template-rows: 1fr 1fr; gap: .45rem; height: 86%; padding: .6rem; }
  .window-grid i { border-radius: .2rem; background: var(--diagram-window); border: 1px solid var(--diagram-window-border); }
  .window-grid i:first-child { grid-row: span 2; background: var(--accent); border-color: var(--accent); }
</style>
