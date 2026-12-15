import { releasesFeed } from '#lib/feeds.server.js';
import { RELEASE_PROJECTS } from '#lib/releases.js';
import type { EntryGenerator, RequestHandler } from './$types';

export const prerender = true;
export const entries: EntryGenerator = () => RELEASE_PROJECTS.map(project => ({ project: project.id }));
export const GET: RequestHandler = ({ params }) => releasesFeed(params.project);
