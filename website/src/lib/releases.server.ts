import { error } from '@sveltejs/kit';
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { githubFetch } from './github.server';
import { pollenRepositoryUrl } from './links';
import { decodeReleaseSnapshot, fetchReleasePages, prepareReleases, RELEASE_PROJECTS, type GithubRelease, type ReleaseRepo, type ReleaseIndexData } from './releases';
import { renderMarkdown } from './markdown';

// A build-time GitHub fetch, an hourly memory cache,
// and a checked-in snapshot so a failed request cannot erase the release archive.
const CACHE_TTL = 60 * 60 * 1000;
const cache: Partial<Record<ReleaseRepo, { releases: GithubRelease[]; timestamp: number }>> = {};
const pending: Partial<Record<ReleaseRepo, Promise<GithubRelease[]>>> = {};

function cacheFile(repo: ReleaseRepo): string {
  return join(process.cwd(), `src/lib/data/releases-${repo}-cache.json`);
}

function readSnapshot(repo: ReleaseRepo): GithubRelease[] {
  try {
    return decodeReleaseSnapshot(JSON.parse(readFileSync(cacheFile(repo), 'utf-8')));
  } catch {
    return [];
  }
}

function writeSnapshot(repo: ReleaseRepo, releases: GithubRelease[]): void {
  try {
    const file = cacheFile(repo);
    mkdirSync(dirname(file), { recursive: true });
    writeFileSync(file, `${JSON.stringify(releases, null, 2)}\n`, 'utf-8');
  } catch (cause) {
    console.warn(`Could not save the ${repo} releases snapshot:`, cause instanceof Error ? cause.message : cause);
  }
}

export async function getAllReleases(repo: ReleaseRepo = 'pollen'): Promise<GithubRelease[]> {
  // An authenticated build may see releases that visitors cannot access.
  if (repo === 'pollen' && !pollenRepositoryUrl) return [];
  const cached = cache[repo];
  if (cached && Date.now() - cached.timestamp < CACHE_TTL) return cached.releases;
  if (pending[repo]) return pending[repo];

  pending[repo] = (async () => {
    let releases: GithubRelease[];
    try {
      releases = await fetchReleasePages(githubFetch, repo);
      writeSnapshot(repo, releases);
    } catch (cause) {
      console.warn(`Using the saved ${repo} releases snapshot:`, cause instanceof Error ? cause.message : cause);
      releases = cached?.releases ?? readSnapshot(repo);
    }
    cache[repo] = { releases, timestamp: Date.now() };
    return releases;
  })();

  try {
    return await pending[repo]!;
  } finally {
    delete pending[repo];
  }
}

export async function getChangelogReleases(repo: ReleaseRepo = 'pollen'): Promise<GithubRelease[]> {
  return prepareReleases(await getAllReleases(repo));
}

export async function releaseEntries() {
  return (await Promise.all(RELEASE_PROJECTS.map(async project =>
    (await getChangelogReleases(project.id)).map(release => ({ project: project.id, tag: release.tagName }))
  ))).flat();
}

function findProject(id: string) {
  const project = RELEASE_PROJECTS.find(project => project.id === id);
  if (!project) error(404, 'Project not found');
  return project;
}

export async function getReleaseIndex(id = 'pollen'): Promise<ReleaseIndexData> {
  const project = findProject(id);
  const releases = await getChangelogReleases(project.id);
  return {
    projects: RELEASE_PROJECTS,
    project,
    releases: releases.map(({ body: _body, ...release }) => release)
  };
}

export async function loadRelease(id: string, tag: string) {
  const project = findProject(id);
  const releases = await getChangelogReleases(project.id);
  const index = releases.findIndex(release => release.tagName === tag);
  if (index === -1) error(404, 'Release not found');

  return {
    project,
    release: releases[index],
    bodyHtml: renderMarkdown(releases[index].body || 'No release notes were provided for this version.'),
    newerTag: releases[index - 1]?.tagName ?? null,
    olderTag: releases[index + 1]?.tagName ?? null
  };
}
