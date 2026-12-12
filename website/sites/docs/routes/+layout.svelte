<script lang="ts">
  import '@fontsource-variable/inter/wght.css';
  import '../app.css';
  import mark from '../../../../brand/logo/pollen-mark.svg?url';
  import palette from '../../../../brand/colors/shell/Pollen.json';
  import Header from '../lib/Header.svelte';

  let { children } = $props();
</script>

<svelte:head>
  <link rel="icon" href={mark} type="image/svg+xml" />
</svelte:head>

<div class="docs" style:--orange={palette.dark.primary} style:--ochre={palette.light.primary}>
  <a class="skip-link" href="#main">Skip to content</a>
  <Header />
  {@render children()}
</div>
