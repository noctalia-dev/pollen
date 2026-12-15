import { json } from '@sveltejs/kit';
import { search, snapshot } from '#lib/docs/docs.server.js';
import type { EntryGenerator } from './$types';

export const prerender = true;
export const entries: EntryGenerator = () => [{ version: snapshot }];
export const GET = () => json(search);
