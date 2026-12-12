import { sveltekit } from '@sveltejs/kit/vite';
import adapter from '@sveltejs/adapter-static';
import { defineConfig } from 'vite';

// Each site is a separate static build from this one project: SITE=main|pollen.
const sites = ['main', 'pollen'];
const site = process.env.SITE ?? 'pollen';
if (!sites.includes(site)) throw new Error(`SITE must be one of: ${sites.join(', ')}`);

export default defineConfig({
  plugins: [
    sveltekit({
      adapter: adapter({ pages: `build/${site}`, assets: `build/${site}` }),
      outDir: `.svelte-kit/${site}`,
      files: { src: `sites/${site}`, assets: `sites/${site}/static` }
    })
  ],
  server: { fs: { allow: ['../brand'] } }
});
