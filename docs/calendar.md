---
section: Everyday tasks
order: 4
icon: calendar
label: See calendar events
references:
  Calendars: reference/pollen/activity.md#calendar
  Accounts: reference/pollen/activity.md#calendar-account-name
  Reminders: reference/pollen/activity.md#calendar-reminders
---

# See calendar events and reminders

Open **Control Center → Calendar** to see your month. You can read events from several calendars together. Use your calendar app to create or edit an event.

The first day of the week follows your computer’s regional settings. Changing the [menu language](settings.md#find-a-setting) alone won’t move Sunday or Monday to the first column.

## Connect a calendar

1. Open **Settings → Accounts & Calendar → Add Account**.
2. Choose a service. Keep the suggested account ID or enter one using lowercase letters, numbers and underscores. You can change the display name later.
3. Enter the details below and save. Adding an account turns on sync for all accounts.

- **Google**: choose **Save and Connect** and finish signing in through your browser. Sign-in and token refresh use Pollen’s service at `api.pollendesktop.com`.
- **iCloud**: enter your Apple Account email and an Apple app-specific password.
- **CalDAV**: enter your provider’s HTTPS address, username and app password. Pollen stores app passwords in your keyring.
- **ICS URL**: paste the subscription link. Anyone with a private link may be able to read its events, so keep it out of shared configuration files and screenshots.
- **Local (vdir)**: choose a folder with `.ics` files or subfolders for individual calendars. Local calendars also work in offline mode.

## Choose which calendars to show

After the first sync, choose **Edit** beside the account. Select the calendars you want, or use the provider defaults to follow Google’s sidebar selections or show all CalDAV or local calendars.

Check **Accounts & Calendar** for the last sync or a sign-in problem. Unlock your keyring before retrying, or reconnect a Google account to grant access again.

Removing an account from Settings leaves its events on the server or disk. If you added it in a [configuration file](reference/pollen/activity.md#calendar-account-name), remove it there instead.

## Get a reminder

Open **Settings → Accounts & Calendar → Calendar → Reminders** to choose how early alerts appear. For all-day events, enter a local time such as `09:00` or clear the time to turn off the daily summary. If alerts don’t appear, check that sync is on and [Do Not Disturb](notifications.md) is off.

## Remove duplicate events

When an invitation appears in two calendars, turn on **Merge duplicate events** in **Settings → Accounts & Calendar → Calendar → Sync**. Both calendars keep their copies.
