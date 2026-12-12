# Specifications

These documents define Pollen. They are binding: code follows the specs, and a change to behavior or a boundary updates the spec in the same commit.

## Reading order

1. [Product](product.md): what Pollen is, for whom, and what it is not
2. [Architecture](architecture.md): processes, ownership, communication, lifecycle
3. [Migration](migration.md): what each source project contributes
4. [Components](components/): one document per component
5. [Packages](packages.md): what ships where
6. [Repository](repository.md): layout, build, CI

## How specs change

- `proposals/`: ideas under discussion. Accepted proposals are folded into the specs and deleted.
- Every document has a `## Decisions` section: one line per settled question, with its reason. Reversing a decision means editing that line.
- Every document keeps an `## Open questions` section until it has none. A settled question moves to `## Decisions`.
