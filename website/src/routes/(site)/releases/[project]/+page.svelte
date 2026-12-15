<script lang="ts">
  import ReleaseArchive from '#lib/ReleaseArchive.svelte';
  import type { PageData } from './$types';
  let { data }: { data: PageData } = $props();
</script>

<ReleaseArchive {data} />
