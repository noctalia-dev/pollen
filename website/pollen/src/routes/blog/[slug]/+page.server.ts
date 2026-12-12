import { getBlogPost, getBlogPosts } from '#lib/blog.server.js';
import type { EntryGenerator, PageServerLoad } from './$types';

export const entries: EntryGenerator = () => getBlogPosts().map(post => ({ slug: post.slug }));
export const load: PageServerLoad = ({ params }) => getBlogPost(params.slug);
