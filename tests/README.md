# Tests

Tests that span components, such as booting a full session in a VM. Component tests live in their component.

## Login session

From the Pollen root, run the session test with a local Umbriel checkout.
It signs in through Greeter and checks authentication, Desktop recovery,
screen locking and logout.

```sh
nix build --impure --file tests/session.nix --arg umbriel ../umbriel --no-link --print-out-paths
```

Add the portal checkout to exercise the public desktop portal. The test
checks the paths returned by Open and Save, cancels and approves screenshot
requests, and reads a PipeWire frame from an approved screen share.
It uses the GTK file picker unless you also pass `--arg luciole ../luciole`.

```sh
nix build --impure --file tests/session.nix --arg umbriel ../umbriel \
  --arg portal ../xdg-desktop-portal-umbriel --arg luciole ../luciole \
  --no-link --print-out-paths
```

The printed output directory contains screenshots of the dialogs.
The portal test also saves the image returned to the app as `capture.png`.
