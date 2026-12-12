import { buildDocs } from './content';

const markdown = import.meta.glob<string>('./**/*.md', {
  base: '../../../../docs', eager: true, query: '?raw', import: 'default'
});
const images = import.meta.glob<string>('./**/*.{svg,webp,png,jpg,jpeg,avif,gif}', {
  base: '../../../../docs', eager: true, query: '?url', import: 'default'
});

function files(glob: Record<string, string>) {
  return Object.fromEntries(Object.entries(glob).map(([name, value]) => [name.slice(2), value]));
}

export const { articles, search } = buildDocs(files(markdown), files(images));
