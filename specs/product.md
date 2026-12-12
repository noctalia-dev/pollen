# Product

## Goal

A coherent desktop environment that people can find their way around without looking anything up. Settings explain themselves. Advanced options exist but stay hidden until the user turns them on.

## Audience

Anyone curious about a fresh, good-looking desktop that works out of the box: Linux users, and people coming from Windows.

## In scope

### Session and system

- Onboarding app: language, location and units, keyboard layout, light or dark theme, wallpaper
- Settings app covering the whole desktop, monitor arrangement included
- Display manager and lock screen as one component, with a session selector
- Idle handling: dimming, auto-lock, suspend
- Session menu: lock, log out, suspend, reboot, shut down
- Polkit agent
- Printer management (CUPS front end)
- Desktop portal: screen sharing, screenshots, global shortcuts, input capture

### Shell

- Bars, multiple per output
- Dock, merged with the taskbar
- App launcher
- Control center
- Window switcher
- Notifications, OSD, system tray
- Calendar, events and reminders
- Clipboard history
- Screenshots with annotation, and a color picker
- Wallpaper with depth
- Desktop widgets and a widget editor
- Theming: palettes and color schemes, applied to other apps through templates
- Rounded screen corners
- User avatar and account details
- Weather, with alerts
- Audio, media controls (MPRIS), brightness, night light
- Power management: idle inhibit ("caffeine"), UPower front end, battery hooks
- Bluetooth
- Network: Wi-Fi including captive portals, VPN, mobile broadband
- Plugins in Luau

### Compositor (Umbriel)

- Stacking layout by default; scrolling, dwindle and master tiling when the user turns tiling on
- Workspaces, overview and window spread
- Hot corners and hot edges
- Scratchpads
- Window and layer rules
- Keybinds and submaps
- Input: keyboard, pointer, touchpad gestures, touch, tablet, lid switch
- On-screen keyboard and input methods
- Session lock
- HDR, VRR, tearing, color management
- Shaders, effects and window decorations
- XWayland, optional at build time
- Session restore through `xdg_session_management_v1`, asking on exit

### Files

- Luciole file manager
- Lumen mount daemon, with a tray item

## Maybe in scope

Wanted, but only if the effort stays small.

- Pinentry

## Out of scope

Pollen is a desktop, not a distribution or an app suite. It does not ship:

- A distribution, package manager or app store
- A terminal, text editor, browser, calculator, image viewer, video player or chat client

## Ground rules

- Pollen builds and runs without systemd.
- Pollen builds and runs without XWayland.

## Decisions

- Stacking is the default layout and tiling is opt-in. It is what newcomers, Windows users included, expect.
- The project maintains packages for Arch, Nix, Fedora and Debian. Other distributions (Gentoo, Guix, openSUSE, Void) are packaged by their communities, as they already are for the source projects.

## Open questions

- How are advanced settings revealed: one global toggle, as in Noctalia, or one per page?
- Does the desktop widget editor also edit the display manager's layout?
