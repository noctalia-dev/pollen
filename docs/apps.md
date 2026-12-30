---
section: Apps and windows
order: 1
icon: apps
label: Open and pin apps
references:
  Launcher: reference/panels.md#shell-launcher
---

# Open and pin apps

The launcher can find an app even if you only remember what it does. Try typing **browser** or **music**.

## Find an app

1. Click the launcher on the bar and type a few letters.
2. Use the arrow keys to select a result. Press **Enter** to open it.
3. To see other things the app can do, right-click its name. Some browsers, for example, let you open a private window here.

Already opened the app? Type **/win** followed by part of the window title to [go back to it](windows.md).

## Keep an app handy

Right-click an app in the launcher and pin it. The next time you open the launcher, look for it under **Pinned**. In the **Simple** layout, clear the search box to see pins first.

For a desktop shortcut, right-click the app and choose **Add to Desktop**. If your icons are hidden, right-click the desktop and choose **Show Desktop Icons**.

## Choose a default app

Open **Settings → System → Default Apps & Files**. Select a row, choose an installed app and click **Set as default**. The browser setting applies to both HTTP and HTTPS links.

For other file types and link schemes, open **Choose by file type or link**. Search for an extension such as `.jpg`, a MIME type such as `image/jpeg` or a scheme such as `mailto`. The list includes types that installed apps advertise. Changing the default for JPEG leaves PNG images alone.

**Terminal emulator** sets the preference used by Pollen and apps that launch terminals through `xdg-terminal-exec`. Pollen honors an explicit `$TERMINAL` first. Some apps have their own terminal setting.

## Choose a layout

Open **Settings → Bars & Panels → Launcher** and choose a **Launcher layout**.

- Choose **Start Menu** to browse categories down the side. If you have pins, the menu opens on them.
- Choose **Simple** for a search box and a short list of results.
- Choose **Full** to switch between recent apps, favorites and the whole list.

Turn on **Category icons only** to narrow the Start Menu sidebar in both grid and list views. This also hides labels in category filters. Hover over an icon to see its name.

## Do more from the search box

Type **/** to see the available searches. Select one to fill in its shortcut. Try **/emo heart** to copy a heart emoji, or **/wall** to [choose a background](wallpaper.md).

## Use Calculator

Open **Calculator** from the launcher or run `pollen-calc`. Type an expression or use the keypad to see the result as you go. Press **Enter** or **=** to store the result as **Ans**.

If you press the wrong operator, press another to replace it. After **×** or **÷**, **−** starts a negative number.

Switch from **Basic** to **Scientific** for powers, roots, logarithms and trigonometry. Choose **Deg** (the default) for degrees or **Rad** for radians. Press **2nd** for inverse functions. Select part of a calculation to apply a function to just that part.

Each mode keeps its own expression. If Scientific is empty, it starts with your Basic expression. Paste a formula such as `sqrt(9)` in Basic and choose **Open in Scientific** to use it there. Dismiss the offer with **Esc** to keep both expressions unchanged.

For example, enter `1 ÷ 3` and press **Enter**. Multiply **Ans** by **3** to get exactly **1**. Calculator keeps the full value even when the display rounds it.

Press **Ctrl+C** to copy the selected text or, if nothing is selected, the result. Press **Esc** to clear the expression and keep **Ans**.

Use **MS** to store the current result. **M+** adds to the stored value and **M−** subtracts from it. **MR** recalls the value and **MC** clears it. Memory and **Ans** last until you close the window.

Both modes share **Ans**, memory and **History**. Open History to reuse a result. Trigonometric calculations show the angle unit used. In a narrow window, press **Esc** to return to the keypad. Only calculations you confirm with **Enter** or **=** appear in history.

Turn on **Remember history** to keep the last 100 calculations between launches. Turning it off deletes the saved copy and keeps the entries in the current window. **Clear history** removes both copies.

To match your desktop colors, select **Calculator** under **Settings → Look & Feel → App theming → [Built-in templates](colors.md#help-apps-match-the-desktop)**. Calculator updates while it’s open.
