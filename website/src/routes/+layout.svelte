<script lang="ts">
  import '@fontsource-variable/inter/wght.css';
  import 'virtual:pollen-palette.css';
  import '../app.css';

  let { children } = $props();
</script>

<svelte:head>
  <link rel="alternate" type="application/rss+xml" title="Pollen blog and releases" href="/rss.xml" />
</svelte:head>

{@render children()}
