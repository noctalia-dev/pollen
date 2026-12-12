<script lang="ts">
  import IconArrowRight from '@tabler/icons-svelte-runes/icons/arrow-right';
  import IconArrowUpRight from '@tabler/icons-svelte-runes/icons/arrow-up-right';
  import IconBrandGithub from '@tabler/icons-svelte-runes/icons/brand-github';
  import { githubUrl, pollen } from '../../../shared/links';
  import { projects } from '../lib/projects';
</script>

<svelte:head>
  <title>Noctalia Projects</title>
  <meta name="description" content="Pollen is our open source desktop environment for Linux. Find Noctalia Shell, the Umbriel compositor and the Luciole file manager." />
  <link rel="canonical" href="https://noctalia.dev/" />
  <meta property="og:type" content="website" />
  <meta property="og:site_name" content="Noctalia Projects" />
  <meta property="og:title" content="Noctalia Projects" />
  <meta property="og:description" content="Pollen, Noctalia Shell, Umbriel and Luciole. Open source software for the Linux desktop." />
  <meta property="og:url" content="https://noctalia.dev/" />
  <meta property="og:image" content="https://noctalia.dev/images/social-preview.webp" />
  <meta property="og:image:width" content="1200" />
  <meta property="og:image:height" content="630" />
  <meta property="og:image:alt" content="Pollen desktop environment for Linux, with its orange flower logo on a sculpted charcoal wallpaper." />
  <meta name="twitter:card" content="summary_large_image" />
  <meta name="twitter:image" content="https://noctalia.dev/images/social-preview.webp" />
</svelte:head>

<a class="skip-link" href="#main">Skip to content</a>

<header class="site-header container">
  <a href="/" class="brand" aria-label="Noctalia home">
    <img src="/favicon.svg" alt="" width="34" height="34" />
    <span>Noctalia</span>
  </a>
  <nav aria-label="Main navigation">
    <a class="nav-project" href={pollen.url}>Pollen</a>
    <a class="nav-project" href="#projects">Our projects</a>
    <a class="github-link" href={githubUrl} aria-label="Noctalia on GitHub">
      <IconBrandGithub size={21} stroke={1.7} aria-hidden="true" />
      <span>GitHub</span>
      <IconArrowUpRight size={14} stroke={1.7} aria-hidden="true" />
    </a>
  </nav>
</header>

<main id="main" class="container">
  <section class="hero" aria-labelledby="pollen-title">
    <div class="hero-copy">
      <h1 id="pollen-title">Pollen<span aria-hidden="true">.</span></h1>
      <p class="hero-tagline">Desktop environment for Linux</p>
      <p class="hero-description">Pollen brings our projects together in an open source desktop built for Wayland.</p>
      <div class="hero-action">
        <a class="primary-button" href={pollen.url}>
          Visit Pollen
          <IconArrowRight size={20} stroke={1.9} aria-hidden="true" />
        </a>
        <span class="hero-domain">{pollen.domain}</span>
      </div>
    </div>
    <a href={pollen.url} aria-label="Visit Pollen desktop environment" class="hero-visual">
      <picture>
        <source media="(max-width: 650px)" srcset="/images/pollen-artwork-small.webp" />
        <img src="/images/pollen-artwork.webp" alt="The orange Pollen logo framed by softly curved graphite and amber shapes." width="1200" height="900" fetchpriority="high" />
      </picture>
      <span class="artwork-caption" aria-hidden="true"><span class="caption-line"></span> Pollen / Desktop environment</span>
      <span class="visual-arrow" aria-hidden="true"><IconArrowUpRight size={20} stroke={1.65} /></span>
    </a>
  </section>

  <section class="projects-section" id="projects" aria-labelledby="projects-title">
    <div class="section-heading">
      <h2 id="projects-title">The projects behind Pollen</h2>
      <p>We develop these projects together, with shared themes and system settings.</p>
    </div>
    <div class="project-grid">
      {#each projects as project (project.id)}
        <a class="project-card {project.id}" href={project.url}>
          <div class="project-top">
            <span class="project-mark" aria-hidden="true">
              <img src={project.logo} alt="" width="44" height="44" />
            </span>
            <span class="project-arrow"><IconArrowUpRight size={21} stroke={1.6} aria-hidden="true" /></span>
          </div>
          <div class="project-title">
            <h3>{project.name}</h3>
            <p>{project.role}</p>
          </div>
          <p class="project-description">{project.description}</p>
          <span class="project-domain">{project.domain}<IconArrowRight size={15} stroke={1.7} aria-hidden="true" /></span>
        </a>
      {/each}
    </div>
  </section>
</main>

<footer class="site-footer container">
  <div class="footer-identity">
    <img src="/favicon.svg" width="25" height="25" alt="" />
    <span>Open source software for Linux.</span>
  </div>
  <a href={githubUrl} class="footer-link"><IconBrandGithub size={18} stroke={1.7} aria-hidden="true" /> Source code <IconArrowUpRight size={13} stroke={1.7} aria-hidden="true" /></a>
</footer>

<style>
  .site-header { min-height: 6rem; display: flex; align-items: center; justify-content: space-between; gap: 1.5rem; }
  .brand { display: inline-flex; align-items: center; gap: .7rem; font-size: 1.23rem; letter-spacing: -.045em; font-weight: 650; white-space: nowrap; }
  nav { display: flex; align-items: center; gap: 2rem; color: var(--muted); font-size: .875rem; font-weight: 500; }
  nav a { transition: color 180ms; }
  nav a:hover { color: var(--text); }
  .github-link { display: flex; align-items: center; gap: .55rem; padding: .6rem .8rem; border: 1px solid var(--line); border-radius: .45rem; transition: color 180ms, background 180ms, border-color 180ms; }
  .github-link:hover { border-color: #62594e; background: #26231f; }

  .hero {
    display: grid;
    grid-template-columns: 1fr 1.08fr;
    min-height: 29rem;
    border: 1px solid #44382a;
    border-radius: 1rem;
    overflow: hidden;
    background: radial-gradient(ellipse at 80% 10%, #302820 0%, #201d19 45%, #1a1917 85%);
    box-shadow: 0 1.5rem 4rem #08070635;
  }
  .hero-copy {
    z-index: 1;
    display: flex;
    flex-direction: column;
    align-items: flex-start;
    justify-content: center;
    padding: clamp(2rem, 4vw, 4rem);
  }
  h1 { font-size: clamp(4.7rem, 7.6vw, 7.2rem); font-weight: 630; line-height: .98; letter-spacing: -.085em; margin: 0 0 .8rem; }
  h1 span { color: var(--accent); }
  .hero-tagline { font-size: clamp(1.3rem, 2.2vw, 1.8rem); line-height: 1.2; letter-spacing: -.044em; font-weight: 500; }
  .hero-description { color: #c1b9ae; max-width: 26rem; font-size: 1rem; line-height: 1.75; margin-top: 1.15rem; }
  .hero-action { display: flex; flex-wrap: wrap; align-items: center; gap: 1.1rem; margin-top: 1.75rem; }
  .primary-button { display: inline-flex; justify-content: center; align-items: center; gap: 1.4rem; min-height: 3.15rem; padding: .8rem 1.2rem; border-radius: .45rem; color: #24190a; background: var(--accent); font-size: .9rem; font-weight: 650; transition: background 180ms, transform 180ms, box-shadow 180ms; }
  .primary-button:hover { background: #ffb333; box-shadow: 0 0 1.3rem #fd990025; transform: translateY(-2px); }
  .hero-domain { color: #b0a79b; font-size: .8rem; font-weight: 450; white-space: nowrap; }

  .hero-visual { display: block; position: relative; min-height: 100%; isolation: isolate; overflow: hidden; background: #211e1b; }
  .hero-visual picture { position: absolute; inset: 0; display: block; }
  .hero-visual img { width: 100%; height: 100%; object-fit: cover; transition: transform 650ms cubic-bezier(.2,.7,.2,1); }
  .hero-visual:hover img { transform: scale(1.035); }
  .hero-visual::after { content: ''; position: absolute; z-index: 0; inset: 0; pointer-events: none; background: linear-gradient(90deg, #1f1d1966, transparent 18%), linear-gradient(0deg, #13121080, transparent 22%); }
  .hero-visual:focus-visible { outline-offset: -5px; z-index: 2; }
  .artwork-caption { position: absolute; bottom: 1.3rem; left: 1.55rem; z-index: 1; display: flex; align-items: center; gap: .65rem; color: #d6cbbc; font-size: .66rem; text-transform: uppercase; font-weight: 500; letter-spacing: .105em; }
  .caption-line { width: 1.5rem; height: 1px; background: var(--accent-soft); }
  .visual-arrow { position: absolute; top: 1.25rem; right: 1.25rem; border: 1px solid #ffffff27; border-radius: 50%; background: #18161488; color: #e5dace; width: 2.5rem; height: 2.5rem; display: grid; place-items: center; z-index: 1; transition: background 180ms, color 180ms, border 180ms; }
  .hero-visual:hover .visual-arrow { background: var(--accent); border-color: var(--accent); color: #24190a; }

  .projects-section { margin-top: 2.75rem; scroll-margin-top: 2rem; }
  .section-heading { display: flex; justify-content: space-between; align-items: flex-end; gap: 2rem; margin-bottom: 1.5rem; }
  .section-heading h2 { font-size: clamp(1.5rem, 3vw, 2.25rem); font-weight: 580; letter-spacing: -.055em; line-height: 1.16; }
  .section-heading p { max-width: 23rem; color: var(--muted); font-size: .9rem; line-height: 1.6; }
  .project-grid { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); gap: 1rem; }
  .project-card {
    display: flex;
    flex-direction: column;
    align-items: flex-start;
    padding: 1.5rem;
    border: 1px solid var(--line);
    border-radius: .8rem;
    background: linear-gradient(145deg, #23211e, #1b1a18 62%);
    transition: transform 220ms, border 220ms, background 220ms, box-shadow 220ms;
    --project-accent: #c5c2ff;
  }
  .project-card.compositor { --project-accent: #a9d9c5; }
  .project-card.fm { --project-accent: #c9c9ad; }
  .project-card:hover { transform: translateY(-3px); border-color: color-mix(in srgb, var(--project-accent) 48%, var(--line)); background: linear-gradient(145deg, color-mix(in srgb, var(--project-accent) 6%, #23211e), #1b1a18 62%); box-shadow: 0 .55rem 1.3rem #09080740; }
  .project-top { display: flex; width: 100%; justify-content: space-between; align-items: flex-start; margin-bottom: 1.35rem; }
  .project-mark { display: grid; place-items: center; width: 3.4rem; height: 3.4rem; border-radius: .65rem; background: color-mix(in srgb, var(--project-accent) 7%, #1a1917); border: 1px solid color-mix(in srgb, var(--project-accent) 17%, #302c27); color: var(--project-accent); }
  .project-mark img { object-fit: contain; }
  .project-card.shell .project-mark img { width: 36px; height: 36px; }
  .project-arrow { color: var(--subtle); transition: transform 180ms, color 180ms; }
  .project-card:hover .project-arrow { color: var(--project-accent); transform: translate(2px, -2px); }
  .project-title h3 { font-size: 1.45rem; font-weight: 620; letter-spacing: -.045em; }
  .project-title p { color: var(--project-accent); font-size: .79rem; margin-top: .35rem; font-weight: 500; }
  .project-description { flex: 1; color: var(--muted); font-size: .875rem; line-height: 1.7; margin-top: .9rem; margin-bottom: 1.35rem; }
  .project-domain { display: flex; width: 100%; justify-content: space-between; align-items: center; gap: .35rem; border-top: 1px solid var(--line); padding-top: 1rem; font-size: .78rem; color: #d8d1c7; font-weight: 500; }
  .project-card:hover .project-domain { color: var(--project-accent); }

  .site-footer { display: flex; flex-wrap: wrap; justify-content: space-between; align-items: center; gap: 1rem 2rem; padding-block: 1.65rem 2.05rem; margin-top: 2.65rem; border-top: 1px solid var(--line); font-size: .8rem; color: var(--subtle); }
  .footer-identity { display: flex; align-items: center; gap: .7rem; }
  .footer-link { display: inline-flex; align-items: center; gap: .45rem; color: var(--muted); transition: color 180ms; }
  .footer-link:hover { color: var(--accent-soft); }

  @media (max-width: 1050px) {
    .hero { grid-template-columns: 1fr 1fr; min-height: 26rem; }
    .hero-copy { padding: 2.25rem; }
    .hero-action { gap: .8rem; }
    .project-card { padding: 1.3rem; }
  }
  @media (max-width: 800px) {
    .site-header { min-height: 5rem; }
    nav { gap: 1.1rem; }
    .hero { grid-template-columns: 1fr; }
    .hero-copy { padding: 2.5rem; }
    .hero-visual { min-height: 0; aspect-ratio: 4 / 3; }
    .hero-visual::after { background: linear-gradient(180deg, #1b191655, transparent 16%), linear-gradient(0deg, #13121080, transparent 22%); }
    .section-heading { align-items: flex-start; flex-direction: column; gap: .7rem; }
    .project-grid { grid-template-columns: 1fr; gap: .8rem; }
    .project-card { display: grid; grid-template-columns: 3.4rem 1fr; gap: .8rem 1.1rem; padding: 1.4rem; }
    .project-top { grid-column: 1; grid-row: 1 / 3; display: block; margin: 0; }
    .project-arrow { display: none; }
    .project-title { grid-column: 2; }
    .project-description { grid-column: 2; margin: 0 0 .2rem; }
    .project-domain { grid-column: 2; align-self: start; padding-top: .8rem; }
  }
  @media (max-width: 480px) {
    .site-header { gap: .5rem; min-height: 4.5rem; }
    .brand { gap: .45rem; font-size: 1.12rem; }
    .brand img { width: 28px; height: 28px; }
    nav { gap: .65rem; }
    .nav-project { display: none; }
    .github-link { gap: .35rem; padding: .5rem .65rem; }
    .github-link :global(svg:last-child) { display: none; }
    .hero { border-radius: .8rem; }
    .hero-copy { padding: 1.7rem 1.35rem 2rem; }
    h1 { font-size: clamp(4.25rem, 17vw, 5.5rem); }
    .hero-description { font-size: .925rem; }
    .hero-action { margin-top: 1.45rem; }
    .hero-domain { font-size: .75rem; }
    .artwork-caption { font-size: .55rem; left: .8rem; bottom: .8rem; gap: .4rem; }
    .caption-line { width: .85rem; }
    .visual-arrow { top: .75rem; right: .75rem; width: 2.1rem; height: 2.1rem; }
    .project-card { padding: 1.1rem; gap: .7rem .85rem; }
    .site-footer { margin-top: 2rem; padding-block: 1.25rem 1.6rem; }
  }
</style>
