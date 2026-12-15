<script lang="ts">
  import '#lib/docs/docs.css';
  import { palette } from '#lib/brand.js';
  import SiteHeader from '#lib/SiteHeader.svelte';
  import Search from '#lib/docs/Search.svelte';

  let { data, children } = $props();

  const tones = ['blue', 'green', 'magenta', 'cyan', 'yellow', 'red'] as const;
  const codeColors = tones.map(tone =>
    `--code-${tone}: light-dark(${palette.light.terminal.normal[tone]}, ${palette.dark.terminal.normal[tone]})`
  ).join(';');
</script>

<div class="docs" style={codeColors}>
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
