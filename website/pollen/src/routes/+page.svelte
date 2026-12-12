<script lang="ts">
  import PollenLogo from '../lib/PollenLogo.svelte';
  import Icon from '../lib/Icon.svelte';
  import palette from '#lib/data/pollen-palette.json';

  const modes = ['dark', 'light'] as const;
  const projectUrl = 'https://github.com/noctalia-dev';
  const components = [
    { name: 'Shell', description: 'Panels, application launcher, notifications, quick settings, and desktop widgets.', icon: 'shell' },
    { name: 'Compositor', description: 'Native Wayland window management, flexible layouts, and workspaces for each display.', icon: 'windows' },
    { name: 'Files', description: 'Tabs, split views, file previews, and an integrated file picker.', icon: 'folder' },
    { name: 'Settings', description: 'Displays, input, appearance, and system preferences in a single place.', icon: 'settings' },
    { name: 'Login and lock screen', description: 'Session selection, authentication, and screen locking.', icon: 'lock' },
    { name: 'Desktop integration', description: 'Screen sharing, screenshots, networking, sound, and Bluetooth.', icon: 'globe' }
  ] as const;

  const layouts = [
    { name: 'Tiled', areas: ['1 / 1 / 3 / 2', '1 / 2 / 2 / 3', '2 / 2 / 3 / 3'] },
    { name: 'Stacked', areas: ['1 / 1 / 3 / 3'] },
    { name: 'Scrolling', areas: ['1 / 1 / 3 / 2', '1 / 2 / 3 / 3', '1 / 3 / 3 / 4'] }
  ];
</script>

<svelte:head>
  <title>Pollen | Desktop environment for Linux</title>
  <meta name="description" content="Pollen is an open source desktop environment for Linux, built around Wayland." />
  <meta property="og:title" content="Pollen | Desktop environment for Linux" />
  <meta property="og:description" content="An open source Linux desktop with an integrated shell, compositor, file manager, and settings." />
  <meta property="og:type" content="website" />
  <meta property="og:site_name" content="Pollen" />
</svelte:head>

<main id="main">
  <section class="hero container" aria-labelledby="hero-title">
    <div class="hero-copy">
      <h1 id="hero-title">A Wayland desktop for Linux</h1>
      <p class="hero-description">Pollen is an open source desktop environment with an integrated compositor, shell, file manager, and settings application.</p>
      <div class="hero-actions">
        <a class="button button-primary" href="#desktop">Desktop features</a>
        <a class="source-link" href={projectUrl} target="_blank" rel="noreferrer"><Icon name="github" size={19} /> Source code</a>
      </div>
    </div>

    <div class="mark-field">
      <div class="hero-mark"><PollenLogo animated label="Pollen" /></div>
    </div>
  </section>

  <section class="desktop-section" id="desktop" aria-labelledby="desktop-title">
    <div class="container">
      <div class="section-heading">
        <h2 id="desktop-title">Desktop components</h2>
        <p>Pollen includes the core components of a desktop session, with shared themes and system settings.</p>
      </div>
      <div class="components">
        {#each components as component (component.name)}
          <article class="component">
            <span class="component-icon"><Icon name={component.icon} size={27} /></span>
            <h3>{component.name}</h3>
            <p>{component.description}</p>
          </article>
        {/each}
      </div>
    </div>
  </section>

  <section class="custom-section container" id="customization" aria-labelledby="custom-title">
    <div class="custom-copy">
      <h2 id="custom-title">Customization</h2>
      <p>Choose between window layouts, customize panels and themes, and configure your desktop through the settings application or directly in TOML files.</p>
      {#each modes as mode (mode)}
        {@const colors = palette[mode]}
        {@const swatches = { Primary: colors.primary, Tertiary: colors.tertiary, Hover: colors.hover, Secondary: colors.secondary, Surface: colors.surface, Text: colors.on_surface }}
        {@const name = mode === 'dark' ? 'Pollen Dark' : 'Pollen Light'}
        <figure class="palette" class:light={mode === 'light'}>
          <figcaption>{name}</figcaption>
          <div class="dots">
            {#each Object.entries(swatches) as [label, hex] (label)}
              {@const description = `${label} ${hex.toUpperCase()}`}
              <span role="img" aria-label={description} title={description} style:background={hex}></span>
            {/each}
          </div>
          <div class="palette-files">
            {#each ['Base16', 'Base24'] as format (format)}
              <a href="/palettes/{format.toLowerCase()}/pollen-{mode}.yaml" download="pollen-{mode}.yaml"
                aria-label="Download {name} for {format}">{format}</a>
            {/each}
          </div>
        </figure>
      {/each}
    </div>
    <div class="custom-visuals">
      <div class="layout-visual">
        <h3>Window layouts</h3>
        <div class="layouts">
          {#each layouts as layout (layout.name)}
            <div class="layout">
              <div class="layout-diagram" class:scrolling={layout.name === 'Scrolling'} class:stacked={layout.name === 'Stacked'} aria-hidden="true">
                {#each layout.areas as area, index}
                  <div class:focused={index === 0} style:grid-area={area}></div>
                {/each}
              </div>
              <span>{layout.name}</span>
            </div>
          {/each}
        </div>
      </div>
    </div>
  </section>

  <section class="open-section" id="project" aria-labelledby="project-title">
    <div class="container open-content">
      <div class="open-mark" aria-hidden="true"><PollenLogo /></div>
      <div class="open-copy">
        <h2 id="project-title">Open source</h2>
        <p>Pollen uses standard Linux system services and open desktop protocols. The source code and development discussions are available on GitHub.</p>
        <a class="button open-button" href={projectUrl} target="_blank" rel="noreferrer"><Icon name="github" size={19} /> View on GitHub</a>
      </div>
    </div>
  </section>
</main>

<style>
  .source-link:hover { color: var(--accent-text); }

  .hero { display: grid; grid-template-columns: 1.15fr 1fr; gap: 3rem 4rem; align-items: center; padding-block: 5.5rem 3rem; }
  .hero-copy { padding-bottom: 1.5rem; }
  h1 { text-wrap: balance; font-size: clamp(3rem, 5.15vw, 4.75rem); font-weight: 600; line-height: 1.075; letter-spacing: -.065em; }
  .hero-description { max-width: 30rem; margin-top: 1.75rem; color: var(--muted); font-size: 1.0625rem; line-height: 1.8; }
  .hero-actions { display: flex; align-items: center; flex-wrap: wrap; gap: 1.65rem; margin-top: 2rem; }
  .source-link { display: inline-flex; align-items: center; gap: .6rem; color: var(--link-text); font-size: .875rem; font-weight: 500; transition: color 160ms; }
  .mark-field { position: relative; display: grid; place-items: center; width: 100%; max-width: 31rem; aspect-ratio: 1; justify-self: end; isolation: isolate; }
  .hero-mark { width: 86%; --logo-frame: var(--hero-frame); }

  .desktop-section { padding-block: 5rem; background: var(--section-background); border-block: 1px solid var(--section-line); }
  .section-heading { display: grid; grid-template-columns: 1fr 1fr; gap: 3rem; align-items: end; margin-bottom: 3.5rem; }
  h2 { font-size: clamp(2.2rem, 3.7vw, 3.2rem); font-weight: 550; letter-spacing: -.055em; line-height: 1.12; }
  .section-heading p, .custom-copy p, .open-copy p { color: var(--muted); font-size: 1rem; line-height: 1.8; }
  .section-heading p { max-width: 32rem; }
  .components { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); gap: 1px; border: 1px solid var(--grid-line); border-radius: var(--radius-panel); overflow: hidden; background: var(--grid-line); }
  .component { min-height: 13.5rem; padding: 1.8rem; background: var(--section-background); }
  .component-icon { display: inline-grid; place-items: center; width: 2.8rem; height: 2.8rem; border: 1px solid var(--icon-border); color: var(--accent-text); margin-bottom: 1.35rem; border-radius: var(--radius-control); }
  .component h3 { font-size: 1.1rem; font-weight: 600; letter-spacing: -.02em; }
  .component p { margin-top: .6rem; color: var(--muted); font-size: .9375rem; line-height: 1.7; }

  .custom-section { display: grid; grid-template-columns: .9fr 1.1fr; gap: 4.5rem; align-items: center; padding-block: 6.5rem; }
  .custom-copy p { margin-top: 1.35rem; max-width: 30rem; }
  .palette { display: flex; flex-wrap: wrap; align-items: center; gap: .55rem .85rem; margin: 1.3rem 0 0; font-size: .8rem; }
  .palette.light, :global(html[data-theme='light']) .palette { display: none; }
  :global(html[data-theme='light']) .palette.light { display: flex; }
  .palette figcaption { font-weight: 550; }
  .dots, .palette-files { display: flex; align-items: center; gap: .35rem; }
  .dots span { width: .95rem; height: .95rem; border-radius: 50%; box-shadow: inset 0 0 0 1px color-mix(in srgb, var(--text) 18%, transparent); }
  .palette-files { gap: .65rem; }
  .palette-files a { color: var(--muted); text-decoration: underline; text-underline-offset: .2em; }
  .palette-files a:hover { color: var(--accent-text); }
  .custom-visuals { border: 1px solid var(--line); background: var(--visual-background); border-radius: var(--radius-panel); overflow: hidden; }
  .layout-visual { padding: 1.65rem; }
  .custom-visuals h3 { font-size: .875rem; font-weight: 550; color: var(--visual-heading); }
  .layouts { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); gap: .85rem; margin-top: 1.4rem; }
  .layout { min-width: 0; display: flex; flex-direction: column; gap: .7rem; text-align: center; font-size: .75rem; color: var(--muted); }
  .layout-diagram { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); grid-template-rows: repeat(2, 1fr); gap: .28rem; aspect-ratio: 1.4; background: var(--diagram-background); border: 1px solid var(--diagram-border); padding: .32rem; border-radius: .32rem; overflow: hidden; }
  .layout-diagram > div { border: 1px solid var(--diagram-window-border); background: var(--diagram-window); border-radius: .15rem; }
  .layout-diagram > div.focused { border-color: var(--diagram-focus-border); background: var(--diagram-focus); }
  .layout-diagram.stacked { position: relative; padding: .65rem .85rem .35rem .35rem; }
  .layout-diagram.stacked::before { content: ''; position: absolute; inset: .3rem .35rem .65rem .85rem; background: var(--diagram-window); border: 1px solid var(--diagram-window-border); border-radius: .15rem; }
  .layout-diagram.stacked > div { z-index: 1; }
  .layout-diagram.scrolling { grid-template-columns: repeat(3, 43%); }

  .open-section { background: var(--project-background); color: var(--project-text); overflow: hidden; border-block: 1px solid var(--section-line); }
  .open-content { min-height: 20rem; display: grid; grid-template-columns: 1fr 1.05fr; align-items: center; gap: 4rem; position: relative; padding-block: 3.5rem; }
  .open-mark { width: 19rem; max-width: 100%; justify-self: center; --logo-frame: var(--project-logo-frame); --logo-petals: var(--project-logo-petals); }
  .open-copy h2 { color: var(--project-text); }
  .open-copy p { color: var(--project-muted); margin-top: 1.1rem; max-width: 32rem; }
  .open-button { margin-top: 1.75rem; color: var(--project-button-text); background: var(--project-button-background); }
  .open-button:hover { background: var(--project-button-hover); }


  @media (max-width: 960px) {
    .hero { gap: 3rem 2rem; padding-top: 3.5rem; }
    .component { padding: 1.4rem; }
    .custom-section { gap: 2.5rem; }
    .custom-visuals .layout-visual { padding: 1.25rem; }
  }
  @media (max-width: 720px) {
    .hero { gap: 2rem; grid-template-columns: 1.25fr .75fr; }
    h1 { font-size: clamp(2.65rem, 5.8vw, 3.5rem); }
    .hero-description { font-size: 1rem; }
    .section-heading { grid-template-columns: 1fr; gap: 1.2rem; margin-bottom: 2rem; }
    .components { grid-template-columns: repeat(2, minmax(0, 1fr)); }
    .component { min-height: 12.5rem; }
    .custom-section { grid-template-columns: 1fr; padding-block: 4rem; gap: 2rem; }
    .open-content { gap: 2rem; }
  }
  @media (max-width: 520px) {
    .hero { display: flex; flex-direction: column; align-items: stretch; gap: 1.5rem; padding-top: 2rem; }
    .mark-field { order: -1; align-self: center; width: min(65%, 15rem); }
    .hero-copy { padding-bottom: 0; }
    h1 { font-size: clamp(2.9rem, 9vw, 3.7rem); }
    .hero-description { margin-top: 1.05rem; }
    .hero-actions { margin-top: 1.5rem; gap: 1rem; }
    .desktop-section { padding-block: 3rem; }
    .components { grid-template-columns: 1fr; }
    .component { min-height: auto; padding: 1.3rem; display: grid; column-gap: 1rem; grid-template-columns: 2.8rem 1fr; }
    .component-icon { grid-row: span 2; margin-bottom: 0; }
    .component p { margin-top: .4rem; }
    .custom-section { padding-block: 3.5rem; }
    .custom-visuals .layout-visual { padding: 1rem; }
    .layouts { gap: .5rem; }
    .open-content { grid-template-columns: 1fr; gap: 1.5rem; padding-block: 3rem; }
    .open-mark { width: 8rem; justify-self: start; }
  }
</style>
