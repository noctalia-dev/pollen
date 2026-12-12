# Website

One SvelteKit project that builds every site as a separate static build. Pick the site with `SITE`:

| Site | Source | Host |
| --- | --- | --- |
| `main` | `sites/main/` | noctalia.dev: splash page linking to every project |
| `pollen` | `sites/pollen/` | Pollen: landing page, blog, releases, RSS |

Each site has its own `routes/`, `lib/`, `static/` and `app.html`. Colors, palettes and logos come from `../brand/` at build time; never copy them into a site.

## Development

With Nix, devenv and direnv installed, run `direnv allow` (or `devenv shell`). Any Node.js 24 installation also works.

```sh
npm ci
SITE=pollen npm run dev
SITE=main npm run dev
```

## Checks and build

```sh
npm run check
npm test
npm run build              # every site, into build/<site>/
SITE=pollen npm run preview
```

Deploy each `build/<site>/` to its host. No server runtime is needed.

## Main site

Project destinations are configured in `sites/main/lib/projects.ts`.

To regenerate the splash artwork, install ImageMagick and DejaVu Sans and run `scripts/build-artwork.sh`. It uses `brand/logo/pollen-mark.svg` and the Drift wallpaper from a `pollen-wallpapers` checkout next to this repository; pass another wallpaper path as the first argument.

## Pollen site

### Colors

Site colors are in `sites/pollen/colors.css`. The palette dots and Base16/Base24 downloads under Customization come from `brand/colors/`.

### Releases

The release index is at `/releases`, with project archives at `/releases/[project]` and notes at `/releases/[project]/[tag]`. Projects are defined in `RELEASE_PROJECTS` in `sites/pollen/lib/releases.ts`.

GitHub releases are fetched during development and builds. Successful fetches refresh `sites/pollen/lib/data/releases-[project]-cache.json`; keep these in version control so builds work when GitHub is unavailable. An optional `GITHUB_TOKEN` raises the API rate limit and stays server-side. When no Pollen release exists, the page shows the labeled example in `sites/pollen/lib/data/sample-release.json`.

### Blog

Posts are Markdown files in `sites/pollen/content/blog/`:

```yaml
---
title: "A new post"
date: "2026-12-06"
excerpt: "A short introduction for the blog index."
category: "Development"
cover: "brand"
draft: false
sample: false
---
```

The filename becomes the URL: `a-new-post.md` is `/blog/a-new-post`. Posts are listed newest first; `draft: true` hides a post. Covers support `brand` and `layouts`. For a custom cover, put the image in `sites/pollen/static/images/blog/` and set `image` and `imageAlt`; HTTPS URLs also work. Landscape images around 1200 by 800 pixels work well.

### RSS

- Blog: `/blog/rss.xml`
- All releases: `/releases/rss.xml`
- One project: `/releases/<project>/rss.xml`

Set `SITE_URL` in the build environment to the public origin used in feeds. The default is `https://pollendesktop.com`.
