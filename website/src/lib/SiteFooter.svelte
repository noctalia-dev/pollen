<script lang="ts">
  import PollenLogo from './PollenLogo.svelte';
  import { logoUrl } from './brand';
</script>

<footer class="site-footer container">
  <a class="wordmark" href="/#top" aria-label="Pollen home"><span class="brand-symbol"><PollenLogo /></span><span>pollen</span></a>
  <div class="footer-links">
    <a href="/#desktop">Desktop</a>
    <a href="/#customization">Customization</a>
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
  .footer-links { display: flex; flex-wrap: wrap; gap: 1.5rem; font-size: .875rem; color: var(--muted); }
  .footer-links a:hover { color: var(--accent-text); }
  @media (max-width: 720px) { .site-footer { flex-wrap: wrap; } }
  @media (max-width: 520px) { .site-footer { gap: 1.2rem; padding-block: 1.7rem; } .footer-links { gap: 1rem; } }
</style>
