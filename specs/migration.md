# Migration

What each source project contributes to Pollen: kept, reworked or dropped.

## Umbriel

## Noctalia shell

## Noctalia greeter

## Luciole

## xdg-desktop-portal-umbriel

## Shared library

Taken from `noctalia-shell/lib`. The copies in `noctalia-greeter`, `luciole` and `xdg-desktop-portal-umbriel` are dropped.

## Decisions

- The shared library starts from `noctalia-shell/lib`. It is the source of truth; the other copies are not merged in.
