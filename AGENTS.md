# AI guidance

Pollen is in its specification phase. There is no code yet; the work is writing and reviewing `specs/`.

## Rules

- Read `specs/README.md` before changing anything.
- Specs describe behavior, ownership and boundaries (IPC, D-Bus, Wayland protocols, files, config keys, packages). They do not describe classes or functions.
- Never settle an open question by guessing. Add it to the document's `## Open questions` section.
- A settled question moves from `## Open questions` to `## Decisions` as one line with a one-line reason. Longer discussion stays in the proposal or pull request.
- Specs describe Pollen as it is meant to be. Do not document how the source projects used to work.
- New ideas under discussion go in `specs/proposals/`. When accepted, fold them into the specs and delete the proposal.
- The source projects live next to this repo (`../umbriel`, `../noctalia-shell`, `../noctalia-greeter`, `../luciole`, `../xdg-desktop-portal-umbriel`). Read them for research; quote facts from them with file paths. They are input, not specification.
- Keep documents short. One topic per file.
