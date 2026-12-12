<script lang="ts">
  import { onMount } from 'svelte';
  import { page } from '$app/state';
  import IconArrowUpRight from '@tabler/icons-svelte-runes/icons/arrow-up-right';
  import IconBrandGithub from '@tabler/icons-svelte-runes/icons/brand-github';
  import IconMoon from '@tabler/icons-svelte-runes/icons/moon';
  import IconSun from '@tabler/icons-svelte-runes/icons/sun';
  import mark from '../../../../brand/logo/pollen-mark.svg?url';
  import { githubUrl, pollen } from '../../../shared/links';
  import Search from './Search.svelte';

  let light = $state(false);
  onMount(() => { light = document.documentElement.dataset.theme === 'light'; });

  function toggleTheme() {
    light = !light;
    const theme = light ? 'light' : 'dark';
    document.documentElement.dataset.theme = theme;
    try { localStorage.setItem('pollen-theme', theme); } catch { /* Storage is optional. */ }
  }
</script>

<header>
  <div class="frame bar">
    <a class="brand" href={page.url.pathname.startsWith('/dev/') ? '/dev/' : '/'} aria-label="Pollen Docs home">
      <img src={mark} width="38" height="38" alt="" />
      Pollen <span>Docs</span>
    </a>
    <Search />
    <nav aria-label="Site">
      <a class="website" href={pollen.url}>Pollen website <IconArrowUpRight size={16} aria-hidden="true" /></a>
      <a class="icon" href="{githubUrl}/pollen" aria-label="Pollen on GitHub" title="Pollen on GitHub">
        <IconBrandGithub size={22} stroke={1.7} aria-hidden="true" />
      </a>
      <button class="icon" aria-label="Light mode" aria-pressed={light} title="Toggle light and dark mode" onclick={toggleTheme}>
        {#if light}<IconMoon size={21} stroke={1.7} aria-hidden="true" />
        {:else}<IconSun size={21} stroke={1.7} aria-hidden="true" />{/if}
      </button>
    </nav>
  </div>
</header>

<style>
  header { position: sticky; inset-block-start: 0; z-index: 3; background: var(--background); border-bottom: 1px solid var(--line); }
  .bar { height: var(--header); display: grid; align-items: center; grid-template-columns: 1fr minmax(16rem, 26rem) 1fr; gap: 1.5rem; }
  .brand { display: flex; align-items: center; gap: .55rem; width: fit-content; font-weight: 640; font-size: 1.45rem; letter-spacing: -.055em; }
  .brand span { display: flex; align-items: center; gap: .78rem; font-size: 1.15rem; font-weight: 470; color: var(--nav); letter-spacing: -.035em; }
  .brand span::before { content: ''; height: 1.3rem; width: 1px; background: var(--stroke); transform: rotate(20deg); margin-left: .35rem; }
  nav, .website { display: flex; align-items: center; }
  nav { justify-self: end; gap: .32rem; color: var(--nav); }
  .website { gap: .3rem; padding-right: 1.25rem; margin-right: .55rem; min-height: 1.5rem; border-right: 1px solid var(--line); font-size: .88rem; font-weight: 480; white-space: nowrap; }
  .website:hover { color: var(--accent); }
  @media (max-width: 67rem) {
    .bar { grid-template-columns: auto minmax(12rem, 24rem) auto; justify-content: space-between; }
    .website { display: none; }
  }
  @media (max-width: 44rem) {
    .bar { display: flex; gap: .1rem; }
    .brand { margin-right: auto; font-size: 1.25rem; gap: .35rem; }
    .brand span { font-size: 1rem; gap: .6rem; }
    .brand img { width: 2rem; height: 2rem; }
    nav { gap: .1rem; }
  }
  @media (max-height: 28rem) { header { position: static; } }
</style>
