const key = 'docs-tabs';

// Tab labels the reader picked, most recent first. Every tab group shows the first one it has.
export const chosen = $state<{ labels: string[] }>({ labels: [] });

if (typeof localStorage !== 'undefined') {
  try {
    const saved = JSON.parse(localStorage.getItem(key) ?? '[]');
    if (Array.isArray(saved)) chosen.labels = saved.filter(label => typeof label === 'string');
  } catch { /* unreadable storage: start without a choice */ }
}

export function choose(label: string) {
  chosen.labels = [label, ...chosen.labels.filter(other => other !== label)].slice(0, 20);
  try { localStorage.setItem(key, JSON.stringify(chosen.labels)); } catch { /* storage unavailable: keep it for this visit */ }
}
