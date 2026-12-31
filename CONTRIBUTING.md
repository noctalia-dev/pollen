# Contributing

Read [SCOPE.md](SCOPE.md) for what Pollen takes on and [ARCHITECTURE.md](ARCHITECTURE.md) for how its parts fit together. The repository layout is in the [README](README.md).

## Build

One Meson project builds the whole repository. Each component is a directory added to the root `meson.build`. Each program gets a feature option in `meson.options`. To build one program, use `-Dauto_features=disabled` and enable that program. The toolkit builds when an enabled program needs it or when explicitly requested with `-Dtoolkit=true`. Distribution packages build from the same source with `-Dtests=disabled`. Every installed file is tagged with the package that ships it, so a split package installs its part of one build with `meson install --tags <package>`.

`just configure && just build` builds into `build-debug/`, `just test` builds and runs the unit tests, `just lint` runs clang-tidy and `just format` runs clang-format. Unit tests live in the component they test, under its `tests/` directory. Use `TEST_CHECK()` and `TEST_NEAR()` from `toolkit/tests/test_check.h` instead of `<cassert>`/`assert()`.

Run `just run calculator`, `just run desktop` or `just run settings` from the repository root.
Running Desktop also builds Settings when enabled so it can open the matching version.
Inside `calculator/`, `desktop/` or `settings/`, use `just run` for the local app.
Add `release` or `asan` before any app arguments, as in
`just run settings release --page style`. Build and run default to `debug`.

`just install` builds and installs `release` using the configured Meson prefix.
Use `just install debug` or `just install asan` for the other modes.
Meson install options work with or without a mode. For example,
`just install --destdir "$PWD/build-release/stage"` stages the files for inspection.

On Nix, `nix develop` provides the full development shell. Use
`nix develop .#umbriel`, `nix develop .#xdg-desktop-portal-umbriel`,
`nix develop .#pollen-toolkit`, `nix develop .#pollen-desktop` or
`nix develop .#pollen-settings` to work on one component and its dependencies.
These shells use separate build directories such as `build-settings-debug/`.

## Website

One SvelteKit app in `website/` builds pollendesktop.com: the home page, blog and releases, and the docs under `/docs/`, rendered from `docs/`. It reads colors and logos from `brand/` at build time.

Blog and release feeds use `https://pollendesktop.com` as their default public origin.

## Issues and pull requests

Before writing code, start or join a [Discussion](https://github.com/noctalia-dev/pollen/discussions). Describe the problem and agree on the scope with the Pollen team. This applies to bug fixes and features alike.

| Repository access | Open and assign issues | Submit pull requests |
| --- | --- | --- |
| Triage, Write, Maintain or Admin | Yes | Directly |
| Everyone else | No | With an assigned task |

If you need an assigned task, comment on the team's open task in [Issues](https://github.com/noctalia-dev/pollen/issues) and wait for the team to assign it to you before starting work.

Open a pull request from your fork. If you have a task, put `Fixes #123` on its own line in the description, replacing `123` with your task number. Check the affected components and explain what changed and how you tested it.

If your PR requires a task and the check fails, GitHub Actions closes it with instructions. Once the assignment and reference are in place, you can reopen the PR.

## Branches and commits

Branches are named `<type>/<short-name>`, lowercase with hyphens. Types follow the commit types (`feat`, `fix`, `refactor`, `docs`, `chore`, `ci`), plus `proto/` for prototypes. Readiness is shown with draft pull requests, not branch names.

Commits follow Conventional Commits: `type(scope): summary`.

## CI

CI runs when a pull request opens, reopens or receives new commits. While the repository is private, CI also checks merged pull requests and skips direct pushes to `main`. In a public repository, the push to `main` covers the merge.

CI builds and tests affected components in parallel on Fedora 44. Changes to the toolkit also test its consumers. Changes to the Desktop configuration schema or its Settings client run their integration test. Settings also checks the schema from the in-tree Umbriel binary. The website and Nix packages have separate checks. Ordinary source changes skip Nix. A change to the development shell alone only evaluates the flake.

Nightly and manual branch runs cover the full repository and add an Arch Linux build. A component tag such as `desktop/v0.1.0` checks that component and the toolkit. A tag such as `v0.1.0` checks the whole project. Tag checks do not publish releases.

Run `just test desktop` to test one suite. The other suites are `umbriel`, `portal`, `calculator`, `settings`, `toolkit`, `session`, `greeter`, `luciole`, `pinentry` and `integration`. The integration suite needs both apps enabled. You can combine suites and test names, as in `just test session settings-model`. Put a build mode first and Meson options last, as in `just test asan desktop -v`. Use `just format-check`, `just lint` and `just lint-prose` for local checks.

## Release signing

Only [listed maintainers](MAINTAINERS.md) can sign release tags. Both project
and component tags must point directly to a commit and match its root `VERSION`.
Sign the annotated tag itself, even when the commit is already signed.

After committing `VERSION`, run these commands from the repository root.
For a component release, use `tag="desktop/v$(cat VERSION)"` or the corresponding
component name.

```sh
tag="v$(cat VERSION)"
git tag -s "$tag" -m "Pollen $tag"
python3 .github/scripts/release.py verify-tag "$tag" "$(git rev-parse HEAD)"
git push origin "refs/tags/$tag"
```

CI checks the tag against the default branch's current keys and verifier before
building the tagged source. To verify an existing tag locally, run the same
verification command from a trusted checkout of `main` with the expected commit
ID in place of `$(git rev-parse HEAD)`. Verification uses Git, GnuPG and Python 3
with a temporary offline keyring.

The separate **Verify Maintainer Changes** check runs on pull requests and
pushes to `main`, including direct pushes while the repository is private.
To change signers, update the table and the corresponding armored public keys in
`.github/release_keys/<lowercase-primary-fingerprint>.asc` together. Run
`python3 .github/scripts/release.py check-policy` and sign each policy commit
with `git commit -S` using a previously approved key. Preserve those commits
when merging. Squashing or rebasing replaces their signatures. Merge the policy
into `main` before using a new key for a release.

## Contribution rules

- Every config key, IPC name, path and identifier has exactly one canonical name. No aliases, fallback chains or migration readers for renamed keys.
- Never patch vendored code under `third_party/`.
- User-facing config changes, and behavior changes users need to know about, update `docs/` in the same commit. It is user documentation, not a changelog.
- User documentation is short. Lead with what the reader wants to do, keep paragraphs to a few sentences, and leave out what the interface already makes obvious. Pages are written for the docs site; see [website/README.md](website/README.md#documentation).
- Update [ARCHITECTURE.md](ARCHITECTURE.md) in the same commit only when a decision changes which programs or packages exist, who owns a responsibility, or how components communicate. Revise the relevant sentence or table row. A new config key, command or message on an existing interface does not by itself change the architecture.
- Code, comments, tests, documentation and commit messages describe Pollen's behavior and the protocol requirements directly, so they read on their own without knowledge of other projects.
- Tests earn their place. Add one for logic that can break without anyone noticing: parsing, state transitions, data loss, or a bug that must not come back. Do not test defaults, labels, ranges, simple wiring, or behavior another test already covers.
- Prose does not use em dashes or double hyphens as sentence punctuation.
- A commit belongs to the person who submits it. They have read and understood every line, and they answer for it in review.
- Author and `Co-authored-by` fields name people. Tools used along the way, from editors and code generators to AI assistants, are not listed as authors.

## Code structure

Reviews hold every change to these rules. New code follows them, and a change never adds a violation. Code migrated from the source projects is brought in line by dedicated refactoring commits, not as a condition on unrelated changes.

- **Components meet at declared interfaces.** Programs exchange data through Wayland protocols, IPC and D-Bus, never by reading each other's private files or state. Document public Umbriel socket commands and their command-line forms in the user docs.
- **Shared names are declared once.** A config key, IPC command, D-Bus name, socket path or protocol value used by two programs is defined in one place (`protocols/` or `toolkit/`) and referenced from there, never retyped as a literal.
- **Keep `toolkit/` generic.** It provides rendering, controls and the infrastructure they need. An unrelated app such as a file manager should be able to use it without knowing about shell features. Sharing code between two programs is not enough to put it in the toolkit. For example, the toolkit can measure text, but the desktop decides whether a Dock fits in compact or magnified mode.
- **Keep decisions with the program that owns the feature.** If another program needs the result, expose it through the owner's interface. Shared IPC definitions and clients belong in `protocols/`. No program includes another program's sources, and the toolkit depends on no program.
- **Reuse before writing.** Before adding a helper, search the program you are working in and `toolkit/` for one that already does the job, and use or extend it. A second helper doing the same thing is merged into the first.
- **Build UI with `ui::*` builders.** Construct toolkit controls through `toolkit/ui/builders.h` (or app helpers built on it, such as `settings/src/ui/ui_parts.h`) instead of raw `std::make_unique<Control>()` followed by setter chains whenever a builder exists.
- **Organize by feature.** In a program, a directory holds one feature (for example `overview/`, `launcher/`, `lock/`), with everything that feature needs, its D-Bus client included. In `toolkit/`, directories are its subsystems (`render/`, `ui/`, `wayland/`). Neither grows grab-bag directories (`utils/`, `helpers/`, `common/`). Several files sharing a name prefix are asking for their own directory.
- **One place per variant.** Adding a layout, bar widget, settings page, IPC command or config key means one declaration and its implementation. Lists, parsers and menus are generated from that declaration instead of edited by hand.
- **Types rule out invalid states.** Prefer an enum to several flags that exclude each other, an optional to a flag paired with a value, and a variant to fields that only apply to one case. Handle every case explicitly so a new one fails to compile until it is handled.
- **Small units.** A file passing roughly 1000 lines, or a struct that keeps gaining unrelated fields, is doing more than one job; split it by sub-feature. Spreading one class's methods across extra `.cpp` files does not fix that; extract a separate class or module that owns its own state and communicates through a narrow interface. New files stay under that size, and a file already over it does not grow. Generated code is exempt.
- **Short parameter lists.** Aim for at most six parameters per function. When several arguments describe one concept, group them into a meaningful value type. Do not hide unrelated arguments in a one-use struct to satisfy the limit. Externally defined signatures, such as protocol callbacks, are exempt.
- **No forwarding layers.** A function or module that only calls through to another one is removed; callers use the target.
- **Invariants live with the code.** A subtle constraint (an ordering, a workaround, a bug that must not come back) is a short comment at the code that enforces it, naming the test that pins it. There is no design-notes directory.
- **Check input where it enters.** Wayland client requests, D-Bus and IPC messages, config files, Luau plugin calls, login manager replies, command-line arguments and the environment are parsed once at the edge into valid types, then trusted inside.
  - A crash in the compositor ends the whole session, so nothing a client, plugin or config file controls may abort or trip an assertion.
  - An ignored error needs a reason it is harmless, such as best-effort cleanup. Otherwise it is returned, logged, or shown to the user.

### State colors

Let the toolkit paint interaction states. Use `ui::button` for one action and `ui::splitButton` for a main action with a separate details button. Each half responds independently and shares the selected state. Use `setSelected` for a choice. Reserve `ButtonVariant::Primary` for the main action in a view. In Settings, use `addButton` from `settings/src/ui/ui_parts.h` for buttons that add an entry to a list or section.

- Use `ui::segmented` for a row of mutually exclusive choices. The toolkit paints the track behind the options and keeps the selected option visible when another option is hovered.
- Use `addActionOverlay` for fixed cards and `ui::actionItem` for content-sized rows. Call `setChosen` when the choice changes. For custom input or recycled rows, pass the complete `ItemState` to `applyItemState` on every bind, including idle rows.
- `hovered` follows the pointer. The Enter target gets the same feedback plus a `Secondary` focus ring. Moving the pointer can highlight another row while the target keeps its ring.
- `chosen` persists through hover and press. When a checkmark alone identifies the choice, leave `chosen` out of the paint state. Use `ChoiceSurface::Decoration` when a grid paints a continuous selection behind several items.
- List direct labels and glyphs as `ItemPart`s with their resting roles. Use the returned foreground for symbolic icons. Keep full-color icons, thumbnails, swatches, badges and nested controls independent.

For new controls, use `interactionFill` on the resting fill or `interactionOverlay` over existing content. The toolkit mixes in the foreground at 10% for hover and 16% for press. `selectionFill` mixes `Primary` into `Surface` at 20%, 28% and 35% for rest, hover and press. Buttons with a surface container use their resting container as the base for this mix. These values live in `toolkit/ui/palette.cpp`. Keep them out of palettes and per-view styling.

Use alpha only when what is behind should show through: a transparent panel, a fade, or the `interactionOverlay` layer. Do not use it to get a weaker color. Mix two palette roles instead, so the result stays opaque over any content. For disabled text, icons, fills and outlines, use `disabledColor`, which mixes toward `Surface`.

## Decisions

- One repository for everything Pollen ships. The toolkit, the docs and every component exist once, and a change across components lands in one commit.
- One website app for everything on pollendesktop.com, docs included. One build, one theme, one domain for users to remember, and docs change in the same commit as the code they describe.
- noctalia.dev is the team's site and lives outside this repository. Everything this repository ships is presented on pollendesktop.com.
- The docs document `main`, with changes since the last release marked automatically, and each release keeps a frozen copy under `/docs/<version>/`. Contributors keep one copy of the docs, and users on older releases still find theirs.
- Each package except the `pollen` meta package gets one top-level directory, named after the distinctive word of the package name: `umbriel/`, `luciole/`, `desktop/` for `pollen-desktop`, `portal/` for `xdg-desktop-portal-umbriel`, `pinentry/` for `pinentry-pollen`. Each name is easy to find from the others, and the README layout maps directories to packages.
- Prototypes live on `proto/` branches until their scope and architectural decisions are settled. Changes on `main` must fit [SCOPE.md](SCOPE.md) and respect [ARCHITECTURE.md](ARCHITECTURE.md).
- Discuss open design questions in Discussions, team tasks or pull requests. Committed docs hold only what is settled.
