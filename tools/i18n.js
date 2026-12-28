#!/usr/bin/env node
// Sync translations with i18n.noctalia.dev. Requires Node.js 24, no packages.
//
//   POLLEN_PUSH_SECRET=... tools/i18n.js push pollen [--lang <code>] [--overwrite]
//   tools/i18n.js pull luciole
//
// --lang pushes one language, --overwrite replaces translations already on the server.

import { existsSync, readdirSync, readFileSync, renameSync, writeFileSync } from 'node:fs';
import { createInterface } from 'node:readline/promises';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';

// With `sections`, each component's keys sit under its own name: the catalogs reuse keys with different meanings.
const projects = {
  pollen: { secret: 'POLLEN_PUSH_SECRET', sections: ['desktop', 'settings', 'greeter'] },
  luciole: { secret: 'LUCIOLE_PUSH_SECRET' },
};

const root = fileURLToPath(new URL('..', import.meta.url));
const server = process.env.I18N_API_BASE ?? 'https://i18n.noctalia.dev';
const usage = `usage: tools/i18n.js push <${Object.keys(projects).join('|')}> [--lang <code>] [--overwrite]
       tools/i18n.js pull <${Object.keys(projects).join('|')}>`;

const localePattern = /^[A-Za-z0-9]+(-[A-Za-z0-9]+)*$/;
const isObject = (value) => typeof value === 'object' && value !== null && !Array.isArray(value);
const isCatalog = (value) => isObject(value)
  && Object.values(value).every((entry) => typeof entry === 'string' || isCatalog(entry));
const catalogDir = (component) => `${root}${component}/assets/translations`;

function fail(message) {
  console.error(message);
  process.exit(1);
}

async function confirm(question) {
  // stderr keeps stdout clean for pipes such as `| jq`.
  const prompt = createInterface({ input: process.stdin, output: process.stderr });
  const aborted = () => fail('\nAborted.');
  prompt.once('close', aborted);
  const answer = await prompt.question(`${question} [y/N] `);
  prompt.off('close', aborted);
  prompt.close();
  if (!/^y(es)?$/i.test(answer.trim())) {
    fail('Aborted.');
  }
}

function formatJson(body) {
  try {
    return JSON.stringify(JSON.parse(body), null, 2);
  } catch {
    return body;
  }
}

async function request(url, options) {
  const response = await fetch(url, options).catch((error) => fail(`error: ${error.cause?.message ?? error.message}`));
  const body = await response.text();
  if (!response.ok) {
    fail(`error: HTTP ${response.status}\n${formatJson(body)}`);
  }
  return body;
}

function readCatalogs(name, { sections }, lang) {
  const locales = {};
  for (const component of sections ?? [name]) {
    for (const file of readdirSync(catalogDir(component)).filter((entry) => entry.endsWith('.json'))) {
      const locale = file.slice(0, -'.json'.length);
      if (lang && locale !== lang) {
        continue;
      }
      const catalog = JSON.parse(readFileSync(`${catalogDir(component)}/${file}`, 'utf8'));
      if (sections) {
        (locales[locale] ??= {})[component] = catalog;
      } else {
        locales[locale] = catalog;
      }
    }
  }
  return locales;
}

async function push(name, project, { lang, overwrite }) {
  const secret = process.env[project.secret];
  if (!secret) {
    fail(`error: set ${project.secret} to push ${name}`);
  }
  const locales = readCatalogs(name, project, lang);
  const required = lang ?? 'en';
  if (!locales[required]) {
    fail(`error: no ${required}.json found for ${name}`);
  }
  const target = `${server}/api/projects/${name}/push${overwrite ? '?overwrite=true' : ''}`;
  await confirm(`Push ${Object.keys(locales).sort().join(', ')} to ${target}?`);
  const body = await request(target, {
    method: 'POST',
    headers: { Authorization: `Bearer ${secret}`, 'Content-Type': 'application/json' },
    body: JSON.stringify(locales),
  });
  console.log(formatJson(body));
}

// The server's keys become file names, so the whole response is checked before anything is written.
function filesToWrite(name, { sections }, body) {
  let locales;
  try {
    locales = JSON.parse(body);
  } catch {
    return null;
  }
  // Other languages may lack a section, but English is the fallback for all of them.
  if (!isObject(locales) || !isObject(locales.en) || sections?.some((component) => !Object.hasOwn(locales.en, component))) {
    return null;
  }
  const files = [];
  for (const [locale, content] of Object.entries(locales)) {
    if (!localePattern.test(locale) || !isObject(content)) {
      return null;
    }
    for (const [component, catalog] of sections ? Object.entries(content) : [[name, content]]) {
      if ((sections && !sections.includes(component)) || !isCatalog(catalog)) {
        return null;
      }
      files.push({ path: `${catalogDir(component)}/${locale}.json`, text: `${JSON.stringify(catalog, null, 2)}\n` });
    }
  }
  return files;
}

async function pull(name, project) {
  const files = filesToWrite(name, project, await request(`${server}/api/projects/${name}/pull`));
  if (!files) {
    fail('error: unexpected response, no files changed');
  }
  const changed = files.filter(({ path, text }) => !existsSync(path) || readFileSync(path, 'utf8') !== text);
  if (changed.length === 0) {
    console.log('Already up to date.');
    return;
  }
  for (const { path } of changed) {
    console.log(path.slice(root.length));
  }
  await confirm(`Overwrite ${changed.length} file(s)?`);
  for (const { path, text } of changed) {
    writeFileSync(`${path}.tmp`, text);
    renameSync(`${path}.tmp`, path);
  }
}

let args;
try {
  args = parseArgs({
    allowPositionals: true,
    options: { lang: { type: 'string' }, overwrite: { type: 'boolean' } },
  });
} catch (error) {
  fail(`error: ${error.message}\n${usage}`);
}
const { values, positionals: [command, name, ...extra] } = args;
if (!Object.hasOwn(projects, name ?? '') || extra.length > 0) {
  fail(usage);
}
if (command === 'push') {
  await push(name, projects[name], values);
} else if (command === 'pull' && Object.keys(values).length === 0) {
  await pull(name, projects[name]);
} else {
  fail(usage);
}
