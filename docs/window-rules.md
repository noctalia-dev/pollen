---
section: Apps and windows
order: 10
icon: adjustments
label: Set window rules
references:
  Window rules: reference/umbriel/rules.md#windowrule
  Layer rules: reference/umbriel/rules.md#layerrule
---

# Open an app the same way every time

A window rule can send an app to a workspace, set its size or keep it out of screen recordings.

## Add a rule

Open **Settings → Windows & Workspaces → Window rules** and choose **Add rule**. To open Firefox on workspace 2, choose Firefox’s application ID from the list of open apps, enter `2` in **Workspace** and select **Save rule**. Use **Add setting** for other changes, such as window size or opacity.

If two rules change the same setting, the later one wins.

## Choose which windows match

Choose **Enter manually** to type an ID or use **matches regex** for a pattern. If there are no open apps, you can type the ID directly. **Add alternative** lets one condition match any of several values. Use **Add condition** to narrow the match, for example to windows with a specific title. A window must meet every condition. Remove the last condition to apply the rule to **All windows**.

Use **Current workspace** to apply a change while a window is on a particular workspace. A name follows the workspace between displays. A number follows its position on each display. Add **Display** to limit the rule to one screen.

## Change bars and notifications

Layer rules do the same for bars, launchers and notifications. Open **Settings → Windows & Workspaces → Layer rules** and choose **Add rule**. For example, to keep a bar out of recordings, choose its **Layer namespace**, set **Hide from screen capture** to **Yes** and select **Save rule**. You can also enter a namespace manually or use **Add condition** to match a specific layer, such as **Overlay**.
