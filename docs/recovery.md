---
section: Getting started
order: 7
icon: adjustments
label: Restart the desktop
---

# Restart the desktop

If the bar or panels stop responding, you can restart them without closing your apps.

## Restart Desktop

Run `pollen-session --restart-desktop` in a terminal to restart the bar, launcher and panels. Your apps stay open.

On systemd, you can also stop or restart `pollen-desktop.service` without closing apps you opened from Desktop. Those apps run separately until you close them or sign out.

If the desktop stops responding for about 30 seconds, Pollen offers to restart it. Choose **Wait** or press **Esc** to give it another minute. The prompt closes automatically if the desktop responds. Time asleep doesn’t count.

If Desktop stops three times within a minute, Pollen pauses automatic restarts. Choose **Restart** to try again, or **Dismiss** to leave Desktop stopped and use the command later in the same session.

To try Desktop with your plugins off, choose **Troubleshooting → Restart without plugins**. Automatic retries keep plugins off. Your saved settings stay intact. Run `pollen-session --restart-desktop` or sign in again to load your plugins.

## Review a failure report

Choose **Troubleshooting → View reports** or run `pollen-session --reports` in a terminal. You can open the viewer even when Desktop is stopped. Use the arrows to browse reports, newest first.

When available, the report shows the Desktop build ID, whether plugins were disabled at startup and the last two activities on the main thread. These activities can help narrow down where Desktop stopped responding. If you choose **Restart** after a freeze, the report also shows how long Desktop was unresponsive.

After a crash, the viewer uses `journalctl` when available to look for a matching entry in the system journal. If it finds a stack trace, **Native backtrace** shows up to 32 calls from one thread. You can reopen the viewer if the system was still processing the crash. Pollen leaves the original report unchanged and never opens a memory dump.

Choose **Copy** to copy the displayed report or **Save…** to pick a folder. Pollen saves a private text file named `pollen-desktop.txt` and adds a number if the name is taken. If the folder picker is unavailable, you can still copy the text.

Pollen filters common personal details such as home paths, network names and addresses when it creates a report and when it opens older reports. Check the text before sharing it. Apps and plugins can include personal information that the filter misses. Pollen doesn’t upload reports.

Pollen keeps the three most recent reports in `$XDG_STATE_HOME/pollen/crashes/` (usually `~/.local/state/pollen/crashes/`). Only your account can read them. The newest is `desktop-1.txt`. Each report includes exit details and up to 64 KiB from the end of that run’s log.
