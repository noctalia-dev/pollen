---
section: Personalize
order: 1
icon: bar
label: Arrange the bar
references:
  Bar placement: reference/pollen/bars.md#bar-name
  Shared appearance: reference/pollen/shell.md#shell-material
  Screen frame: reference/pollen/shell.md#shell.screen_frame.thickness
  Widget options: reference/pollen/bar-widgets.md
  Clocks: reference/pollen/bar-widgets.md#widget-clock
---

# Arrange the bar

Each small item on the bar is a widget. You can move the clock, put battery and sound together or make space by hiding items you rarely use.

## Edit widgets directly on the bar

Right-click the desktop, choose **Edit Mode**, then select **Bars** in the toolbar or click a bar. If desktop widgets are disabled, you start in **Bars**.

- Right-click where you want a widget on the bar and choose it under **Add widget**. Click the first or second half of an existing widget to insert before or after it.
- Right-click a widget and choose **Remove widget**. **Remove group** takes the whole group off the bar. To remove just one member, open the group in Settings.
- Drag a widget or group between Start, Center and End, including an empty section. The line shows where it will land. Drop outside the bar to cancel the move.
- A dimmed icon stands in for a widget that is currently hidden or empty, such as Media with nothing playing. You can move or remove it like any other. Widgets with **Enabled** turned off appear only in Settings.

**Shared layout** affects displays that share this bar’s widget list. **This display** affects only the current display. Switching desktop layouts doesn’t change the bars.

Choose **Done** or press **Esc** to save both bar and desktop changes. Choose **Cancel** to discard both.

## Add or move a widget

1. Open **Settings → Bars & Panels → Bars** and select a bar. The check mark shows which bar you’re editing. Look for **Dock** to find the bar that holds it.
2. Find **Widgets**. On a horizontal bar, **Start**, **Center** and **End** run from left to right.
3. Choose **Add widget** or drag a widget into place. The line shows where it will go. Click a widget to open its settings, then press **Esc** to return to the bar layout.

You can also middle-click a widget on the bar to open its settings directly. On a Dock icon, middle-click closes a window instead, so use a workspace label or an empty spot in the dock.

Search **Add widget** for a reading such as `RAM` or `CPU temperature`, or for `microphone`. Choose a result to add a System monitor or Volume widget with that option already selected.

Changes apply immediately. Turn off **Enabled** to hide a widget without losing its place or settings. To turn it back on, click it under **Widgets**. The reset arrow beside its name restores that instance’s settings without removing it from the bar.

Removing the last copy of a widget added in Settings or Edit Mode discards its settings. Widgets defined in configuration files are preserved.

## Change what a click does

Open the widget’s **Mouse actions** and select a click or scroll direction. Search for a desktop action or enter a command to run. Choose **No action** to disable that gesture. Reset it to follow the bar or widget default again.

If you change middle-click, you can still open the widget from **Widgets**. Some gestures belong to individual items, such as clicking a workspace to switch to it, and cannot be reassigned.

## Show two time zones

Add a second **Clock** and set its time zone to `Europe/Berlin`. Leave the first clock’s time zone empty to keep it on local time.

## Change one display

Under **Apply changes to**, choose **All displays** to change the bar or widget for every display that follows the shared value. A note under a customized option shows which display has its own value, or how many do.

Choose a display to change just that screen. For example, choose your external monitor, open **Workspaces** and turn off **Enabled** to hide it only on that monitor.

Set the clock to show seconds on one display and it still follows shared changes to its time zone. The reset arrow beside the widget’s name only resets the scope shown under **Apply changes to**.

Displays with their own settings are marked **Custom**, and each option you changed says which display it applies to. Select the reset arrow beside an option to undo one change, or the one beside the display to use the shared bar again. For a display defined in a file, the arrow beside **Bars** restores its file settings.

## Manage bars

Choose **Manage bars** to add, rename, remove or reorder a bar. **Move earlier** and **Move later** change the order on all displays. When two bars reserve space on the same edge and layer, the earlier one sits closer to the edge. Swapping the top bar and bottom dock won’t move them to different edges.

You can reorder bars and edit their settings even if you defined them in a configuration file. To rename or remove a bar or monitor entry defined in a file, edit that file.

## Keep related items together

Under **Widgets**, choose the **Group widgets** icon beside **Add widget**. Select one or more widgets and click **Group**. They keep their order and take the place of the first selected widget in the section. Drag the group by its handle to move them together.

Open the group to add widgets or reorder them. Turn on **Accordion** to show only the first widget until you move the pointer over it. Turn off the group’s **Background** to keep the widgets together without drawing a box around them.

## Style widget backgrounds

Open **Bar options → Widget backgrounds** to choose the colors, shape and spacing. Turn on **Show by default** to draw a background behind each widget. To give only the clock a background, leave that off and turn on **Appearance → Background** in the clock’s settings.

Groups show one background by default. Change just the group’s color and it still follows the bar’s shape and spacing. Select the reset arrow beside an option to follow the bar again. To give one widget a different color, put it in a group of its own.

While a widget is in a group, its own **Background** switch is hidden. Choose **Ungroup** to restore the individual settings.

## Move or hide the bar

In **Settings → Bars & Panels → Bars**, choose the **Screen edge** you want under **Bar options**. Turn on auto-hide to hide the bar when you move away. Move the pointer to that edge to bring the bar back.

Choose **Smart** to keep the bar visible on an empty workspace. To hide the [dock](dock.md) and launcher together, change auto-hide on the bottom bar.

Fullscreen apps cover the bar by default. Set **Show over fullscreen apps** to **Always** to keep it visible, or **With panels** to show it only while one of its panels is open.

Choose **Show more** under **Bar options** to change spacing, shape, fonts and widget colors. **Fit to contents** centers the bar around its widgets, as on the bottom bar. Even a short bar reserves space along the whole edge. Turn off **Reserve screen space** to let windows use that area.

## Round the bar corners

To keep a bar rounded even with square interface corners, set **Corner radius** to **Custom** under **Bar options**. Choose **Show more → Shape** to adjust each corner separately. Set a corner to 0 px to keep it square.

Choose **Automatic** on a corner to follow the bar, or on the bar to follow interface rounding. The visible curve stops growing at half the bar’s thickness.

## Join the dock to a screen frame

The dock touches the bottom edge by default. To join it to a frame, set **Settings → Bars & Panels → Screen frame → Frame thickness** and the bottom bar’s **Edge margin** to the same value, for example 8 px. The dock joins the frame without a border or shadow between them. Increase the margin by 1 px to leave a gap. Hiding the dock leaves the frame in place.

Change the opacity, blur, shadow or outline for all bars, the frame and attached panels under **Shared appearance**. **Bar options** links there too. Resetting a bar leaves these settings alone.
