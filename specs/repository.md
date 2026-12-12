# Repository

## Layout

```
pollen/
├── specs/       # binding specifications
├── docs/        # user documentation, rendered by the website
├── brand/       # logo, colors, wallpapers
├── website/     # the website: landing pages and docs
└── ...          # components, shared library, session, packaging, tests (added when code arrives)
```

## Build

Each component keeps its own build so it can be built alone; a top-level build builds everything.

## Website

One site, one engine, two hosts: the main domain serves the landing pages and branding, a docs subdomain serves the user documentation. The site renders `docs/` and takes its colors from `brand/` at build time.

## CI

Builds only the parts a change touches; the main branch builds everything.

## Decisions

- One repository for everything Pollen ships. The shared library, the docs and every component exist once, and a change across components lands in one commit.
- One website engine for landing pages and docs, docs on a subdomain. One theme and one build, and docs change in the same commit as the code they describe.

## Open questions

- Wallpapers: in this repository, Git LFS, or a separate repository?
- Docs versioning: does the docs subdomain need a version per release?
