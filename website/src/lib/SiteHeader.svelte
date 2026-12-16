<script lang="ts">
  import { onMount, type Snippet } from 'svelte';
  import { page } from '$app/state';
  import PollenLogo from './PollenLogo.svelte';
  import Icon from './Icon.svelte';
  import { githubUrl } from './links';

  let { docsHome, children }: { docsHome?: string; children?: Snippet } = $props();
  let lightTheme = $state(false);
  const onReleases = $derived(page.url.pathname.startsWith('/releases'));
  const onBlog = $derived(page.url.pathname.startsWith('/blog'));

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

<header class="site-header container" class:with-search={!!children} id="top">
  <a class="wordmark" href="/#top" aria-label="Pollen home">
    <span class="brand-symbol"><PollenLogo /></span><span>pollen</span>
  </a>
  {@render children?.()}
  <nav aria-label="Main navigation">
    <a class="desktop-link" href="/#desktop">Components</a>
    <a class="customization-link" href="/#customization">Customization</a>
    <a class="plugins-link" href="/#plugins">Plugins</a>
    <a class="releases-link" href="/releases" aria-current={onReleases ? 'page' : undefined}>Releases</a>
    <a class="blog-link" href="/blog" aria-current={onBlog ? 'page' : undefined}>Blog</a>
    <a href={docsHome ?? '/docs/'} aria-current={docsHome ? 'page' : undefined}>Docs</a>
    <a href={docsHome ? `${githubUrl}/pollen` : githubUrl} target="_blank" rel="noreferrer" class="nav-github" aria-label="GitHub"><Icon name="github" size={19} /><span>GitHub</span></a>
    <button class="theme-toggle" type="button" aria-label="Light mode" aria-pressed={lightTheme} title="Toggle light and dark mode" onclick={toggleTheme}>
      <span class="sun-icon"><Icon name="sun" size={21} /></span>
      <span class="moon-icon"><Icon name="moon" size={21} /></span>
    </button>
  </nav>
</header>

<style>
  .site-header { display: flex; align-items: center; justify-content: space-between; gap: 2rem; height: 5.5rem; }
  .site-header.with-search { height: var(--header); }
  .with-search .wordmark, .with-search nav { flex-shrink: 0; }
  .wordmark { display: flex; align-items: center; gap: .55rem; font-size: 1.85rem; font-weight: 600; letter-spacing: -.065em; }
  .brand-symbol { width: 2.65rem; --logo-frame: var(--brand-frame); }
  nav { display: flex; gap: 2.15rem; align-items: center; }
  nav a { display: flex; align-items: center; gap: .55rem; font-size: .875rem; color: var(--nav-text); transition: color 160ms; }
  nav a:hover, nav a[aria-current] { color: var(--accent-text); }
  .nav-github { border-left: 1px solid var(--line); padding-left: 1.65rem; }
  .theme-toggle { display: grid; place-items: center; flex-shrink: 0; width: 2.65rem; height: 2.65rem; padding: 0; border: 1px solid var(--line); border-radius: var(--radius-control); color: var(--nav-text); background: transparent; transition: background 160ms, color 160ms; }
  .theme-toggle:hover { background: var(--control-hover); color: var(--accent-text); }
  .moon-icon { display: none; }
  :global(html[data-theme='light']) .moon-icon { display: block; }
  :global(html[data-theme='light']) .sun-icon { display: none; }

  @media (max-width: 82rem) {
    .with-search .plugins-link { display: none; }
  }
  @media (max-width: 76rem) {
    .with-search .customization-link, .with-search .desktop-link { display: none; }
  }
  @media (max-width: 64rem) {
    .site-header { gap: 1rem; }
    nav { gap: 1.2rem; }
    .nav-github { padding-left: 1rem; }
  }
  @media (max-width: 60rem) {
    .plugins-link, .nav-github span { display: none; }
  }
  @media (max-width: 760px) {
    .site-header { height: 4.8rem; }
    .with-search .wordmark { margin-right: auto; }
    .customization-link { display: none; }
  }
  @media (max-width: 38rem) {
    .nav-github { display: none; }
  }
  @media (max-width: 520px) {
    .site-header { gap: .75rem; height: 4.5rem; }
    .wordmark { font-size: 1.5rem; }
    .brand-symbol { width: 2.1rem; }
    nav { gap: .8rem; }
    .desktop-link, .with-search .releases-link { display: none; }
    .theme-toggle { width: 2.4rem; height: 2.4rem; }
  }
  @media (max-width: 23rem) {
    .blog-link { display: none; }
  }
</style>
