<script lang="ts">
  import '#lib/docs/docs.css';
  import { palette } from '#lib/brand.js';
  import Header from '#lib/docs/Header.svelte';

  let { data, children } = $props();
</script>

<div class="docs" style:--orange={palette.dark.primary} style:--ochre={palette.light.primary}>
  <a class="skip-link" href="#main">Skip to content</a>
  <Header home={data.home} />
  {@render children()}
</div>
