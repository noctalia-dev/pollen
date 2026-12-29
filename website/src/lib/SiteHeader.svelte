<script lang="ts">
  import { onMount, type Snippet } from 'svelte';
  import { afterNavigate } from '$app/navigation';
  import { page } from '$app/state';
  import PollenLogo from './PollenLogo.svelte';
  import Icon from './Icon.svelte';
  import { githubUrl, pollenRepositoryUrl } from './links';

  let { docsHome, children }: { docsHome?: string; children?: Snippet } = $props();
  let lightTheme = $state(false);
  let retracted = $state(false);
  let height = $state(0);
  let lastY = 0;
  const onReleases = $derived(page.url.pathname.startsWith('/releases'));
  const onBlog = $derived(page.url.pathname.startsWith('/blog'));

  function followScroll() {
    const y = Math.max(0, Math.min(window.scrollY, document.documentElement.scrollHeight - window.innerHeight));
    // Let small trackpad movements accumulate without toggling on every change of direction.
    if (y > height && Math.abs(y - lastY) < 6) return;
    retracted = y > height && y > lastY;
    lastY = y;
  }

  afterNavigate(() => {
    lastY = window.scrollY;
    retracted = false;
  });

  function updateThemeAssets() {
    const background = getComputedStyle(document.documentElement).getPropertyValue('--background').trim();
    document.querySelector('meta[name="theme-color"]')?.setAttribute('content', background);
    const favicon = document.querySelector<HTMLLinkElement>('link[rel="icon"]');
    const href = lightTheme ? favicon?.dataset.lightHref : favicon?.dataset.darkHref;
    if (favicon && href) favicon.href = href;
  }

  function toggleTheme() {
    lightTheme = !lightTheme;
    const theme = lightTheme ? 'light' : 'dark';
    document.documentElement.dataset.theme = theme;
    updateThemeAssets();
    try { localStorage.setItem('pollen-theme', theme); } catch { /* Storage may be unavailable. */ }
  }

  onMount(() => {
    lightTheme = document.documentElement.dataset.theme === 'light';
    updateThemeAssets();
  });
</script>

<svelte:window onscroll={followScroll} />

<header class:retracted bind:clientHeight={height}>
  <div class="site-header {docsHome ? 'frame' : 'container'}" class:with-search={!!children}>
    <a class="wordmark" href="/#top" aria-label="Pollen home">
      <span class="brand-symbol"><PollenLogo /></span><span class="brand-name">Pollen</span>
    </a>
    {@render children?.()}
    <nav aria-label="Main navigation">
      <a class="action" href="/releases" aria-current={onReleases ? 'page' : undefined}>Releases</a>
      <a class="action" href="/blog" aria-current={onBlog ? 'page' : undefined}>Blog</a>
      <a class="action" href={docsHome ?? '/docs/'} aria-current={docsHome ? 'page' : undefined}>Docs</a>
      <a href={pollenRepositoryUrl ?? githubUrl} target="_blank" rel="noreferrer" class="action nav-github" aria-label="GitHub" title="GitHub"><Icon name="github" size={19} /></a>
      <button class="action theme-toggle" type="button" aria-label="Light mode" aria-pressed={lightTheme} title="Toggle light and dark mode" onclick={toggleTheme}>
        <span class="sun-icon"><Icon name="sun" size={18} /></span>
        <span class="moon-icon"><Icon name="moon" size={18} /></span>
      </button>
    </nav>
  </div>
</header>

<style>
  header { position: sticky; top: 0; z-index: 3; background: var(--surface); border-bottom: 1px solid var(--line); transition: transform var(--header-motion); }
  header.retracted:not(:has(:global(:focus-visible))) {
    transform: translateY(calc(-100% - var(--header-overhang, 0px)));
    & ~ :global(*) { --header-offset: 0px; }
  }
  .site-header { display: flex; align-items: center; justify-content: space-between; gap: 1.5rem; height: var(--header); }
  .wordmark, nav { display: flex; align-items: center; flex-shrink: 0; }
  .wordmark { gap: .5rem; font-size: 1.25rem; font-weight: 600; }
  .brand-symbol { width: 2.125rem; --logo-frame: var(--brand-frame); }
  nav { gap: .25rem; }
  nav :where(.action) { --rest: var(--surface); display: flex; align-items: center; justify-content: center; min-height: var(--control-height); font-size: .875rem; }
  nav :where(a) { padding-inline: .75rem; }
  .nav-github { margin-left: .5rem; padding: 0; }
  .nav-github, .theme-toggle { width: var(--control-height); }
  .moon-icon { display: none; }
  :global(html[data-theme='light']) .moon-icon { display: block; }
  :global(html[data-theme='light']) .sun-icon { display: none; }

  @media (max-width: 64rem) {
    .site-header { gap: 1rem; }
    nav { gap: .125rem; }
    nav :where(a) { padding-inline: .5rem; }
  }
  @media (max-width: 760px) {
    .with-search .wordmark { margin-right: auto; }
  }
  @media (max-width: 38rem) {
    .nav-github { display: none; }
  }
  @media (max-width: 520px) {
    .site-header { gap: .5rem; }
    .wordmark { font-size: 1.2rem; gap: .375rem; }
    .brand-symbol { width: 1.875rem; }
    nav { gap: 0; }
    nav :where(a) { padding-inline: .375rem; }
  }
  @media (max-width: 24rem) {
    .with-search .brand-name { display: none; }
  }
  @media (max-width: 22rem) {
    .brand-name { display: none; }
  }
</style>
