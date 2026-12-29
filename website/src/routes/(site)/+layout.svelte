<script lang="ts">
  import '#lib/site.css';
  import SiteHeader from '#lib/SiteHeader.svelte';
  import SiteFooter from '#lib/SiteFooter.svelte';
  import BackToTop from '#lib/BackToTop.svelte';

  let { children } = $props();
</script>

<svelte:head>
  <link rel="alternate" type="application/rss+xml" title="Pollen blog" href="/blog/rss.xml" />
  <link rel="alternate" type="application/rss+xml" title="All project releases" href="/releases/rss.xml" />
</svelte:head>

<div class="site" id="top">
  <a class="skip-link" href="#main">Skip to content</a>
  <SiteHeader />
  {@render children()}
  <SiteFooter />
  <BackToTop />
</div>
