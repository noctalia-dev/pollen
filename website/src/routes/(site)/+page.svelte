<script lang="ts">
  import IconChevronRight from '@tabler/icons-svelte-runes/icons/chevron-right';
  import PollenLogo from '#lib/PollenLogo.svelte';
  import PluginPreview from '#lib/PluginPreview.svelte';
  import Icon from '#lib/Icon.svelte';
  import { discordUrl, githubUrl, pollenRepositoryUrl, redditUrl } from '#lib/links.js';

  const modes = ['dark', 'light'] as const;
  const components = [
    { name: 'Panels', description: 'Arrange your bars, dock and launcher.', icon: 'shell', guide: 'bar' },
    { name: 'Windows and workspaces', description: 'Stack, tile or scroll through windows.', icon: 'windows', guide: 'layouts' },
    { name: 'Files', description: 'Browse files in tabs or split views.', icon: 'folder', guide: 'files' },
    { name: 'Settings', description: 'Find a setting or undo a change.', icon: 'settings', guide: 'settings' },
    { name: 'Login and lock screen', description: 'Choose a session or lock your screen.', icon: 'lock', guide: 'session' },
    { name: 'Control Center', description: 'Adjust sound, networks and Bluetooth.', icon: 'adjustments', guide: 'controls' }
  ] as const;

  // Mirror the window arrangements and focused tile in Settings' layout picker.
  const layouts = [
    { name: 'Stacking', areas: ['1 / 3 / 5 / 7', '3 / 1 / 7 / 5', '2 / 2 / 6 / 6'], focus: 2 },
    { name: 'Scrolling', areas: ['1 / 1', '1 / 2', '1 / 3'], focus: 1 },
    { name: 'Dwindle', areas: ['1 / 1 / 3 / 3', '1 / 3 / 2 / 5', '2 / 3', '2 / 4'], focus: 3 },
    { name: 'Master', areas: ['1 / 1 / 3 / 2', '1 / 2', '2 / 2'], focus: 0 }
  ];
</script>

<svelte:head>
  <title>Pollen | Desktop environment for Linux</title>
  <meta name="description" content="Explore Pollen, a Wayland desktop for Linux in early development." />
  <meta property="og:title" content="Pollen | Desktop environment for Linux" />
  <meta property="og:description" content="Take a tour of Pollen, a Wayland desktop for Linux, and explore the desktop guides." />
  <meta property="og:type" content="website" />
  <meta property="og:site_name" content="Pollen" />
</svelte:head>

<main id="main">
  <section class="hero container" aria-labelledby="hero-title">
    <div class="hero-copy">
      <h1 id="hero-title">A Wayland desktop for Linux</h1>
      <p class="hero-description">Pollen brings window management, panels, a file manager and settings together in one desktop environment.</p>
      <div class="early-access">
        {#if pollenRepositoryUrl}
          <h2>Early access</h2>
          <p>Pollen is under active development. Features may change and you may encounter bugs. We recommend trying it in a virtual machine before using it as your daily desktop.</p>
        {:else}
          <h2>Coming soon</h2>
          <p>You can’t download Pollen just yet. Until then, take the tour to see how it works, and follow along on <a href={discordUrl} target="_blank" rel="noreferrer">Discord</a> or <a href={redditUrl} target="_blank" rel="noreferrer">Reddit</a> to hear when it’s out.</p>
        {/if}
      </div>
      <div class="hero-actions">
        <a class="action button button-primary" href="/docs/tour/">Take a tour<IconChevronRight size={16} aria-hidden="true" /></a>
        {#if pollenRepositoryUrl}
          <a class="action button button-secondary" href={pollenRepositoryUrl} target="_blank" rel="noreferrer"><Icon name="github" size={18} /> Source code</a>
        {/if}
      </div>
    </div>
    <div class="desktop-preview" role="img" aria-label="Pollen’s default Control Center with the clock, weather and music on the left and wireless, audio and brightness controls on the right"></div>
  </section>

  <section class="desktop-section container" id="desktop" aria-labelledby="desktop-title">
    <h2 id="desktop-title">Components</h2>
    <div class="components">
      {#each components as component (component.name)}
        <a class="action tile" href="/docs/{component.guide}/">
          <span class="tile-icon"><Icon name={component.icon} size={21} /></span>
          <span class="tile-title">{component.name}</span>
          <span class="tile-description">{component.description}</span>
          <IconChevronRight size={16} aria-hidden="true" />
        </a>
      {/each}
    </div>
  </section>

  <section class="feature-section container" id="customization" aria-labelledby="custom-title">
    <div class="feature-copy">
      <h2 id="custom-title">Customization</h2>
      <p>Choose from built-in and community <strong>palettes</strong> or create your own. Pollen can also match your panels, launcher, and apps to your wallpaper.</p>
      {#each modes as mode (mode)}
        {@const swatches = { Primary: 'primary', Secondary: 'secondary', Tertiary: 'tertiary', Surface: 'surface', 'On surface': 'on-surface', Error: 'error' }}
        {@const name = mode === 'dark' ? 'Pollen Dark' : 'Pollen Light'}
        <figure class="palette" class:light={mode === 'light'}>
          <figcaption>{name}</figcaption>
          <div class="dots">
            {#each Object.entries(swatches) as [label, token] (label)}
              <span role="img" aria-label={label} title={label} style:background="var(--pollen-{mode}-{token})"></span>
            {/each}
          </div>
        </figure>
      {/each}
    </div>
    <div class="feature-visual">
      <h3>Window layouts</h3>
      <div class="layouts">
        {#each layouts as layout (layout.name)}
          <div class="layout">
            <div class="layout-diagram" data-layout={layout.name} aria-hidden="true">
              {#each layout.areas as area, index}
                <div class:focused={index === layout.focus} style:grid-area={area}></div>
              {/each}
            </div>
            <span>{layout.name}</span>
          </div>
        {/each}
      </div>
    </div>
  </section>

  <section class="feature-section container" id="plugins" aria-labelledby="plugins-title">
    <div class="feature-copy">
      <h2 id="plugins-title">Plugins</h2>
      <p>Extend Pollen with plugins, or write your own in Luau.</p>
    </div>
    <PluginPreview />
  </section>

  <section class="open-section" id="project" aria-labelledby="project-title">
    <div class="container open-content">
      <div class="open-mark" aria-hidden="true"><PollenLogo animated /></div>
      <div class="open-copy">
        <h2 id="project-title">The Pollen project</h2>
        <p>The noctalia-dev team builds Pollen, the Umbriel compositor and the Luciole file manager.</p>
        <a class="action button button-primary open-button" href={githubUrl} target="_blank" rel="noreferrer"><Icon name="github" size={19} /> Meet the team on GitHub</a>
      </div>
    </div>
  </section>
</main>

<style>
  .hero {
    display: grid;
    grid-template-columns: minmax(0, .8fr) minmax(0, 1.2fr);
    gap: clamp(2rem, 4vw, 4rem);
    align-items: center;
    padding-block: clamp(2rem, 4vw, 3.5rem);
  }
  .hero h1 { font-size: clamp(2.125rem, 3.7vw, 3.25rem); }
  .hero-description { max-width: 26rem; margin-top: 1rem; color: var(--muted); font-size: 1.0625rem; line-height: 1.6; }
  .early-access { max-width: 28rem; margin-top: 1.25rem; padding-left: 1rem; border-left: 2px solid var(--icon-border); }
  .early-access h2 { color: var(--accent); font-size: .9375rem; letter-spacing: normal; }
  .early-access p { margin-top: .375rem; color: var(--muted); line-height: 1.55; text-wrap: pretty; }
  .early-access a { color: var(--accent); text-decoration: underline; text-underline-offset: .2em; }
  .hero-actions { display: flex; align-items: center; flex-wrap: wrap; gap: .75rem; margin-top: 1.5rem; }
  .desktop-preview {
    aspect-ratio: 16 / 9;
    background: var(--surface) url('/images/control-center-dark.webp') center / cover;
    border-radius: var(--radius-panel);
    box-shadow: 0 .5rem 1.5rem var(--floating-shadow);
  }
  :global(html[data-theme='light']) .desktop-preview { background-image: url('/images/control-center-light.webp'); }

  .desktop-section { padding-bottom: 2rem; }
  .components { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); gap: .625rem; margin-top: 1rem; }
  .feature-copy p, .open-copy p { margin-top: .75rem; color: var(--muted); line-height: 1.6; }
  .feature-section { display: grid; grid-template-columns: .9fr 1.1fr; gap: 4rem; align-items: center; padding-block: 2.5rem; border-top: 1px solid var(--line); }
  .feature-copy p { max-width: 30rem; text-wrap: pretty; }
  .feature-section strong { color: var(--text); font-weight: 600; }
  .feature-visual { container-type: inline-size; padding: 1.25rem; border: 1px solid var(--line); background: var(--surface); border-radius: var(--radius-card); }
  .feature-visual h3 { font-size: .875rem; font-weight: 600; color: var(--text); }
  .palette { display: flex; flex-wrap: wrap; align-items: center; gap: .55rem .85rem; margin: 1.3rem 0 0; font-size: .8rem; }
  .palette.light, :global(html[data-theme='light']) .palette { display: none; }
  :global(html[data-theme='light']) .palette.light { display: flex; }
  .palette figcaption { font-weight: 600; }
  .dots { display: flex; align-items: center; gap: .35rem; }
  .dots span { width: .95rem; height: .95rem; border-radius: 50%; box-shadow: inset 0 0 0 1px color-mix(in srgb, var(--text) 18%, transparent); }
  .layouts { display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); gap: .75rem; margin-top: 1rem; }
  .layout { min-width: 0; display: flex; flex-direction: column; gap: .7rem; text-align: center; font-size: .75rem; color: var(--muted); }
  .layout-diagram { display: grid; gap: .25rem; aspect-ratio: 1.4; background: var(--background); border: 1px solid var(--pollen-outline-variant); padding: .375rem; border-radius: var(--radius-control); overflow: hidden; }
  .layout-diagram > div { border: 1px solid var(--pollen-outline-variant); background: var(--diagram-window); border-radius: var(--radius-small); }
  .layout-diagram > .focused { border-color: var(--accent); background: var(--diagram-focus); }
  [data-layout="Stacking"] { grid-template: repeat(6, 1fr) / repeat(6, 1fr); gap: 0; }
  [data-layout="Stacking"] > div { box-shadow: 0 .15rem .4rem var(--floating-shadow); }
  [data-layout="Scrolling"] { grid-template-columns: repeat(3, 40%); }
  [data-layout="Dwindle"] { grid-template: repeat(2, 1fr) / repeat(4, 1fr); }
  [data-layout="Master"] { grid-template: repeat(2, 1fr) / 55fr 45fr; }
  @container (max-width: 26rem) {
    .layouts { grid-template-columns: repeat(2, minmax(0, 1fr)); }
  }

  .open-section { background: var(--surface); border-block: 1px solid var(--line); }
  .open-content { display: grid; grid-template-columns: 1fr 1.05fr; align-items: center; gap: 4rem; padding-block: 3rem; }
  .open-mark { width: 10rem; max-width: 100%; justify-self: center; --logo-frame: var(--hero-frame); }
  .open-copy p { margin-top: 1rem; max-width: 32rem; }
  .open-button { margin-top: 1.5rem; }

  @media (max-width: 62rem) {
    .hero { grid-template-columns: 1fr 1.25fr; }
    .hero-description { font-size: 1rem; }
    .hero-actions { gap: .5rem; }
    .components { grid-template-columns: repeat(2, minmax(0, 1fr)); }
    .feature-section, .open-content { gap: 2rem; }
  }
  @media (max-width: 48rem) {
    .hero, .feature-section { grid-template-columns: 1fr; gap: 1.5rem; }
    .hero-description, .early-access { max-width: 34rem; }
    .hero-actions { margin-top: 1rem; }
    .open-content { grid-template-columns: 1fr 2fr; }
  }
  @media (max-width: 38rem) {
    .components { grid-template-columns: 1fr; }
    .feature-section { padding-block: 2rem; }
    .feature-visual { padding: .875rem; }
    .layouts { gap: .5rem; }
    .open-content { grid-template-columns: 1fr; gap: 1.25rem; padding-block: 2rem; }
    .open-mark { width: 5rem; justify-self: start; }
  }
</style>
