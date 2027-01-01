<script lang="ts">
  import PollenLogo from './PollenLogo.svelte';
  import { logoUrl } from './brand';
  import { discordUrl, githubUrl, pollenRepositoryUrl, redditUrl } from './links';
</script>

<footer class="site-footer container">
  <div class="footer-brand">
    <a class="wordmark" href="/#top" aria-label="Pollen home"><span class="brand-symbol"><PollenLogo /></span><span>Pollen</span></a>
    <p class="maker">Made by the <a href={githubUrl} target="_blank" rel="noreferrer">noctalia-dev</a> team</p>
  </div>
  <nav aria-labelledby="footer-explore">
    <h2 id="footer-explore">Explore</h2>
    <ul>
      <li><a href="/docs/tour/">Take a tour</a></li>
      <li><a href="/docs/">Docs</a></li>
      <li><a href="/docs/umbriel/">Umbriel</a></li>
      <li><a href="/docs/luciole/">Luciole</a></li>
    </ul>
  </nav>
  <nav aria-labelledby="footer-project">
    <h2 id="footer-project">Project</h2>
    <ul>
      <li><a href="/releases">Releases</a></li>
      <li><a href="/blog">Blog</a></li>
      <li><a href="/ethos">Our ethos</a></li>
    </ul>
  </nav>
  <nav aria-labelledby="footer-community">
    <h2 id="footer-community">Community</h2>
    <ul>
      <li><a href={pollenRepositoryUrl ?? githubUrl} target="_blank" rel="noreferrer">GitHub</a></li>
      <li><a href={discordUrl} target="_blank" rel="noreferrer">Discord</a></li>
      <li><a href={redditUrl} target="_blank" rel="noreferrer">Reddit</a></li>
    </ul>
  </nav>
  <div class="utilities">
    <a href="/privacy">Privacy</a>
    <a href="/rss.xml" data-sveltekit-reload>RSS feed</a>
    <a href={logoUrl} download="pollen-logo.svg">Brand assets</a>
  </div>
</footer>

<style>
  .site-footer {
    display: grid;
    grid-template-columns: 1.5fr repeat(3, minmax(0, 1fr));
    align-items: start;
    gap: 2rem;
    margin-block-start: auto;
    padding-block: 3rem 1.5rem;
    border-top: 1px solid var(--line);
  }
  .wordmark { display: flex; align-items: center; gap: .55rem; font-size: 1.25rem; font-weight: 600; }
  .brand-symbol { width: 2rem; --logo-frame: var(--brand-frame); }
  .footer-brand { display: grid; gap: .35rem; }
  .maker { font-size: .8rem; color: var(--muted); }
  .maker a { text-decoration: underline; text-decoration-color: var(--line); text-underline-offset: .2em; }
  a:is(:hover, :focus-visible) { color: var(--accent); }
  nav h2 { font-size: 1rem; line-height: 2rem; }
  ul { list-style: none; margin: .5rem 0 0; padding: 0; font-size: .9375rem; }
  li a { display: inline-block; line-height: 2rem; color: var(--muted); }
  .utilities {
    grid-column: 1 / -1;
    display: flex;
    flex-wrap: wrap;
    gap: .5rem 1.5rem;
    padding-block-start: 1.25rem;
    padding-inline-end: 4rem;
    border-top: 1px solid var(--line);
    color: var(--muted);
    font-size: .8125rem;
    line-height: 1.75rem;
  }
  @media (max-width: 800px) {
    .site-footer { grid-template-columns: repeat(3, minmax(0, 1fr)); }
    .footer-brand { grid-column: 1 / -1; }
  }
  @media (max-width: 600px) {
    .site-footer { grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 1.5rem 1rem; padding-block-start: 2rem; }
    nav:last-of-type { grid-column: 1 / -1; }
  }
</style>
