import type { SearchEntry } from './content';

export function searchDocs(entries: SearchEntry[], query: string) {
  const words = query.toLowerCase().trim().split(/\s+/);
  if (!words[0]) return entries.filter(entry => !entry.heading);
  return entries.flatMap(entry => {
    const title = (entry.heading || entry.page).toLowerCase();
    // Rank a key's definition above passing mentions, including searches for table.key.
    if (entry.keys && words.length === 1) {
      const table = title.replace(/^\[+|\]+$/g, '');
      if (entry.keys.some(key => words[0] === key || words[0] === `${table}.${key}`)) {
        return [{ ...entry, score: 2 }];
      }
    }
    const text = `${entry.program} ${entry.page} ${entry.text}`.toLowerCase();
    if (!words.every(word => title.includes(word) || text.includes(word))) return [];
    return [{ ...entry, score: words.filter(word => title.includes(word)).length * 2 + (entry.heading ? 0 : 1) }];
  }).sort((a, b) => b.score - a.score);
}
