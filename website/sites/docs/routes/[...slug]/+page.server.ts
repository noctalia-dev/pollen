import { error } from '@sveltejs/kit';
import { articles } from '../../lib/docs.server';
import type { EntryGenerator, PageServerLoad } from './$types';

export const entries: EntryGenerator = () => [...articles.keys()].map(slug => ({ slug }));

export const load: PageServerLoad = ({ params }) => {
  const data = articles.get(params.slug.replace(/\/$/, ''));
  if (!data) error(404, 'Guide not found');
  return data;
};
