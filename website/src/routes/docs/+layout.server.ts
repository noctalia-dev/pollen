import { home, version, versions } from '#lib/docs/docs.server.js';
import type { LayoutServerLoad } from './$types';

export const load: LayoutServerLoad = () => ({ home, version, versions });
