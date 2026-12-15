import { error } from '@sveltejs/kit';
import { articles, snapshot } from '#lib/docs/docs.server.js';
import type { EntryGenerator, PageServerLoad } from './$types';

export const entries: EntryGenerator = () => [...articles.keys()].map(slug => ({ slug, version: snapshot }));

export const load: PageServerLoad = ({ params }) => {
  // A build serves one docs version: the current docs at /docs/, or a release snapshot at /docs/<version>/.
  if (params.version && params.version !== snapshot) error(404, 'Version not found');
  const data = articles.get(params.slug.replace(/\/$/, ''));
  if (!data) error(404, 'Guide not found');
  return data;
};
