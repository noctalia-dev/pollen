export const pollen = {
  name: 'Pollen',
  role: 'Desktop environment',
  domain: 'pollen.noctalia.dev',
  url: 'https://pollen.noctalia.dev'
} as const;

export const projects = [
  {
    id: 'shell',
    name: 'Noctalia',
    role: 'Desktop shell',
    description: 'A customizable Wayland shell with panels, an application launcher, notifications and quick settings.',
    domain: 'shell.noctalia.dev',
    url: 'https://shell.noctalia.dev',
    logo: '/favicon.svg'
  },
  {
    id: 'compositor',
    name: 'Umbriel',
    role: 'Wayland compositor',
    description: 'A compositor with scrolling, tiled and stacking layouts, per-display workspaces and window effects.',
    domain: 'compositor.noctalia.dev',
    url: 'https://compositor.noctalia.dev',
    logo: '/images/umbriel.svg'
  },
  {
    id: 'fm',
    name: 'Luciole',
    role: 'File manager',
    description: 'A native Wayland file manager with tabs, split views, grid and list layouts, and file previews.',
    domain: 'fm.noctalia.dev',
    url: 'https://fm.noctalia.dev',
    logo: '/images/luciole.svg'
  }
] as const;

export const githubUrl = 'https://github.com/noctalia-dev';
