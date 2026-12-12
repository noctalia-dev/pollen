# Website

One SvelteKit project builds three static sites.

| Site | Source | Contents |
| --- | --- | --- |
| `main` | `sites/main/` | Project directory at noctalia.dev |
| `pollen` | `sites/pollen/` | Pollen landing page, blog, releases and RSS |
| `docs` | `sites/docs/` | User guides rendered from `../docs/` |

Each site owns its routes, components and static files. The main and docs sites share base styles and project links in `shared/`. Read brand assets directly from `../brand/` at build time.

## Development

Run `npm ci` in `website/` with Node.js 24. With Nix, enter the environment using `direnv allow` or `devenv shell`.

Run `npm run dev` or `npm run preview` inside a site directory to select that site. From `website/`, the default is `pollen`. An explicit `SITE` takes precedence from any directory.

```sh
SITE=docs npm run dev
SITE=docs npm run preview   # after building
```

## Checks and build

```sh
npm run check
npm test
npm run build              # every site, into build/<site>/
npm run build:docs         # one site, also available as build:main and build:pollen
```

Deploy each `build/<site>/` to its host. No server runtime is needed.

## Documentation

Write Markdown in the repository's `docs/` directory. `README.md` is the index of its folder. For instance, `docs/luciole/getting-started.md` becomes `/luciole/getting-started/`. Start with a single `#` title. The first paragraph is the summary, and `##` and `###` headings populate the page outline. Link to other Markdown files and images with relative paths.

Optional front matter groups and orders the navigation. The first page in each program is its entry point. Use `label` for a shorter sidebar title and an icon name from `sites/docs/lib/NavIcon.svelte`. On the home page a list of links with Markdown titles becomes a grid of guides.

```yaml
---
program: Luciole
section: Files and folders
order: 4
icon: folder
---
```

Release uses the regular paths. Dev uses `/dev/` and inherits Release content. Add a file at the matching path under `docs/dev/` to override a guide or image, or use a new path for a Dev-only guide. Switching to Release from a Dev-only guide opens the first page of that program. Navigation, links and search follow the selected branch.

The initial guides draw on `noctalia-dev/noctalia-docs/src/content/docs/{umbriel,luciole,noctalia}/` and the projects' `docs/user/` directories. The split-view screenshot comes from `noctalia-docs/src/assets/luciole/tabs-split-view.webp`. The two 1600 px wide banner images come from `pollen-wallpapers/2027/sculpted_drift_{dark,light}.webp`.

## Main site

The Pollen and GitHub links live in `shared/links.ts`. Configure the project cards in `sites/main/lib/projects.ts`.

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

RSS links default to `https://pollen.noctalia.dev`. Set `SITE_URL` at build time to override the origin for all feeds.
