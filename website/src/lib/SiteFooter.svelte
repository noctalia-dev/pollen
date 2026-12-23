<script lang="ts">
  import PollenLogo from './PollenLogo.svelte';
  import { logoUrl } from './brand';
</script>

<footer class="site-footer container">
  <div class="footer-brand">
    <a class="wordmark" href="/#top" aria-label="Pollen home"><span class="brand-symbol"><PollenLogo /></span><span>pollen</span></a>
    <p class="maker">Made by the <a href="https://github.com/noctalia-dev" target="_blank" rel="noreferrer">noctalia-dev</a> team</p>
  </div>
  <div class="footer-links">
    <a href="/#desktop">Components</a>
    <a href="/#customization">Customization</a>
    <a href="/#plugins">Plugins</a>
    <a href="/releases">Releases</a>
    <a href="/blog">Blog</a>
    <a href="/rss.xml" data-sveltekit-reload>RSS feed</a>
    <a href="/docs/">Docs</a>
    <a href={logoUrl} download="pollen-logo.svg">Brand assets</a>
    <a href="https://github.com/noctalia-dev" target="_blank" rel="noreferrer">GitHub</a>
  </div>
</footer>

<style>
  .site-footer { display: flex; align-items: center; justify-content: space-between; gap: 2rem; min-height: 7rem; padding-block: 1.6rem; }
  .wordmark { display: flex; align-items: center; gap: .55rem; font-size: 1.4rem; font-weight: 600; letter-spacing: -.065em; }
  .brand-symbol { width: 2rem; --logo-frame: var(--brand-frame); }
  .footer-brand { display: grid; gap: .35rem; }
  .maker { font-size: .8rem; color: var(--muted); }
  .maker a { text-decoration: underline; text-decoration-color: var(--line); text-underline-offset: .2em; }
  .maker a:hover { color: var(--accent-text); }
  .footer-links { display: flex; flex-wrap: wrap; gap: 1.5rem; font-size: .875rem; color: var(--muted); }
  .footer-links a:hover { color: var(--accent-text); }
  @media (max-width: 720px) { .site-footer { flex-wrap: wrap; } }
  @media (max-width: 520px) { .site-footer { gap: 1.2rem; padding-block: 1.7rem; } .footer-links { gap: 1rem; } }
</style>
