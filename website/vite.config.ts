import { sveltekit } from '@sveltejs/kit/vite';
import adapter from '@sveltejs/adapter-static';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { defineConfig, type Plugin } from 'vite';

const palettePath = fileURLToPath(new URL('../brand/colors/pollen.json', import.meta.url));
type Tokens = { [key: string]: string | Tokens };

// "terminal.normal.red" -> "terminal-normal-red".
function flatten(tokens: Tokens, prefix = ''): [string, string][] {
  return Object.entries(tokens).flatMap(([key, value]) => {
    const name = prefix + key.replaceAll('_', '-');
    return typeof value === 'string' ? [[name, value]] : flatten(value, name + '-');
  });
}

// Serves brand/colors/pollen.json as CSS: --pollen-dark-*, --pollen-light-*, and --pollen-* for the active theme.
export function paletteCss(palette: { dark: Tokens; light: Tokens }): string {
  const dark = flatten(palette.dark);
  const light = flatten(palette.light);
  const fixed = [...dark.map(([k, v]) => `--pollen-dark-${k}: ${v};`), ...light.map(([k, v]) => `--pollen-light-${k}: ${v};`)];
  const active = (mode: string, list: [string, string][]) => list.map(([k]) => `--pollen-${k}: var(--pollen-${mode}-${k});`);
  return `:root {\n${[...fixed, ...active('dark', dark)].join('\n')}\n}\n`
    + `:root[data-theme='light'] {\n${active('light', light).join('\n')}\n}\n`;
}

function pollenPalette(): Plugin {
  const id = 'virtual:pollen-palette.css';
  return {
    name: 'pollen-palette',
    resolveId: source => (source === id ? '\0' + id : undefined),
    load(resolved) {
      if (resolved !== '\0' + id) return;
      this.addWatchFile(palettePath);
      return paletteCss(JSON.parse(readFileSync(palettePath, 'utf8')));
    }
  };
}

export default defineConfig({
  plugins: [
    pollenPalette(),
    sveltekit({
      adapter: adapter(),
      prerender: {
        handleUnseenRoutes({ routes, message }) {
          // A blog with only drafts has no article pages to prerender.
          if (routes.some(route => route !== '/(site)/blog/[slug]')) throw new Error(message);
        }
      }
    })
  ],
  server: { fs: { allow: ['../brand', '../docs'] } }
});
