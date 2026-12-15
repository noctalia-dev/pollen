import { Marked } from 'marked';

function createMarkdown(baseUrl?: string) {
  return new Marked({
  walkTokens(token) {
    if ((token.type === 'link' || token.type === 'image') && !/^(?:https?:|mailto:|[#/])/i.test(token.href)) {
      token.href = '#';
    }
    if (baseUrl && (token.type === 'link' || token.type === 'image')) token.href = new URL(token.href, baseUrl).href;
  },
  renderer: {
    html: ({ text }) => text.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;').replace(/"/g, '&quot;')
  }
  });
}

const markdown = createMarkdown();

export function renderMarkdown(content: string, baseUrl?: string): string {
  return (baseUrl ? createMarkdown(baseUrl) : markdown).parse(content, { async: false });
}
