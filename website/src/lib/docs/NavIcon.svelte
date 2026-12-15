<script lang="ts">
  import { icons } from './icons';

  let { name, size = 18 }: { name: string; size?: number } = $props();
  const Icon = $derived(icons[name]);
</script>

<Icon {size} stroke={1.7} aria-hidden="true" />
