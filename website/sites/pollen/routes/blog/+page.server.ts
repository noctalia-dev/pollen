import { getBlogPosts } from '#lib/blog.server.js';
export const load = () => ({ posts: getBlogPosts() });
