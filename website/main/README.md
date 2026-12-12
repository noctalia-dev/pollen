# Noctalia splash

The project directory for **noctalia.dev**, featuring Pollen as the flagship Linux desktop environment.

This is an independently deployable static SvelteKit site. The existing Pollen and Noctalia websites are separate projects.

## Development

The project uses the same Node.js 24 / devenv setup as the Pollen and Noctalia websites.

```sh
devenv shell
npm ci
npm run dev
```

With direnv, run `direnv allow` in this directory to enter the environment automatically.

## Build and deploy

```sh
npm run check
npm run build
npm run preview
```

Deploy the contents of `build/` to the web root for `https://noctalia.dev`. No server-side runtime, API credentials, or external asset requests are required. The four project destinations are configured in `src/lib/projects.ts`:

| Project | Website |
| --- | --- |
| Pollen (desktop environment) | https://pollen.noctalia.dev |
| Noctalia (desktop shell) | https://shell.noctalia.dev |
| Umbriel (Wayland compositor) | https://compositor.noctalia.dev |
| Luciole (file manager) | https://fm.noctalia.dev |

Hosting and DNS changes are separate: serve the existing Pollen website on the Pollen subdomain, move the existing Noctalia website to the shell subdomain, and configure the other project hosts before switching the apex domain to this build. Existing URLs on noctalia.dev may need redirects to their new project-specific equivalents; configure those at the host/CDN when migrating.

## Branding and artwork

All artwork is served locally. The hero combines Pollen's original dark-mode SVG logo (with a brighter frame for contrast) and the sculpted Drift wallpaper from the Pollen wallpaper collection, with a subtle orbital halo. The share preview uses the same artwork.

To regenerate the WebP artwork, install ImageMagick and DejaVu Sans and run:

```sh
./scripts/build-artwork.sh
```

The script defaults to the Drift wallpaper in the sibling `pollen-wallpapers` directory; pass a wallpaper path as its first argument if using a standalone checkout.
