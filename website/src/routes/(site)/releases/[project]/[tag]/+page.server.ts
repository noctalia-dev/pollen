import { loadRelease, releaseEntries } from '#lib/releases.server.js';
import type { EntryGenerator, PageServerLoad } from './$types';

export const entries: EntryGenerator = releaseEntries;
export const load: PageServerLoad = ({ params }) => loadRelease(params.project, params.tag);
