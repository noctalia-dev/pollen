---
section: Devices and power
order: 1
icon: wifi
label: Connect to Wi-Fi
references:
  Network widget: reference/bar-widgets.md#widget-network
---

# Connect to Wi-Fi

Open **Control Center → Network** to see nearby networks. You can also right-click the network icon on the bar.

## Join a network

1. Turn on Wi-Fi and find the network name.
2. Click the plug button beside it.
3. If a password prompt appears above the list, enter the password and confirm. Check the connection details at the top of the panel to see which network you joined.

You can close Control Center to look up a password and return to the prompt. With NetworkManager the request expires after two minutes. If it disappears, start the connection again.

## Choose a preferred network

If your computer keeps joining the wrong network at home, click a saved network in range and raise its **Priority** above the other one. NetworkManager uses this preference when choosing where to connect automatically.

## If you can’t connect

- Check the notification for the network name and the reason the connection failed. For a rejected password, check the keyboard layout and try again.
- If the computer is sharing its connection as a hotspot, the same Wi-Fi adapter may be busy. Stop sharing before looking for nearby networks.
- For a work or school network, ask the administrator for the sign-in details and certificate settings.
