import type { SearchEntry } from './content';

export interface SearchHit extends SearchEntry {
  // Why the entry matched, when its title alone does not say. Matched words are marked.
  excerpt: { text: string; marked: boolean }[];
}

const perPage = 4;
const limit = 30;
const fillers = new Set(['a', 'an', 'and', 'can', 'do', 'for', 'how', 'i', 'in', 'is', 'my', 'of', 'on', 'the', 'to', 'with']);
const alphanumeric = /[\p{L}\p{N}]/u;

// 1 for the whole text, less for a whole word or its plural, the start of a word and the inside of a word.
function closeness(text: string, word: string) {
  if (text === word) return 1;
  let best = 0;
  for (let at = text.indexOf(word); at >= 0; at = text.indexOf(word, at + 1)) {
    const starts = at === 0 || !alphanumeric.test(text[at - 1]);
    const end = at + word.length;
    const after = text[end] === 's' ? end + 1 : end;
    const ends = after === text.length || !alphanumeric.test(text[after]);
    if (starts && ends) return .9;
    if (starts) best = .7;
    else if (word.length > 2) best = Math.max(best, .3);
  }
  return best;
}

// The name alone: no brackets, placeholders or arguments.
function bareName(text: string) {
  return text.toLowerCase().replace(/ [<[].*$/, '').replace(/<[^>]*>|["[\]]/g, '').replace(/^[.\s]+|[.\s]+$/g, '');
}

// Lets "volume up" equal volume-up, and "theme mode" equal theme.mode.
function spaced(text: string) {
  return text.replace(/[^\p{L}\p{N}]+/gu, ' ').trim();
}

function wordScore(field: string, word: string, stem: string) {
  let best = closeness(field, word);
  if (stem !== word) best = Math.max(best, closeness(field, stem) * .8);
  // "wifi" also finds "Wi-Fi", and the other way around.
  if (!best && (field.includes('-') || word.includes('-'))) best = closeness(field.replaceAll('-', ''), word.replaceAll('-', '')) * .9;
  return best;
}

function excerpt(text: string, words: string[]) {
  const lower = text.toLowerCase();
  const first = Math.min(...words.map(word => lower.indexOf(word)).filter(at => at >= 0));
  let start = 0;
  if (first > 40 && first < Infinity) start = text.lastIndexOf(' ', first - 20) + 1;
  const parts = [{ text: start ? '…' : '', marked: false }];
  const end = Math.min(text.length, start + 160);
  for (let at = start; at < end;) {
    const word = words.find(word => lower.startsWith(word, at));
    const piece = text.slice(at, at + (word?.length ?? 1));
    const last = parts.at(-1)!;
    if (last.marked === !!word) last.text += piece;
    else parts.push({ text: piece, marked: !!word });
    at += piece.length;
  }
  return parts;
}

export function searchDocs(entries: SearchEntry[], query: string): SearchHit[] {
  const typed = query.toLowerCase().trim().split(/\s+/).filter(Boolean);
  if (!typed.length) return entries.filter(entry => !entry.heading && !entry.item).map(entry => ({ ...entry, excerpt: [] }));
  const meaningful = typed.filter(word => !fillers.has(word));
  const words = meaningful.length ? meaningful : typed;
  // "outputs" also finds "output".
  const stems = words.map(word => word.length > 3 && /[^s]s$/.test(word) ? word.slice(0, -1) : word);
  const phrase = spaced(words.join(' '));

  const hits = entries.flatMap(entry => {
    const heading = bareName(entry.heading);
    const page = entry.page.toLowerCase();
    const title = entry.item ? bareName(entry.item) : heading || page;
    const path = entry.item ? `${heading}.${title}` : title;
    const text = entry.text.toLowerCase();
    const section = entry.section.toLowerCase();
    // A table or page named after the query beats a setting that shares the name.
    const titleWeight = entry.item ? 8 : 10;
    // A page's own text is its title and summary, so it says more than a passing mention.
    const textWeight = entry.heading || entry.item ? 1 : 3;
    let score = 0;
    let titled = true;
    for (const [n, word] of words.entries()) {
      const stem = stems[n];
      const inTitle = wordScore(title, word, stem) * titleWeight;
      const best = Math.max(
        inTitle,
        wordScore(path, word, stem) * 4,
        wordScore(page, word, stem) * 4,
        wordScore(text, word, stem) * textWeight,
        wordScore(section, word, stem) * .5
      );
      if (!best) return [];
      if (!inTitle) titled = false;
      score += best / words.length;
    }
    if (phrase && spaced(path) === phrase) score += 20;
    // "volume up" means volume-up before mic-volume-up.
    else if (phrase && spaced(title) === phrase) score += .5;
    return [{ entry, score, titled }];
  }).sort((a, b) => b.score - a.score);

  // List a page's passing mentions only when nothing on it has a matching title, and then only the best one.
  const shown = new Map<string, number>();
  return hits.filter(({ entry, titled }) => {
    const id = `${entry.section}/${entry.page}`;
    const count = shown.get(id) ?? 0;
    if (count >= (titled ? perPage : 1)) return false;
    shown.set(id, count + 1);
    return true;
  }).slice(0, limit).map(({ entry, titled }) => ({
    ...entry, excerpt: entry.text && (entry.item || !titled) ? excerpt(entry.text, stems) : []
  }));
}
