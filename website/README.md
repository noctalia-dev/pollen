# Website

One SvelteKit app builds pollendesktop.com as a static site.

| Section | Routes | Code and styles |
| --- | --- | --- |
| Site: home, blog, releases and RSS | `src/routes/(site)/` | `src/lib/`, `src/lib/site.css` |
| Docs: user guides rendered from `../docs/` | `src/routes/docs/` | `src/lib/docs/` |

`src/app.css` holds the base styles and colors for every page. Each section's own stylesheet is scoped to its layout's wrapper class (`.site` or `.docs`), so navigating between sections never mixes their styles. Import library code with `#lib/…`. Brand assets come from `../brand/` through `src/lib/brand.ts`.

## Development

Run `npm ci` in `website/` with Node.js 24. With Nix, enter the environment using `direnv allow` or `devenv shell`.

```sh
npm run dev
npm run preview   # after building
```

## Checks and build

```sh
npm run check
npm test
npm run build     # into build/
```

Deploy `build/` to pollendesktop.com, then add the docs release snapshots (see [Versions](#versions)). No server runtime is needed.

## Documentation

Write Markdown in the repository's `docs/` directory, for this site only; how GitHub renders it does not matter. `README.md` is the index of its folder. For instance, `docs/files.md` becomes `/docs/files/`. Start with a single `#` title. The first paragraph is the summary, and `##` and `###` headings populate the page outline. Link to other Markdown files and images with relative paths; a broken link fails the build.

The sidebar is built from front matter, so adding a page never means editing the site. Each page names its `section` and may set `order` (its position inside the section), `label` (a shorter sidebar title) and `icon`:

```yaml
---
section: Browse files
order: 2
icon: folder
---
```

On a settings reference page, add `config: umbriel` or another name from `configFiles` in `docs/README.md`. This adds a badge that copies the path to the file people edit by hand. Keep each page’s examples in that file and link to a separate page for other files.

On a task page, use `references` to link to the corresponding settings below the instructions. Use the same relative paths as Markdown links. In a table starting with `Key` under a heading like `[browser]`, a fragment such as `#browser.view_mode` goes to the individual row. Rows in a table starting with `Command` or `Action` work the same way, such as `#command-volume-up`. Search lists each of these rows as its own result.

On a settings reference page, every table starting with `Key` has the columns `Key | Type | Default | What it controls`; the build fails on one without them or with an empty Type. Type is one of `bool`, `int`, `float`, `string`, `color`, `enum`, `map`, `table`, or a compound such as `string array` or `int or string`, matching `umbriel config schema --json` with underscores written as spaces. Default is one TOML literal in backticks, such as `` `true` ``, `` `1.0` `` or `` `"top"` ``; leave it empty when the key has no fixed default.

```yaml
references:
  Folder view: reference/luciole/README.md#browser.view_mode
  File manager colors: reference/luciole/colors.md#colors
```

Label fenced code blocks with a language such as `toml`, `sh`, `json`, `ini`, `nix`, `scheme` or `glsl` for syntax highlighting. Use `text` for plain output. Prism highlights code at build time, including examples inside tabs.

Tabs show alternatives, such as the commands for each distribution, without making the page longer:

````md
::: tabs
== Tumbleweed
```sh
sudo zypper install umbriel
```
== Leap 16.1
Add the package repository first.
:::
````

Choosing a tab switches every tab with that label on the page, and the choice is remembered. Headings inside tabs are `####` or smaller, since the page outline cannot point into a hidden tab.

`docs/README.md` lists the guide `sections` and the `reference` sections, each in sidebar order. Pages in `docs/reference/` use a reference section, all other pages a guide section; a new section is one entry there. Each component has its own section and folder, such as `docs/reference/umbriel/`. Keep a page with the component whose file it documents; only the `docs/reference/README.md` overview covers several. The sidebar shows the reference below a "Configuration reference" divider and opens only the current section. The build fails on a page whose section is not listed. Icon names come from `src/lib/docs/icons.ts`; add an import there to use a new one. On any index page (`README.md`), a list of links with Markdown titles becomes a grid of guides.

### Versions

The site documents `main`. Document a change on `main` in the same commit as the code; there is no separate copy for unreleased work. The build compares `docs/` with the newest release tag and marks every block changed since then as coming in the next release, and new pages get a Next badge in the sidebar. The markers go away once a release tag includes the change. The comparison needs the full history and tags, so CI clones with `fetch-depth: 0`.

Each release also keeps a frozen copy of its docs, served under `/docs/<version>/` and never rebuilt. At release time, build the tag with `DOCS_VERSION=<version>` and archive `build/docs/<version>/` together with `build/_app/immutable/`; its pages load their scripts and styles from there. At deploy time, unpack each listed version's archive into `build/`. Immutable files are named by content hash, so archives never overwrite each other or the current build. The `versions` list in `docs/README.md` front matter, newest first, decides which ones the version menu shows; remove an entry to prune it. With the list empty the menu is hidden.

The two 1600 px wide banner images come from `pollen-wallpapers/2027/sculpted_drift_{dark,light}.webp`.

## Pollen site

The Pollen and GitHub links live in `src/lib/links.ts`. While `pollenRepositoryUrl` is `null`, the site links to the team on GitHub and skips Pollen releases, including cached entries. When the repository opens, set it to the public repository URL and rebuild to show the source link, fetch Pollen releases and replace the homepage's coming soon notice with the early access one.

### Control Center screenshots

Run `just screenshots website` from the repository root to regenerate `static/images/control-center-{dark,light}.webp`. The captures use a clean profile and the Sculpted Drift wallpapers from a `pollen-wallpapers` checkout next to this one. The account, hardware, music and weather are made up in `tools/screenshots/`.

### Link preview

Every page shares `static/images/og.png` as its preview image in chats and social posts. To change it, edit `og-image.html` and run this from `website/` with any Chromium browser:

```sh
chromium --headless --allow-file-access-from-files --force-device-scale-factor=1 --window-size=1200,630 --screenshot=static/images/og.png og-image.html
```

### Colors

Site colors are in `src/colors.css`. The swatches under Customization show the light or dark palette from `brand/colors/pollen.json`.

### Releases

The release index is at `/releases`, with project archives at `/releases/[project]` and notes at `/releases/[project]/[tag]`. Projects are defined in `RELEASE_PROJECTS` in `src/lib/releases.ts`.

GitHub releases are fetched during development and builds. Successful fetches refresh `src/lib/data/releases-[project]-cache.json`. Keep these in version control so builds work when GitHub is unavailable. An optional `GITHUB_TOKEN` raises the API rate limit and stays server-side.

### Blog

Posts are Markdown files in `src/content/blog/`:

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

The filename becomes the URL: `a-new-post.md` is `/blog/a-new-post`. Posts are listed newest first; `draft: true` hides a post. Covers support `brand` and `layouts`. For a custom cover, put the image in `static/images/blog/` and set `image` and `imageAlt`; HTTPS URLs also work. Landscape images around 1200 by 800 pixels work well.

### RSS

Subscribe to [Pollen's RSS feed](https://pollendesktop.com/rss.xml) for the latest 50 blog posts and releases across all projects, newest first.

Separate feeds are also available.

- Blog: `/blog/rss.xml`
- All releases: `/releases/rss.xml`
- One project: `/releases/<project>/rss.xml`

RSS links default to `https://pollendesktop.com`. Set `SITE_URL` at build time to override the origin for all feeds.
