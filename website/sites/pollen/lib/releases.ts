export interface GithubRelease {
  tagName: string;
  name: string;
  publishedAt: string;
  htmlUrl: string;
  body: string;
  prerelease: boolean;
  sample?: boolean;
}

export type ReleaseRepo = 'pollen' | 'noctalia' | 'luciole' | 'umbriel';

export interface ReleaseProject {
  id: ReleaseRepo;
  name: string;
  description: string;
  repository: string;
}

export const RELEASE_PROJECTS: ReleaseProject[] = [
  { id: 'pollen', name: 'Pollen', description: 'Desktop environment', repository: 'noctalia-dev/pollen' },
  { id: 'noctalia', name: 'Noctalia', description: 'Desktop shell', repository: 'noctalia-dev/noctalia' },
  { id: 'umbriel', name: 'Umbriel', description: 'Wayland compositor', repository: 'noctalia-dev/umbriel' },
  { id: 'luciole', name: 'Luciole', description: 'File manager', repository: 'noctalia-dev/luciole' }
];

export interface ReleaseIndexData {
  projects: ReleaseProject[];
  project: ReleaseProject;
  releases: Omit<GithubRelease, 'body'>[];
}

export function descriptiveReleaseName(name: string, tag: string, project: string): string {
  const title = name.trim();
  let normalized = title.toLowerCase().replace(/^release\s+/, '');
  const prefix = `${project.toLowerCase()} `;
  if (normalized.startsWith(prefix)) normalized = normalized.slice(prefix.length);
  return normalized.replace(/^v(?=\d)/, '') === tag.toLowerCase().replace(/^v(?=\d)/, '') ? '' : title;
}

export function releaseProjectHref(project: ReleaseRepo): string {
  return project === 'pollen' ? '/releases' : `/releases/${project}`;
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return value !== null && typeof value === 'object';
}

function isRelease(value: unknown): value is GithubRelease {
  return isRecord(value)
    && typeof value.tagName === 'string' && value.tagName.length > 0
    && typeof value.name === 'string'
    && typeof value.publishedAt === 'string' && Number.isFinite(Date.parse(value.publishedAt))
    && typeof value.htmlUrl === 'string' && /^https:\/\/github\.com\//.test(value.htmlUrl)
    && typeof value.body === 'string'
    && typeof value.prerelease === 'boolean'
    && (value.sample === undefined || typeof value.sample === 'boolean');
}

export function decodeReleaseSnapshot(value: unknown): GithubRelease[] {
  return Array.isArray(value) ? value.filter(isRelease).filter(release => !release.sample) : [];
}

function mapRelease(raw: unknown): GithubRelease | null {
  if (!isRecord(raw) || raw.draft) return null;
  const release = {
    tagName: raw.tag_name,
    name: typeof raw.name === 'string' ? raw.name : '',
    publishedAt: raw.published_at,
    htmlUrl: raw.html_url,
    body: typeof raw.body === 'string' ? raw.body : '',
    prerelease: Boolean(raw.prerelease)
  };
  return isRelease(release) ? release : null;
}

export async function fetchReleasePages(request: (url: string) => Promise<Response>, repo: ReleaseRepo = 'pollen'): Promise<GithubRelease[]> {
  const all: GithubRelease[] = [];

  for (let page = 1; page <= 10; page++) {
    const response = await request(`https://api.github.com/repos/noctalia-dev/${repo}/releases?per_page=100&page=${page}`);
    if (!response.ok) throw new Error(`GitHub releases request failed: ${response.status} ${response.statusText}`);

    const raw: unknown = await response.json();
    if (!Array.isArray(raw)) throw new Error('GitHub returned an invalid release list');
    if (!raw.length) break;

    for (const item of raw) {
      const release = mapRelease(item);
      if (release) all.push(release);
    }

    const links = response.headers.get('Link');
    const hasMore = links === null ? raw.length === 100 : /rel="next"/.test(links);
    if (!hasMore) break;
  }

  return all;
}

export function prepareReleases(releases: GithubRelease[], repo: ReleaseRepo = 'pollen'): GithubRelease[] {
  // Noctalia v4 and earlier were the old Quickshell project, as on noctalia-website.
  return releases.filter(release => repo !== 'noctalia' || Number(release.tagName.match(/^v?(\d+)\./)?.[1] ?? -1) >= 5).map(release => ({
    ...release,
    body: release.body.replace(/^#{1,2}\s*(?:Release\s+)?(?:(?:Pollen|Noctalia|Luciole|Umbriel)\s+)?v?\d[^\n]*\r?\n?\s*/i, '').trim(),
    prerelease: release.prerelease || /-(?:alpha|beta|rc)/i.test(release.tagName)
  })).sort((a, b) => Date.parse(b.publishedAt) - Date.parse(a.publishedAt));
}

export function summarizeRelease(body: string, project = 'Pollen'): string {
  const paragraph = body.split(/\n\s*\n/).find(part => part.trim() && !/^[#>*`-]/.test(part.trim()));
  if (!paragraph) return `Updates and improvements to ${project}.`;
  const plain = paragraph.replace(/\[([^\]]+)\]\([^)]*\)/g, '$1').replace(/[*_`]/g, '').replace(/\s+/g, ' ').trim();
  return plain.length > 180 ? `${plain.slice(0, 177).replace(/\s+\S*$/, '')}…` : plain;
}

export function formatReleaseDate(date: string): string {
  return new Intl.DateTimeFormat('en', { year: 'numeric', month: 'long', day: 'numeric', timeZone: 'UTC' }).format(new Date(date));
}

export function releaseHref(tag: string, project: ReleaseRepo = 'pollen'): string {
  return `/releases/${project}/${encodeURIComponent(tag)}`;
}
