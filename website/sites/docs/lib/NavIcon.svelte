<script lang="ts">
  import book from '@tabler/icons-svelte-runes/icons/book';
  import home from '@tabler/icons-svelte-runes/icons/home';
  import layers from '@tabler/icons-svelte-runes/icons/layers-intersect';
  import rocket from '@tabler/icons-svelte-runes/icons/rocket';
  import keyboard from '@tabler/icons-svelte-runes/icons/keyboard';
  import layout from '@tabler/icons-svelte-runes/icons/layout-dashboard';
  import stack from '@tabler/icons-svelte-runes/icons/stack-2';
  import grid from '@tabler/icons-svelte-runes/icons/layout-grid';
  import windowIcon from '@tabler/icons-svelte-runes/icons/app-window';
  import settings from '@tabler/icons-svelte-runes/icons/settings';
  import monitor from '@tabler/icons-svelte-runes/icons/device-desktop';
  import mouse from '@tabler/icons-svelte-runes/icons/mouse';
  import palette from '@tabler/icons-svelte-runes/icons/palette';
  import apps from '@tabler/icons-svelte-runes/icons/apps';
  import adjustments from '@tabler/icons-svelte-runes/icons/adjustments';
  import clipboard from '@tabler/icons-svelte-runes/icons/clipboard';
  import folder from '@tabler/icons-svelte-runes/icons/folder';
  import columns from '@tabler/icons-svelte-runes/icons/layout-columns';
  import eye from '@tabler/icons-svelte-runes/icons/eye';
  import switcher from '@tabler/icons-svelte-runes/icons/arrows-exchange';
  import chart from '@tabler/icons-svelte-runes/icons/chart-pie';

  const icons: Record<string, typeof book> = {
    book, home, layers, apps, adjustments, clipboard, folder, columns, eye, rocket, keyboard,
    layout, stack, grid, window: windowIcon, settings, monitor, mouse, palette, switcher, chart
  };
  let { name, size = 18 }: { name: string; size?: number } = $props();
  const Icon = $derived(icons[name] ?? book);
</script>

<Icon {size} stroke={1.7} aria-hidden="true" />
