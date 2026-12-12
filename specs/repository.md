# Repository

## Layout

```
pollen/
├── specs/         # binding specifications
├── lib/           # shared library, the only copy
├── compositor/
├── shell/
├── greeter/
├── session/       # session entry, systemd units, portal configuration
├── protocols/     # protocols shared between components
├── third_party/   # vendored dependencies, one copy
├── packaging/
├── tests/         # tests that span components
├── docs/          # user documentation, rendered by the website
├── brand/         # logo and colors
└── website/       # one project, one static build per site
```

## Build

Each component keeps its own build so it can be built alone; a top-level build builds everything.

## Website

One SvelteKit project in `website/`, with one directory per site under `website/sites/`. Each site is a separate static build deployed to its own host. Sites read colors and logos from `brand/` at build time. The documentation site in `website/sites/docs/` renders Markdown from `docs/`.

Blog and release feeds use `https://pollen.noctalia.dev` as their default public origin.

## Branches

`<type>/<short-name>`, lowercase with hyphens. Types follow the commit types (`feat`, `fix`, `refactor`, `docs`, `chore`, `ci`), plus `spec/` for spec work and `proto/` for prototypes. Readiness is shown with draft pull requests, not branch names.

## CI

Builds only the parts a change touches; the main branch builds everything.

## Decisions

- One repository for everything Pollen ships. The shared library, the docs and every component exist once, and a change across components lands in one commit.
- One website engine for every site, docs included, each site on its own host. One theme, one toolchain, and docs change in the same commit as the code they describe.
- Each program has Release and Dev documentation, with Release selected by default. Readers can follow development without losing the instructions for the current release.
- Wallpapers live in a separate `pollen-wallpapers` repository. Large binaries would stay in this repository's history forever.
- Prototypes live on `proto/` branches until a spec covers them. The main branch only holds what the specs describe.

## Open questions

- Domains: which host does the Pollen site use (`pollen.noctalia.dev` or `pollendesktop.com`), and which host serves the docs?
- Docs history: should older releases keep their own documentation?
