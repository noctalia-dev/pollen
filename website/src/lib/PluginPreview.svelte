<script lang="ts">
  import { onMount } from 'svelte';
  import Icon from './Icon.svelte';

  let hour12 = $state(false);
  // Show a fixed sample until the browser can supply the visitor's local time.
  let now = $state(new Date(2026, 0, 1, 16, 30));
  const time = $derived(now.toLocaleTimeString('en-US', {
    hour: '2-digit', minute: '2-digit', hourCycle: hour12 ? 'h12' : 'h23'
  }));

  onMount(() => {
    let timer: number;
    function tick() {
      now = new Date();
      timer = window.setTimeout(tick, 60_000 - now.getTime() % 60_000);
    }
    tick();
    return () => window.clearTimeout(timer);
  });
</script>

<div class="preview">
  <div class="toolbar">
    <span class="filename"><Icon name="file-code" size={19} />clock.luau</span>
    <div class="formats" role="group" aria-label="Clock format">
      <button type="button" aria-pressed={hour12} onclick={() => hour12 = true}>12h</button>
      <button type="button" aria-pressed={!hour12} onclick={() => hour12 = false}>24h</button>
    </div>
  </div>
  <div class="demo">
    <pre><code><span>function</span> update()
  desktopWidget.render(ui.label({'{'}
    text = os.date(<span class="format">"{hour12 ? '%I:%M %p' : '%H:%M'}"</span>),
    fontSize = 40
  {'}'}))
<span>end</span></code></pre>
    <div class="clock">
      <time datetime={now.toTimeString().slice(0, 5)}>{time}</time>
    </div>
  </div>
</div>

<style>
  .preview { container-type: inline-size; border: 1px solid var(--line); border-radius: var(--radius-panel); background: var(--visual-background); overflow: hidden; }
  .toolbar, .filename, .formats { display: flex; align-items: center; }
  .toolbar { justify-content: space-between; padding: .8rem 1.5rem; border-bottom: 1px solid var(--line); }
  .filename { gap: .55rem; font-size: .875rem; font-weight: 550; color: var(--visual-heading); }
  .filename :global(svg), code span { color: var(--accent-text); }
  .formats { padding: .15rem; background: var(--diagram-background); border-radius: var(--radius-control); }
  button { color: var(--muted); font-size: .75rem; font-weight: 550; padding: .4rem .8rem; border-radius: .25rem; }
  button:hover { color: var(--text); }
  button[aria-pressed='true'] { background: var(--diagram-window); color: var(--text); }
  button:focus-visible { outline-offset: 1px; }
  .demo { display: grid; grid-template-columns: 1.4fr 1fr; }
  pre { margin: 0; padding: 1.5rem; font-size: min(2.45cqi, .875rem); line-height: 1.6; white-space: pre-wrap; }
  code .format { color: var(--supporting-text); }
  .clock {
    display: grid;
    place-content: center;
    text-align: center;
    font-weight: 550;
    --shade: color-mix(in srgb, var(--background) 54%, transparent);
    background: radial-gradient(ellipse, var(--shade) 40%, transparent), var(--surface) var(--wallpaper) center / cover;
  }
  :global(html[data-theme='light']) .clock { --shade: transparent; }
  time { font-size: clamp(2rem, 7cqi, 2.5rem); font-variant-numeric: tabular-nums; letter-spacing: -.05em; }
  @container (max-width: 36rem) {
    .toolbar { padding: .75rem 1rem; }
    pre { padding: 1rem; }
  }
  @container (max-width: 30rem) {
    .demo { grid-template-columns: 1fr; }
    pre { padding-inline: min(4.5cqi, 1rem); font-size: clamp(.75rem, 4.2cqi, .875rem); }
    .clock { min-height: 7.5rem; }
  }
</style>
