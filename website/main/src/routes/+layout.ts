import { dev } from '$app/env';

export const prerender = true;
// The static production page needs no client JavaScript; development needs
// the Svelte client runtime for Vite's hot module replacement.
export const csr = dev;
