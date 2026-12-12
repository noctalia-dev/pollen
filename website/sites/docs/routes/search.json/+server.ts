import { json } from '@sveltejs/kit';
import { search } from '../../lib/docs.server';

export const prerender = true;
export const GET = () => json(search);
