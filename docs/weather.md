---
section: Personalize
order: 7
icon: cloud
label: Weather and location
references:
  Forecast: reference/pollen/devices.md#weather
  Location: reference/pollen/devices.md#location
---

# Show local weather and set day and night times

Your location gives the forecast a city and tells Night Light and the automatic theme when the sun rises and sets.

## See the forecast

1. Open **Settings → System → Location & Weather**. Enter your city in **Address**, or turn on **Auto-locate (IP)** to estimate your location from your internet connection.
2. Under **Weather**, turn on the forecast and choose a **Temperature unit**.
3. Select the weather row on **Control Center → Home**. Switch between **Daily** for each day’s high (↑) and low (↓) and **Hourly** for the chance of precipitation.

Select **Feels like**, **Wind**, **Humidity** or **UV index** to see the next few hours. Wind arrows point in the direction the air moves. Select the same reading again to return to the daylight arc and moon phase.

The daylight arc tracks the time between sunrise and sunset. The Moon display estimates the illuminated fraction and the date of the next quarter, full moon or new moon. It works without a location.

To keep the temperature in view, [add Weather to the bar](bar.md).

If you see the wrong city, switch off automatic location and enter the city and region yourself. To keep the forecast but hide the place name, set [`show_location`](reference/pollen/shell.md#shell.show_location) to `false` in your configuration file.

## Choose your own times

In **Settings → System → Location & Weather**, turn on **Custom schedule**. Choose **Sunrise** for the start of your day and **Sunset** for the evening. These times take priority over the times for your city.

You can use this schedule for [Night Light](display.md) and [automatic dark mode](colors.md) even if you leave the forecast off.

## If the weather stops updating

Check your connection and [Offline Mode](privacy.md#limit-online-features). A manual schedule can still change your theme while you’re offline.
