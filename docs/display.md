---
section: Devices and power
order: 4
icon: monitor
label: Brightness and night light
references:
  Brightness: reference/pollen/devices.md#brightness
  Night Light: reference/pollen/devices.md#nightlight
---

# Adjust brightness and night light

Lower the brightness if the screen feels too bright. Turn on Night Light if white areas look too blue in the evening.

## Change the brightness

On **Control Center → Home**, drag the sun slider to adjust the screen showing Control Center. Click the arrow at its end to open **Displays** and adjust another screen.

If you see **Brightness unavailable**, try the display’s physical buttons. To control an external display from here, install `ddcutil` and enable **DDC/CI** in the display’s own menu. If a display misbehaves, turn off **External monitor brightness** in **Settings → Displays → Night Light & Color**.

To turn a screen back on, click the gear in **Displays** to open **Settings → Displays**. Turn on its switch under **Connected displays**, then choose **Preview** and **Keep changes**.

## Make the screen warmer at night

1. Open **Settings → System → Location & Weather** and enter your city or [set your own schedule](weather.md#choose-your-own-times).
2. In **Settings → Displays → Night Light & Color**, turn on **Night Light**. Lower **Night Temperature** for a warmer color.
3. To see the effect during the day, turn on **Always use night temperature**. Turn it off again to go back to the schedule.

The color normally changes gradually over the hour around sunrise and sunset. For accurate colors while editing a photo, switch Night Light off.

## If the controls are unavailable

Brightness and color use separate controls. A display can have a working brightness slider even if your desktop session can’t change the color temperature.
