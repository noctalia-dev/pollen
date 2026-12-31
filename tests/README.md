# Tests

From the repository root, `just test` runs all enabled Meson suites.
Component tests live in each component's `tests/` directory.

To check session startup and Greeter authentication, run
`just test session greeter`.

To check that Desktop and Settings agree on the configuration schema,
enable both components and run `just test integration`.

Run `just test umbriel portal settings-umbriel-schema` with Umbriel, the portal
and Settings enabled to check the compositor and backend and compare the
Settings catalog with the built compositor. For a headless integration check:

```sh
just configure debug -Dumbriel_harness=enabled
meson compile -C build-debug umbriel harness-clients
bash umbriel/tests/harness/check.sh build-debug/umbriel/umbriel session/ipc_state
```
