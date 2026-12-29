<script lang="ts">
  import { page } from '$app/state';
  import type { Heading } from './content';

  let { headings }: { headings: Heading[] } = $props();
  let active = $state('');

  $effect(() => {
    const hash = page.url.hash.slice(1);
    const targets = headings.map(({ id }) => document.getElementById(id)).filter(el => el !== null);
    const anchor = targets.find(el => encodeURIComponent(el.id) === hash);
    const root = document.documentElement;

    function update() {
      if (!targets.length) return;
      const offset = parseFloat(getComputedStyle(root).scrollPaddingTop) || 0;
      const limit = root.scrollHeight - window.innerHeight;
      const atEnd = window.scrollY >= limit - 2;
      const top = anchor?.getBoundingClientRect().top ?? -1;

      // Several links near the end can lead to the same scroll position.
      if (anchor && (Math.abs(top - offset) <= 2 || (atEnd && top >= offset - 2))) {
        active = anchor.id;
        return;
      }
      if (window.scrollY <= 1 || limit <= 0) {
        active = targets[0].id;
        return;
      }

      // Let the reading line reach the last heading even on a short page.
      const last = targets.at(-1)!;
      const start = Math.max(offset, window.innerHeight * .3);
      const end = last.getBoundingClientRect().top + window.scrollY - limit;
      const line = start + Math.max(0, end - start) * window.scrollY / limit;
      const current = targets.findLast(el => el.getBoundingClientRect().top <= line + 2);
      active = (atEnd ? last : current ?? targets[0]).id;
    }

    update();
    const observer = new ResizeObserver(update);
    observer.observe(document.body);
    window.addEventListener('scroll', update);
    window.addEventListener('resize', update);
    return () => {
      observer.disconnect();
      window.removeEventListener('scroll', update);
      window.removeEventListener('resize', update);
    };
  });

  function closeMenu(event: MouseEvent) {
    const menu = (event.currentTarget as HTMLAnchorElement).closest('details');
    if (menu) menu.open = false;
  }
</script>

<nav aria-label="On this page">
  {#each headings as heading (heading.id)}
    <a class:sub={heading.depth === 3} href="#{heading.id}" onclick={closeMenu}
      aria-current={heading.id === active ? 'location' : undefined}>{heading.title}</a>
  {/each}
</nav>

<style>
  nav { border-left: 1px solid var(--grid-line); }
  a { display: block; margin-left: -1px; border-left: 2px solid transparent; padding: .3rem 0 .3rem 1rem; color: var(--muted); line-height: 1.5; font-size: .875rem; overflow-wrap: anywhere; }
  a:is(:hover, :focus-visible) { color: var(--text); }
  a.sub { padding-left: 2rem; }
  a[aria-current] { color: var(--accent); border-color: currentColor; font-weight: 500; }
  @media (pointer: coarse) {
    a { padding-block: .5rem; }
  }
</style>
