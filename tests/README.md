# Tests

From the repository root, `just test` runs all enabled Meson suites.
Component tests live in each component's `tests/` directory.

To check session startup and Greeter authentication, run
`just test debug --suite session --suite greeter`.

To check that Desktop and Settings agree on the configuration schema,
enable both components and run `just test debug --suite integration`.
