# Pollen website

The Pollen desktop environment website, built with SvelteKit and exported as a static site.

## Development

With Nix, devenv and direnv installed:

```sh
direnv allow
npm ci
npm run dev
```

The development environment provides Node.js 24 and npm. You can also use `devenv shell` or an existing Node.js 24 installation.

## Checks and build

```sh
npm run check
npm test
npm run build
npm run preview
```

The static production site is generated in `build/`.

The original logo is available in `static/pollen-logo.svg`. The animated rendering is in `src/lib/PollenLogo.svelte`.

## Colors

Edit `src/colors.css` to change the shared brand colors, dark and light theme palettes, logo colors, and UI accents.

The color dots under Customization follow the site's theme and read their values
from `src/lib/data/pollen-palette.json`. Base16 and Base24 links download the
matching palette. To refresh the website copies from `pollen-colors`, run these
commands from this directory.

```sh
cp ../pollen-colors/noctalia/Pollen.json src/lib/data/pollen-palette.json
cp -R ../pollen-colors/base16 ../pollen-colors/base24 static/palettes/
```

Panel and control corner radii are shared through `--radius-panel` and
`--radius-control` in `src/app.css`. The favicon follows the website's saved theme
and theme toggle, using `static/favicon.svg` for light mode and
`static/favicon-dark.svg` for dark mode.

## Releases

The release index is at `/releases`, with Pollen first and project archives for
Noctalia, Luciole, and Umbriel at `/releases/[project]`. Individual notes live at
`/releases/[project]/[tag]`. GitHub releases are fetched during development and static
builds, using the same pagination, retry, and snapshot approach as noctalia-website.
Project metadata is defined in `RELEASE_PROJECTS` in `src/lib/releases.ts`.

Successful fetches refresh `src/lib/data/releases-[project]-cache.json`. Keep these snapshots in
version control so builds can use it when GitHub is unavailable. An optional
`GITHUB_TOKEN` in the build environment increases the API rate limit; it stays server-side.
Rebuild the site to publish new release notes.

When no published or cached Pollen releases exist, the page displays the clearly labeled
example in `src/lib/data/sample-release.json`. The example is never saved as a real
GitHub release and is automatically replaced when published releases become available.

## Blog

Posts are Markdown files in `src/content/blog/`. Each post sets its own metadata:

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

Write the article below this metadata. The filename becomes its URL: `a-new-post.md`
appears at `/blog/a-new-post`. Dates can be `YYYY-MM-DD` or ISO timestamps; posts are
listed newest first. Set `draft: true` to exclude a post from the index and generated
pages. Covers currently support `brand` and `layouts`. New posts are discovered
automatically, and reading times are calculated from the article text.

To use a custom cover, put the image in `static/images/blog/` and add these fields:

```yaml
image: "/images/blog/my-cover.webp"
imageAlt: "A description of the image"
```

HTTPS image URLs also work. The image is used in the blog overview and article;
without an `image`, the selected `cover` illustration is shown. Images keep their
aspect ratio and are displayed in full. Landscape images around 1200 by 800 pixels
work well.

## RSS

- Blog: `/blog/rss.xml`
- All project releases: `/releases/rss.xml`
- Individual projects: `/releases/pollen/rss.xml`, `/releases/noctalia/rss.xml`,
  `/releases/umbriel/rss.xml`, and `/releases/luciole/rss.xml`

The feeds include full article or release content, absolute links, publication dates,
and stable identifiers. They are generated with the static site and update on rebuild.
Draft blog posts are excluded. Sample release entries are labeled as samples.

Set `SITE_URL` in the build environment to change the public origin used in feeds.
The default is `https://pollendesktop.com`.
