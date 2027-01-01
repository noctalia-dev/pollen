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
import adjustments from '@tabler/icons-svelte-runes/icons/adjustments-horizontal';
import clipboard from '@tabler/icons-svelte-runes/icons/clipboard';
import folder from '@tabler/icons-svelte-runes/icons/folder';
import columns from '@tabler/icons-svelte-runes/icons/layout-columns';
import eye from '@tabler/icons-svelte-runes/icons/eye';
import switcher from '@tabler/icons-svelte-runes/icons/arrows-exchange';
import chart from '@tabler/icons-svelte-runes/icons/chart-pie';
import bar from '@tabler/icons-svelte-runes/icons/layout-navbar';
import dock from '@tabler/icons-svelte-runes/icons/layout-bottombar';
import bell from '@tabler/icons-svelte-runes/icons/bell';
import photo from '@tabler/icons-svelte-runes/icons/photo';
import screenshot from '@tabler/icons-svelte-runes/icons/screenshot';
import lock from '@tabler/icons-svelte-runes/icons/lock';
import bluetooth from '@tabler/icons-svelte-runes/icons/bluetooth';
import wifi from '@tabler/icons-svelte-runes/icons/wifi';
import cloud from '@tabler/icons-svelte-runes/icons/cloud';
import puzzle from '@tabler/icons-svelte-runes/icons/puzzle';
import battery from '@tabler/icons-svelte-runes/icons/battery';
import calendar from '@tabler/icons-svelte-runes/icons/calendar';
import volume from '@tabler/icons-svelte-runes/icons/volume';
import shield from '@tabler/icons-svelte-runes/icons/shield-lock';
import packageIcon from '@tabler/icons-svelte-runes/icons/package';
import snowflake from '@tabler/icons-svelte-runes/icons/snowflake';
import terminal from '@tabler/icons-svelte-runes/icons/terminal';

// Icon names usable in docs front matter. The docs build rejects any other name.
export const icons: Record<string, typeof book> = {
  book, home, layers, apps, adjustments, clipboard, folder, columns, eye, rocket, keyboard,
  layout, stack, grid, window: windowIcon, settings, monitor, mouse, palette, switcher, chart,
  bar, dock, bell, photo, screenshot, lock, bluetooth, wifi, cloud, puzzle, battery, calendar, volume, shield,
  package: packageIcon, snowflake, terminal
};
