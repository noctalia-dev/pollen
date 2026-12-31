# Release maintainers

Pollen release tags, including component tags, must carry a valid OpenPGP
signature from one of these maintainers. Check the full primary fingerprint.
A signing subkey bound to that primary key is also valid.

| Name   | Mail                 | OpenPGP Key ID   | OpenPGP Key Fingerprint                  | GitHub Username |
| ------ | -------------------- | ---------------- | ---------------------------------------- | --------------- |
| Ly-sec | <lysec@noctalia.dev> | 19AE90196D0BA986 | 5ED4FA03AA76CA17D2D50CEC19AE90196D0BA986 | Ly-sec          |
| Lemmy  | <lemmy@noctalia.dev> | C07C158BA51C22AA | 4F5283A4B2B96ED8FE4E3E38C07C158BA51C22AA | ItsLemmy        |

Each change to this list or the [public keys](.github/release_keys/) must
be signed by a maintainer trusted before the change. Review the initial
fingerprints independently before relying on them.

See [Release signing](CONTRIBUTING.md#release-signing) for verification
commands and how to update a key.
