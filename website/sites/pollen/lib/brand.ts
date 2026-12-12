// Brand assets come from the repository's brand/ directory; Vite copies them into the build.
import palette from '../../../../brand/colors/shell/Pollen.json';
import logoUrl from '../../../../brand/logo/pollen-logo.svg?url';

const paletteFiles = import.meta.glob<string>('../../../../brand/colors/base*/pollen-*.yaml', {
  query: '?url',
  import: 'default',
  eager: true
});

export { palette, logoUrl };

export function paletteUrl(format: string, mode: string): string {
  return paletteFiles[`../../../../brand/colors/${format}/pollen-${mode}.yaml`];
}
