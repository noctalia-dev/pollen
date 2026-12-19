<script lang="ts">
  import '#lib/docs/docs.css';
  import SiteHeader from '#lib/SiteHeader.svelte';
  import Search from '#lib/docs/Search.svelte';

  let { data, children } = $props();
</script>

<div class="docs">
  <a class="skip-link" href="#main">Skip to content</a>
  <div class="docs-header">
    <div class="frame">
      <SiteHeader docsHome={data.home}>
        <Search url="{data.home}search.json" />
      </SiteHeader>
    </div>
  </div>
  {@render children()}
</div>
