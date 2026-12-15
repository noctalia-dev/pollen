import { defineEnvVars } from '@sveltejs/kit/env';
import { pollenUrl } from '#lib/links.ts';

export const variables = defineEnvVars({
  SITE_URL: {
    static: true,
    description: 'Public website origin used for RSS links.',
    schema: (value) => {
      const url = new URL(value || pollenUrl);
      if (url.protocol !== 'https:' && url.protocol !== 'http:') throw new Error('SITE_URL must be an HTTP or HTTPS URL');
      return url.origin;
    }
  },
  GITHUB_TOKEN: {
    static: true,
    description: 'Optional GitHub token for build-time release fetching.',
    schema: (value) => value || undefined
  }
});
