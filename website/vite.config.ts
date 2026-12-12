import { relative, sep } from 'node:path';
import { sveltekit } from '@sveltejs/kit/vite';
import adapter from '@sveltejs/adapter-static';
import { defineConfig } from 'vite';

// Each site is a separate static build from this one project.
const sites = ['main', 'pollen', 'docs'];
// npm runs scripts from website/ and keeps the original directory in INIT_CWD.
const [directory] = relative('sites', process.env.INIT_CWD ?? process.cwd()).split(sep);
const site = process.env.SITE ?? (sites.includes(directory) ? directory : 'pollen');
if (!sites.includes(site)) throw new Error(`SITE must be one of: ${sites.join(', ')}`);
const src = `sites/${site}`;

export default defineConfig({
  plugins: [
    sveltekit({
      adapter: adapter({ pages: `build/${site}`, assets: `build/${site}` }),
      outDir: `.svelte-kit/${site}`,
      files: { src, assets: `${src}/static` }
    })
  ],
  server: { fs: { allow: site === 'docs' ? ['../brand', '../docs'] : ['../brand'] } }
});
