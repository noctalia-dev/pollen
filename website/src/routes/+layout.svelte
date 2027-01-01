<script lang="ts">
  import '@fontsource-variable/inter/wght.css';
  import 'virtual:pollen-palette.css';
  import '../app.css';
  import { pollenUrl } from '#lib/links.js';

  let { children } = $props();
</script>

<svelte:head>
  <link rel="alternate" type="application/rss+xml" title="Pollen blog and releases" href="/rss.xml" />
  <meta property="og:site_name" content="Pollen" />
  <meta property="og:image" content="{pollenUrl}/images/og.png" />
  <meta property="og:image:width" content="1200" />
  <meta property="og:image:height" content="630" />
  <meta property="og:image:alt" content="Pollen, a Linux desktop that's easy to learn and yours to shape" />
  <meta name="twitter:card" content="summary_large_image" />
</svelte:head>

{@render children()}
