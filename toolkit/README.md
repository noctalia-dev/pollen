# Toolkit

Pollen's programs share rendering, Wayland support, UI controls, image codecs, application icons and translations. See [ARCHITECTURE.md](../ARCHITECTURE.md).

## Application icons

Use `IconResolver::resolveAppIcon` for an application or window. Supply the app ID, the target size in pixels and any artwork the window provides. Pass `desktopIcon` when the caller has already selected a desktop entry, for example a pinned launcher. The result contains a file path, shared RGBA pixels or neither if no icon was found. Toolkit views can pass it to `Image::setSourceAppIcon`.

Use `app_identity::findByMetadata` when a source such as an audio stream supplies several possible identifiers. The matched entry gives the caller both the name and the icon.

| Input | Resolver method |
| --- | --- |
| App ID or literal icon name from a script | `resolveAppOrIconName` reads the published desktop entry snapshot and returns an empty path on a miss. |
| Tray item or overlay | `resolveStatusIcon` and `resolveStatusOverlay` check the item's private theme directory and the active theme. |
| Image path, URL or theme name | `resolveImage` reads local files and cached images. The caller can supply a callback to download a missing image. |

Each process selects its own theme with `IconResolver::setThemeName`. The resolver works without a running desktop or a Wayland connection. Use a separate resolver per thread and refresh the desktop entry cache on the main thread.
