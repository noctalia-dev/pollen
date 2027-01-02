---
section: Everyday tasks
order: 5
icon: lock
label: Lock or sign out
references:
  Idle timers: reference/pollen/session.md#idle
  Session menu: reference/pollen/session.md#shell-session
---

# Lock, suspend or sign out

Open Control Center and choose the power button. Save your work before signing out, restarting or shutting down.

Use the arrow keys to choose an action and press **Enter**, or press the shortcut shown on its button. If a countdown starts, press **Esc** to stop it. Choose the same action again to run it immediately.

## Sign in to Pollen

Choose **Pollen** on the login screen to start the desktop and save compositor settings. **Umbriel** starts the compositor on its own.

You can start Pollen from your current display manager. To use Pollen’s sign-in screen at boot, install Pollen Greeter with `pollen-login` and a matching version of Umbriel.

In Pollen Greeter, type your password and press **Enter** or choose **Log in**. If your account isn’t listed, choose **Other user**, enter your username and follow the prompts.

Click your name or photo to switch accounts. Click the session name to switch desktops. Pollen remembers the last session you signed in to for each listed account. **Other user** uses the computer’s default and doesn’t remember your choice.

On multiple displays, you can sign in or unlock from any screen. Click the password field on another screen to continue typing there. Only the active screen shows password feedback.

The login screen uses the same colors and wallpaper for every account. Once you sign in, the lock screen uses your desktop appearance.

If you switch to a text console while signing in with Pollen’s login manager, it cancels the attempt. Switch back to the login terminal to try again. The default is **Ctrl + Alt + F1**, but your administrator can reserve a different terminal.

### Unlock a keyring at login

Pollen Login can unlock GNOME Keyring, KDE Wallet or oo7 when you sign in with your password. The keyring password must match your account password. Choose the provider for the computer in the [greeter configuration](https://github.com/noctalia-dev/pollen/blob/main/greeter/README.md#unlock-a-keyring-at-login) or the [NixOS module](install-nixos.md#unlock-a-keyring-at-login).

### Use a fingerprint

If your administrator allows either a password or a fingerprint, you can scan your finger while the password field is open. If a scan fails, keep typing. **Cancel** or **Esc** stops all attempts.

Some computers require both methods. Follow each prompt in order. If you sign in with a fingerprint alone, your keyring may still ask for its password.

### Sign in or unlock with your face

If your administrator has enabled face sign-in, choose your account in Pollen Login and look at the camera. If your account is already selected, move the pointer or press a key to start the camera. For **Other user**, enter your username first.

Face unlock is a separate setting. On the lock screen, the camera starts when the display wakes, the computer resumes or you use the keyboard or pointer.

You can keep typing your password or use a fingerprint while the camera scans. A face match can still sign you in while you type. A failed scan leaves your typing in place.

To skip the camera for a selected account in Pollen Login, press **Esc** before typing your password. To scan again, press **Esc** and choose your account or **Unlock**. If you sign in with your face, your keyring may still ask for its password.

### First sign-in

Pollen offers setup the first time you sign in with a new profile. Choose your language, keyboard layout, location, temperature unit, color mode and wallpaper. Location is optional. **Find my location** uses your IP address to estimate your city.

**Appearance** shows installed wallpapers and images from your configured wallpaper folders. To pick an image from Pictures or another folder, use **Choose image**.

**Finish** applies your choices. **Skip setup** discards them. Both dismiss setup for future sign-ins. Close the window to discard your changes and try again next time.

To run setup again, use `pollen-settings --welcome`.

## Approve a system change

When an app asks for permission, check the action in the prompt. If you didn’t request it, choose **Cancel** or press **Esc**.

Some changes require an administrator. **Authenticate as** shows whose password to enter. Enter the password and choose **Authenticate**.

Locking the screen cancels pending requests. Pollen declines new requests while the screen is locked. To continue, unlock the screen and try the action again in the app.

## Respond to GnuPG prompts

**Pollen Pinentry** is an optional Wayland prompt for your GnuPG passphrase when you sign or decrypt files. Switching prompts affects your account across desktops.

Install `pinentry-pollen`. Run `command -v pinentry-pollen` in a terminal to find its path.

Open or create `~/.gnupg/gpg-agent.conf`. Add the following line using the path you found. If you already have a `pinentry-program` line, save a copy before replacing it.

```
pinentry-program /usr/bin/pinentry-pollen
```

Run `gpgconf --reload gpg-agent` to apply the change.

The prompt follows your desktop colors and uses Luciole’s default dark palette when Pollen Desktop is unavailable.

Type your passphrase directly. You can’t paste or reveal it. Press **Esc** to cancel an unexpected request. If the prompt closes when you switch windows or lock the screen, try again in the app.

**To switch back**, restore the previous line or remove the one you added. Run `gpgconf --reload gpg-agent` again.

## Leave your work open

- Press **Super + Ctrl + L** or choose **Lock** if you’re stepping away. Your apps keep running. Sign back in with your own account.
- Choose **Lock & Suspend** to put the computer to sleep only after it locks.
- Choose **Suspend** to follow **Lock before suspend** in **Settings → Power & Security → Power & Idle**. It’s on by default.

If Pollen can’t confirm a required lock within five seconds, it cancels the suspend request. If locking fails, don’t leave the computer unattended. Check that Greeter and a matching version of Umbriel are installed.

To lock the screen when you’ve been away for a while, open **Settings → Power & Security → Power & Idle**. Turn on **Lock automatically** and choose how long to wait. Turning the display off is a separate action.

In **Settings → Power & Security → Login Screen**, choose a **Preferred display** for typing your password. Pollen uses the first active display if you choose **Automatic** or your preferred display is disconnected. Every screen shows the prompt. Click another one to type there instead. Turn on **Match desktop appearance** to use the same preference at sign-in.

The lock screen clears unfinished answers after a minute of inactivity or when all displays turn off. When you return, move the pointer or press **Enter** if you see only the **Unlock** button.

## End your session

Choose **Log out** to return to the login screen, **Reboot** to restart the computer or **Shut down** to turn it off.

If an action is missing, check which buttons are enabled in **Settings → Power & Security → Power & Idle → Session panel**. You can also type **/session** in the launcher to see the available actions.
