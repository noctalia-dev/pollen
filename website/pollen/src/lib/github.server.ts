import { GITHUB_TOKEN } from '$app/env/private';

// Same retry and timeout policy as noctalia-website's build-time GitHub client.
export async function githubFetch(url: string): Promise<Response> {
  let lastError: unknown;

  for (let attempt = 1; attempt <= 3; attempt++) {
    const controller = new AbortController();
    const timeout = setTimeout(() => controller.abort(), 10_000);

    try {
      const headers: Record<string, string> = { Accept: 'application/vnd.github+json' };
      if (GITHUB_TOKEN) headers.Authorization = `Bearer ${GITHUB_TOKEN}`;

      const response = await fetch(url, { headers, signal: controller.signal });
      if (response.ok || (response.status !== 429 && response.status < 500)) return response;
      lastError = new Error(`GitHub responded ${response.status} ${response.statusText}`);
    } catch (error) {
      lastError = error;
    } finally {
      clearTimeout(timeout);
    }

    if (attempt < 3) await new Promise(resolve => setTimeout(resolve, 500 * attempt));
  }

  throw lastError instanceof Error ? lastError : new Error('GitHub request failed');
}
