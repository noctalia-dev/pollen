import { posix as path } from 'node:path';
import matter from 'gray-matter';
import { Marked, type Token, type Tokens } from 'marked';

export interface PageLink {
  href: string;
  label: string;
  program: string;
  section: string;
  icon: string;
}

export interface Heading {
  id: string;
  title: string;
  depth: number;
}

export interface SearchEntry {
  href: string;
  program: string;
  page: string;
  heading: string;
  text: string;
}

type Block =
  | { type: 'html'; html: string }
  | { type: 'code'; language: string; text: string }
  | { type: 'guides'; links: (PageLink & { description: string })[] };

function readPage(file: string, source: string, prefix: string) {
  const { data, content } = matter(source);
  const slug = file.replace(/(^|\/)README\.md$/, '').replace(/\.md$/, '');
  const tokens = new Marked().lexer(content.trim()).filter(token => token.type !== 'space');
  const first = tokens[0];
  const hasTitle = first?.type === 'heading' && first.depth === 1;
  const title = hasTitle ? first.text : data.title;
  if (hasTitle) tokens.shift();
  if (!title || typeof title !== 'string') throw new Error(`${file}: start the page with a # heading`);
  if (tokens.some(t => t.type === 'heading' && t.depth === 1)) throw new Error(`${file}: use one # heading`);
  const link: PageLink = {
    href: slug ? `${prefix}/${slug}/` : `${prefix}/`,
    label: data.label ?? title,
    program: data.program ?? 'Pollen',
    section: data.section ?? 'Documentation',
    icon: data.icon ?? 'book'
  };
  return { file, slug, title, tokens, link, order: data.order ?? Infinity };
}

function renderPage(page: ReturnType<typeof readPage>, pages: Map<string, PageLink>, images: Record<string, string>) {
  const { file, tokens, link, title } = page;
  const headings: Heading[] = [];
  const ids = new Set<string>();
  const blocks: Block[] = [];
  const search: SearchEntry[] = [{ href: link.href, program: link.program, page: link.label, heading: '', text: title }];
  const markdown = new Marked({
    renderer: {
      html: ({ text }) => text.replaceAll('&', '&amp;').replaceAll('<', '&lt;').replaceAll('>', '&gt;'),
      heading({ text, tokens, depth }) {
        const name = text.replace(/[`*_]/g, '');
        const base = name.toLowerCase().replace(/[^\p{L}\p{N}]+/gu, '-').replace(/^-|-$/g, '') || 'section';
        let id = base;
        for (let n = 2; ids.has(id); n++) id = `${base}-${n}`;
        ids.add(id);
        if (depth <= 3) headings.push({ id, title: name, depth });
        return `<h${depth} id="${id}">${this.parser.parseInline(tokens)}</h${depth}>`;
      }
    }
  });

  // Keep links useful in both a Markdown reader and the static build.
  markdown.walkTokens(tokens, token => {
    if (token.type !== 'link' && token.type !== 'image') return;
    if (/^(https?:\/\/|mailto:|#|\/(?!\/))/i.test(token.href)) return;
    const [target, fragment] = token.href.split('#');
    const resolved = path.join(path.dirname(file), target);
    const url = token.type === 'image' ? images[resolved] : pages.get(resolved)?.href;
    if (!url) throw new Error(`${file}: unknown ${token.type} target ${token.href}`);
    token.href = fragment ? `${url}#${fragment}` : url;
  });

  function appendHtml(token: Token) {
    const html = markdown.parser([token]);
    const last = blocks.at(-1);
    if (last?.type === 'html') last.html += html;
    else blocks.push({ type: 'html', html });
  }

  const intro = tokens[0]?.type === 'paragraph' ? tokens.shift() as Tokens.Paragraph : null;
  const description = intro?.text ?? title;
  const lead = intro ? markdown.parser([intro]) : '';
  search[0].text += ' ' + description;

  for (const token of tokens) {
    if (token.type === 'code') {
      blocks.push({ type: 'code', language: token.lang ?? '', text: token.text });
    } else if (file === 'README.md' && token.type === 'list' && !token.ordered) {
      // A list of titled page links on the home page doubles as a guide grid.
      const links = guideLinks(token.items, pages);
      if (links.length) blocks.push({ type: 'guides', links });
      else appendHtml(token);
    } else {
      appendHtml(token);
    }
    if (token.type === 'heading' && token.depth <= 3) {
      const heading = headings.at(-1)!;
      search.push({ href: `${link.href}#${heading.id}`, program: link.program, page: link.label, heading: heading.title, text: '' });
    } else {
      search.at(-1)!.text += ' ' + token.raw.trim();
    }
  }
  return { title, description, file, link, lead, headings, blocks, search };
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

function buildBranch(sources: Record<string, string>, images: Record<string, string>, prefix: string) {
  const pages = Object.entries(sources).map(([file, source]) => readPage(file, source, prefix))
    .sort((a, b) => a.order - b.order || a.file.localeCompare(b.file));
  const links = new Map(pages.map(page => [page.file, page.link]));
  if (new Set(pages.map(page => page.slug)).size !== pages.length) throw new Error('Duplicate documentation URL');
  const programs = Map.groupBy(links.values(), link => link.program);
  const navigation = new Map([...programs].map(([program, links]) => [
    program, [...Map.groupBy(links, link => link.section).values()].flat()
  ]));
  const search: SearchEntry[] = [];
  const articles = new Map(pages.map(page => {
    const { search: entries, ...article } = renderPage(page, links, images);
    search.push(...entries);
    return [page.slug, article];
  }));
  return { articles, navigation, search };
}

// Dev inherits shared pages and images. A file under dev/ can replace or add one.
function branches(files: Record<string, string>) {
  const release: Record<string, string> = {};
  const overrides: Record<string, string> = {};
  for (const [file, value] of Object.entries(files)) {
    if (file.startsWith('dev/')) overrides[file.slice(4)] = value;
    else release[file] = value;
  }
  return { release, dev: { ...release, ...overrides } };
}

export function buildDocs(sources: Record<string, string>, images: Record<string, string> = {}) {
  const pages = branches(sources);
  const assets = branches(images);
  const release = buildBranch(pages.release, assets.release, '');
  const dev = buildBranch(pages.dev, assets.dev, '/dev');
  const articles = new Map<string, {
    article: Omit<ReturnType<typeof renderPage>, 'search'>;
    navigation: PageLink[];
    programs: PageLink[];
    releaseHref: string;
    devHref: string;
  }>();
  for (const branch of [release, dev]) {
    const programs = [...branch.navigation.values()].map(links => links[0]);
    for (const [slug, article] of branch.articles) {
      const { program, href } = article.link;
      const key = href.slice(1).replace(/\/$/, '');
      articles.set(key, {
        article, programs,
        navigation: branch.navigation.get(program)!,
        releaseHref: release.articles.get(slug)?.link.href ?? release.navigation.get(program)?.[0].href ?? '/',
        devHref: dev.articles.get(slug)!.link.href
      });
    }
  }
  return { articles, search: [...release.search, ...dev.search] };
}
