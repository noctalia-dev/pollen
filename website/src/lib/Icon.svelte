<script lang="ts">
  import IconBrandGithub from '@tabler/icons-svelte-runes/icons/brand-github';
  import IconLayoutNavbar from '@tabler/icons-svelte-runes/icons/layout-navbar';
  import IconLayoutDashboard from '@tabler/icons-svelte-runes/icons/layout-dashboard';
  import IconFolder from '@tabler/icons-svelte-runes/icons/folder';
  import IconFileCode from '@tabler/icons-svelte-runes/icons/file-code';
  import IconAdjustmentsHorizontal from '@tabler/icons-svelte-runes/icons/adjustments-horizontal';
  import IconSettings from '@tabler/icons-svelte-runes/icons/settings';
  import IconSun from '@tabler/icons-svelte-runes/icons/sun';
  import IconMoon from '@tabler/icons-svelte-runes/icons/moon';
  import IconLock from '@tabler/icons-svelte-runes/icons/lock';
  import IconArrowUp from '@tabler/icons-svelte-runes/icons/arrow-up';
  import IconRss from '@tabler/icons-svelte-runes/icons/rss';

  const icons = {
    github: IconBrandGithub,
    shell: IconLayoutNavbar,
    windows: IconLayoutDashboard,
    folder: IconFolder,
    'file-code': IconFileCode,
    settings: IconSettings,
    adjustments: IconAdjustmentsHorizontal,
    sun: IconSun,
    moon: IconMoon,
    lock: IconLock,
    'arrow-up': IconArrowUp,
    rss: IconRss
  };

  type IconName = keyof typeof icons;
  let { name, size = 24 }: { name: IconName; size?: number } = $props();
  const Icon = $derived(icons[name]);
</script>

<Icon {size} stroke={1.5} aria-hidden="true" />
