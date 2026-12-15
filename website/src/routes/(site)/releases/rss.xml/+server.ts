import { releasesFeed } from '#lib/feeds.server.js';

export const prerender = true;
export const GET = () => releasesFeed();
