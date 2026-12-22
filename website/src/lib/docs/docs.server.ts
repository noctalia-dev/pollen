import { execFileSync } from 'node:child_process';
import { buildDocs, unreleasedLines } from './content';
import { icons } from './icons';

const markdown = import.meta.glob<string>('./**/*.md', {
  base: '../../../../docs', eager: true, query: '?raw', import: 'default'
});
const images = import.meta.glob<string>('./**/*.{svg,webp,png,jpg,jpeg,avif,gif}', {
  base: '../../../../docs', eager: true, query: '?url', import: 'default'
});

function files(glob: Record<string, string>) {
  return Object.fromEntries(Object.entries(glob).map(([name, value]) => [name.slice(2), value]));
}

function git(...args: string[]) {
  return execFileSync('git', args, { encoding: 'utf8' }).trim();
}

// Docs changed since the newest release tag in this commit's history are marked as coming in the next release.
const [release] = git('tag', '--merged', 'HEAD', '--sort=-v:refname', 'v[0-9]*').split('\n').filter(Boolean);
const unreleased = release
  ? unreleasedLines(git('diff', '-w', '-U0', '--no-color', '--no-ext-diff', release, '--', ':/docs'))
  : new Map();

// The current docs are served at /docs/. A build with DOCS_VERSION=0.3 is the frozen snapshot of that release, served at /docs/0.3/.
export const snapshot = process.env.DOCS_VERSION || undefined;
export const version = snapshot ?? 'Next';
const base = snapshot ? `/docs/${snapshot}` : '/docs';
export const home = `${base}/`;
export const { articles, search, versions } = buildDocs(files(markdown), files(images), {
  base, icons: Object.keys(icons), unreleased
});
