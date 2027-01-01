import { posix as path } from 'node:path';
import matter from 'gray-matter';
import { Marked, Renderer, type Token, type TokenizerExtension, type Tokens } from 'marked';
import Prism from 'prismjs';
import loadLanguages from 'prismjs/components/index.js';

loadLanguages(['bash', 'glsl', 'ini', 'json', 'nix', 'scheme', 'toml']);

export interface PageLink {
  href: string;
  label: string;
  section: string;
  reference: boolean;
  icon: string;
  unreleased: boolean;
}

// Lines changed since the latest release, by path inside docs/: a set of 1-based line numbers, or 'page' for a new file.
export type Unreleased = Map<string, Set<number> | 'page'>;

export interface Heading {
  id: string;
  title: string;
  depth: number;
}

export interface SearchEntry {
  href: string;
  section: string;
  page: string;
  heading: string;
  text: string;
  reference: boolean;
  // A setting, command or action from a table under the heading.
  item?: string;
}

export type Block =
  | { type: 'html'; html: string; unreleased: boolean }
  | { type: 'heading'; heading: Heading; html: string; unreleased: boolean }
  | { type: 'code'; language: string; text: string; html: string; unreleased: boolean }
  | { type: 'tabs'; tabs: { label: string; blocks: Block[] }[]; unreleased: boolean }
  | { type: 'guides'; links: (PageLink & { description: string })[] };

interface TabsToken {
  type: 'tabs';
  raw: string;
  tabs: { label: string; tokens: Token[] }[];
}

// ::: tabs, then one `== Label` line per tab, then ::: on its own line.
const tabs: TokenizerExtension = {
  name: 'tabs',
  level: 'block',
  start: src => src.match(/^::: *tabs *$/m)?.index,
  tokenizer(src) {
    const match = /^::: *tabs *\n([\s\S]*?)\n:::[ \t]*(?:\n+|$)/.exec(src);
    if (!match) return;
    const [before, ...parts] = match[1].split(/^== +(.+?) *$/m);
    if (before.trim() || !parts.length) throw new Error('start each tab with a "== Label" line');
    const token: TabsToken = { type: 'tabs', raw: match[0], tabs: [] };
    for (let i = 0; i < parts.length; i += 2) {
      token.tabs.push({ label: parts[i], tokens: this.lexer.blockTokens(parts[i + 1].trim(), []) });
    }
    return token;
  }
};

// Tables whose rows are search results of their own, by the header of their first column.
function listsItems(token: Token): token is Tokens.Table {
  return token.type === 'table' && ['Key', 'Command', 'Action'].includes(token.header[0].text)
    && (token as Tokens.Table).rows.every(([cell]) => cell.text.startsWith('`'));
}

// Markdown source as the plain text shown in search results.
function plainText(source: string) {
  return source
    .replace(/^(?:```.*|:::.*|== .*|[|\s:-]+)$/gm, ' ')
    .replace(/!?\[([^\]]*)\]\([^)]*\)/g, '$1')
    .replace(/`|\*\*|^#+ |^[-*] /gm, '')
    .replace(/\s*(?<!\\)\|\s*/g, ' ')
    .replace(/\s+/g, ' ')
    .trim();
}

// docs/README.md lists the released versions the site links to, newest first. Older snapshots are pruned by removing them.
function readVersions(source: string | undefined): string[] {
  const versions = source === undefined ? [] : matter(source).data.versions ?? [];
  if (!Array.isArray(versions) || versions.some(version => typeof version !== 'string')) {
    throw new Error('README.md: versions must be a list of quoted version strings');
  }
  return versions;
}

// docs/README.md lists the guide sections and the reference sections, each in sidebar order.
function readCatalog(source: string | undefined): { sections: string[]; reference: string[]; configFiles: Record<string, string> } {
  const { sections, reference, configFiles = {} } = source === undefined ? {} : matter(source).data;
  if ([sections, reference].some(list => !Array.isArray(list) || list.some(name => typeof name !== 'string'))) {
    throw new Error('README.md: list the guide sections and the reference sections in its front matter');
  }
  const duplicate = [...sections, ...reference].find((name, index, all) => all.indexOf(name) !== index);
  if (duplicate) throw new Error(`README.md: section "${duplicate}" is listed twice`);
  if (!configFiles || typeof configFiles !== 'object' || Array.isArray(configFiles)
    || Object.values(configFiles).some(file => typeof file !== 'string' || !file.trim())) {
    throw new Error('README.md: configFiles must map names to file paths');
  }
  return { sections, reference, configFiles };
}

// Reads `git diff -U0 <tag> -- docs` output into the lines each docs file gained since that tag.
export function unreleasedLines(diff: string): Unreleased {
  const changes: Unreleased = new Map();
  let created = false;
  let file: string | undefined;
  for (const line of diff.split('\n')) {
    if (line.startsWith('--- ')) created = line === '--- /dev/null';
    else if (line.startsWith('+++ ')) {
      file = line.startsWith('+++ b/docs/') ? line.slice('+++ b/docs/'.length) : undefined;
      if (file) changes.set(file, created ? 'page' : new Set());
    } else if (file && line.startsWith('@@ ')) {
      const lines = changes.get(file);
      const [, start, count = '1'] = line.match(/^@@ -\S+ \+(\d+)(?:,(\d+))? @@/) ?? [];
      if (lines instanceof Set) for (let n = 0; n < Number(count); n++) lines.add(Number(start) + n);
    }
  }
  return changes;
}

function readPage(file: string, source: string, prefix: string, catalog: ReturnType<typeof readCatalog>, changed: Set<number> | 'page' | undefined) {
  const { data, content } = matter(source);
  const { configFiles } = catalog;
  if (data.config !== undefined && (typeof data.config !== 'string' || !Object.hasOwn(configFiles, data.config))) {
    throw new Error(`${file}: unknown config "${data.config}" in README.md configFiles`);
  }
  const configFile = data.config === undefined ? undefined : configFiles[data.config];
  const references = data.references ?? {};
  if (typeof references !== 'object' || Array.isArray(references) ||
      Object.entries(references).some(([label, target]) => !label.trim() || typeof target !== 'string' || !target.trim())) {
    throw new Error(`${file}: references must map link labels to Markdown pages`);
  }
  const reference = file.startsWith('reference/');
  const section = (reference ? catalog.reference : catalog.sections).indexOf(data.section);
  if (section < 0) {
    throw new Error(`${file}: section "${data.section}" is not listed under ${reference ? 'reference' : 'sections'} in README.md`);
  }
  const slug = file.replace(/(^|\/)README\.md$/, '').replace(/\.md$/, '');
  // Track each block's source lines so blocks changed since the latest release can be marked.
  const unreleased = new WeakSet<Token>();
  let line = source.slice(0, source.length - content.length).split('\n').length;
  let tokens: Token[];
  try {
    tokens = new Marked({ extensions: [tabs] }).lexer(content);
  } catch (error) {
    throw new Error(`${file}: ${(error as Error).message}`);
  }
  tokens = tokens.filter(token => {
    const last = line + token.raw.trimEnd().split('\n').length - 1;
    if (changed instanceof Set && [...changed].some(n => n >= line && n <= last)) unreleased.add(token);
    line += token.raw.split('\n').length - 1;
    return token.type !== 'space';
  });
  const first = tokens[0];
  const hasTitle = first?.type === 'heading' && first.depth === 1;
  const title = hasTitle ? first.text : data.title;
  if (hasTitle) tokens.shift();
  if (!title || typeof title !== 'string') throw new Error(`${file}: start the page with a # heading`);
  if (tokens.some(t => t.type === 'heading' && t.depth === 1)) throw new Error(`${file}: use one # heading`);
  if (tokens.some(t => t.type === 'paragraph' && /^::: *tabs/.test(t.raw))) throw new Error(`${file}: close the tabs with ::: on its own line`);
  // The outline links to headings, and a heading in a hidden tab cannot be scrolled to.
  const tabGroups = tokens.filter(t => t.type === 'tabs') as unknown as TabsToken[];
  if (tabGroups.some(group => group.tabs.some(tab => tab.tokens.some(t => t.type === 'heading' && t.depth <= 3)))) {
    throw new Error(`${file}: use #### or smaller headings inside tabs`);
  }
  const link: PageLink = {
    href: slug ? `${prefix}/${slug}/` : `${prefix}/`,
    label: data.label ?? title,
    section: data.section,
    reference,
    icon: data.icon ?? 'book',
    unreleased: changed === 'page'
  };
  const rank = [reference ? 1 : 0, section, data.order ?? Infinity];
  return { file, slug, title, tokens, unreleased, link, rank, configFile, references: references as Record<string, string> };
}

function renderPage(page: ReturnType<typeof readPage>, pages: Map<string, PageLink>, images: Record<string, string>) {
  const { file, tokens, unreleased, link, title } = page;
  const headings: Heading[] = [];
  const ids = new Set<string>();
  const keyIds = new WeakMap<Tokens.TableCell, string>();
  const blocks: Block[] = [];
  const section = link.reference ? `${link.section} reference` : link.section;
  const { reference } = link;
  let current: SearchEntry = { href: link.href, section, page: link.label, heading: '', text: title, reference };
  const search = [current];
  const markdown = new Marked({
    renderer: {
      html: ({ text }) => text.replaceAll('&', '&amp;').replaceAll('<', '&lt;').replaceAll('>', '&gt;'),
      table(token) {
        const keyList = token.header[0].text === 'Key';
        const stack = keyList || (page.configFile && token.header.length === 2);
        if (keyList && page.configFile) {
          if (token.header.length !== 4 || token.header[1].text !== 'Type' || token.header[2].text !== 'Default') {
            throw new Error(`${file}: a Key table needs Key, Type, Default and description columns`);
          }
          const untyped = token.rows.find(row => !row[1].text.trim());
          if (untyped) throw new Error(`${file}: give ${untyped[0].text} a type`);
        }
        if (listsItems(token)) {
          const table = current.heading.startsWith('[') ? current.heading.replace(/^\[+|\]+$/g, '').toLowerCase() : '';
          for (const row of token.rows) {
            const item = row[0].text.replaceAll('`', '');
            // A guide can point straight to a setting in a long table, e.g. #browser.view_mode.
            // Commands and actions get a prefix so they never take a heading's anchor, e.g. #command-volume-up.
            const id = keyList
              ? table && page.configFile ? `${table}.${item.toLowerCase()}` : ''
              : `${token.header[0].text} ${item.replace(/ [<[].*$/, '')}`.toLowerCase().replace(/[^a-z0-9]+/g, '-');
            let { href } = current;
            if (/^[a-z0-9._-]+$/.test(id) && !ids.has(id)) {
              ids.add(id);
              keyIds.set(row[0], id);
              href = `${link.href}#${id}`;
            }
            search.push({ ...current, href, item, text: plainText(row.at(-1)!.text) });
          }
        }
        let html: string = Renderer.prototype.table.call(this, token);
        // Long snake_case keys and values wrap at underscores instead of mid-word.
        if (keyList) html = html.replace(/<code>[^<]*<\/code>/g, code => code.replaceAll('_', '_<wbr>'));
        return `<div class="table-scroll${stack ? ' key-list' : ''}">${html}</div>`;
      },
      tablecell(cell) {
        const id = keyIds.get(cell);
        if (!id) return Renderer.prototype.tablecell.call(this, cell);
        return `<td id="${id}">${this.parser.parseInline(cell.tokens)}</td>`;
      },
      heading({ text, tokens, depth }) {
        const name = text.replace(/`([^`]+)`|[*_]/g, '$1');
        // Keep existing anchors stable while preserving code identifiers in the outline and search.
        const base = text.replace(/[`*_]/g, '').toLowerCase().replace(/[^\p{L}\p{N}]+/gu, '-').replace(/^-|-$/g, '') || 'section';
        let id = base;
        for (let n = 2; ids.has(id); n++) id = `${base}-${n}`;
        ids.add(id);
        headings.push({ id, title: name, depth });
        return `<h${depth} id="${id}">${this.parser.parseInline(tokens)}</h${depth}>`;
      }
    }
  });

  // Relative links name source files, so a missing target fails the build; the site gets the page URL.
  function resolveTarget(href: string, type: 'image' | 'link' | 'reference') {
    const [target, fragment] = href.split('#');
    const resolved = path.join(path.dirname(file), target);
    const url = type === 'image' ? images[resolved] : pages.get(resolved)?.href;
    if (!url) throw new Error(`${file}: unknown ${type} target ${href}`);
    return fragment ? `${url}#${fragment}` : url;
  }
  const references = Object.entries(page.references).map(([label, target]) => ({
    label, href: resolveTarget(target, 'reference')
  }));
  markdown.walkTokens(tokens, function resolveLinks(token) {
    if (token.type === 'tabs') for (const tab of (token as TabsToken).tabs) markdown.walkTokens(tab.tokens, resolveLinks);
    if (token.type !== 'link' && token.type !== 'image') return;
    if (/^(https?:\/\/|mailto:|#|\/(?!\/))/i.test(token.href)) return;
    token.href = resolveTarget(token.href, token.type);
  });

  function appendHtml(out: Block[], token: Token, isUnreleased: boolean) {
    const html = markdown.parser([token]);
    const last = out.at(-1);
    if (last?.type === 'html' && last.unreleased === isUnreleased) last.html += html;
    else out.push({ type: 'html', html, unreleased: isUnreleased });
  }

  function appendBlock(out: Block[], token: Token, isUnreleased: boolean) {
    if (token.type === 'code') {
      const language = token.lang?.split(/\s+/, 1)[0].toLowerCase() ?? '';
      const grammar = Object.hasOwn(Prism.languages, language) && Prism.languages[language];
      // Even unknown fences need escaped HTML. See "code highlighting preserves source and escapes markup".
      const html = Prism.highlight(token.text, typeof grammar === 'object' ? grammar : Prism.languages.plain, language);
      out.push({ type: 'code', language, text: token.text, html, unreleased: isUnreleased });
    } else if (token.type === 'tabs') {
      const tabs = (token as TabsToken).tabs.map(({ label, tokens }) => {
        const blocks: Block[] = [];
        for (const inner of tokens) if (inner.type !== 'space') appendBlock(blocks, inner, false);
        return { label, blocks };
      });
      out.push({ type: 'tabs', tabs, unreleased: isUnreleased });
    } else {
      appendHtml(out, token, isUnreleased);
    }
  }

  const intro = tokens[0]?.type === 'paragraph' ? tokens.shift() as Tokens.Paragraph : null;
  const description = intro?.text ?? title;
  const lead = intro ? markdown.parser([intro]) : '';
  const leadUnreleased = intro ? unreleased.has(intro) : false;
  current.text += '. ' + plainText(description);

  for (const token of tokens) {
    if (token.type === 'heading') {
      const html = markdown.parser([token]);
      const heading = headings.at(-1)!;
      blocks.push({ type: 'heading', heading, html, unreleased: unreleased.has(token) });
      if (heading.depth <= 3) {
        current = { href: `${link.href}#${heading.id}`, section, page: link.label, heading: heading.title, text: '', reference };
        search.push(current);
        continue;
      }
    } else if (path.basename(file) === 'README.md' && token.type === 'list' && !token.ordered) {
      // Index pages can use a list of titled page links as a guide grid.
      const links = guideLinks(token.items, pages);
      if (links.length) blocks.push({ type: 'guides', links });
      else appendHtml(blocks, token, unreleased.has(token));
    } else {
      appendBlock(blocks, token, unreleased.has(token));
    }
    if (!listsItems(token)) current.text = `${current.text} ${plainText(token.raw)}`.trim();
  }
  return {
    title, description, file, configFile: page.configFile, references, link,
    lead, leadUnreleased, headings: headings.filter(h => h.depth <= 3), blocks, search
  };
}

function guideLinks(items: Tokens.ListItem[], pages: Map<string, PageLink>) {
  const links = [];
  for (const item of items) {
    const first = item.tokens[0];
    const inline = first.type === 'text' ? first.tokens : undefined;
    const link = inline?.[0];
    if (item.tokens.length !== 1 || inline?.length !== 1 || link?.type !== 'link' || !link.title) return [];
    const page = Array.from(pages.values()).find(page => page.href === link.href);
    if (!page) return [];
    links.push({ ...page, label: link.text, description: link.title });
  }
  return links;
}

export function buildDocs(sources: Record<string, string>, images: Record<string, string> = {}, options: {
  base?: string;
  icons?: Iterable<string>;
  unreleased?: Unreleased;
} = {}) {
  const { base = '', unreleased = new Map() } = options;
  const icons = options.icons && new Set(options.icons);
  const catalog = readCatalog(sources['README.md']);
  const pages = Object.entries(sources).map(([file, source]) => readPage(file, source, base, catalog, unreleased.get(file)))
    .sort((a, b) => a.rank[0] - b.rank[0] || a.rank[1] - b.rank[1] || a.rank[2] - b.rank[2] || a.file.localeCompare(b.file));
  const links = new Map(pages.map(page => [page.file, page.link]));
  if (new Set(pages.map(page => page.slug)).size !== pages.length) throw new Error('Duplicate documentation URL');
  if (icons) for (const { file, link } of pages) if (!icons.has(link.icon)) throw new Error(`${file}: unknown icon "${link.icon}"`);
  const navigation = [...links.values()];
  const search: SearchEntry[] = [];
  const articles = new Map(pages.map(page => {
    const { search: entries, ...article } = renderPage(page, links, images);
    search.push(...entries);
    return [page.slug, { article, navigation }];
  }));
  return { articles, search, versions: readVersions(sources['README.md']) };
}
