import { getReleaseIndex } from '#lib/releases.server.js';
import { RELEASE_PROJECTS } from '#lib/releases.js';
import type { EntryGenerator, PageServerLoad } from './$types';

export const entries: EntryGenerator = () => RELEASE_PROJECTS.map(project => ({ project: project.id }));
export const load: PageServerLoad = ({ params }) => getReleaseIndex(params.project);
