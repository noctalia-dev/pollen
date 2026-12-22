---
section: Everyday tasks
order: 4
icon: calendar
label: See calendar events
references:
  Calendars: reference/activity.md#calendar
  Accounts: reference/activity.md#calendar-account-name
  Reminders: reference/activity.md#calendar-reminders
---

# See calendar events and reminders

Open **Control Center → Calendar** to see your month. You can read events from several calendars together. Use your calendar app to create or edit an event.

The first day of the week follows your computer’s regional settings. Changing the [menu language](settings.md#find-a-setting) alone won’t move Sunday or Monday to the first column.

## Connect a calendar

1. Open **Settings → Calendar → Accounts → Add Account**.
2. Pick the service you use. Give the account a short name such as **work** or **home**. Use lowercase letters, numbers and underscores.
3. For **Google**, choose **Save and Connect** and finish signing in through your browser. For **iCloud** or **CalDAV**, enter the account details and an app password from your provider. For **ICS URL**, paste the subscription link.
4. Save the account if prompted. Return to **Accounts** to check when it last synced.

For calendars already on your computer, choose **Local (vdir)** and select the folder containing the events.

## Get a reminder

Open **Settings → Calendar → Reminders** and turn on reminders. If you’re expecting an alert, check that the event has a reminder in the original calendar and that [Do Not Disturb](notifications.md) is off.

## Remove duplicate events

When an invitation appears in two calendars, set `dedupe_events` to `true` under [`[calendar]`](reference/activity.md#calendar) in your configuration file. Both calendars keep their copies.
