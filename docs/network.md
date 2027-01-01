---
section: Devices and power
order: 1
icon: wifi
label: Connect to Wi-Fi
references:
  Network widget: reference/pollen/bar-widgets.md#widget-network
---

# Connect to Wi-Fi

Open **Control Center → Network** to see nearby networks. You can also right-click the network icon on the bar.

## Join a network

1. Turn on Wi-Fi and find the network name.
2. Click the plug button beside it.
3. If a password prompt appears above the list, enter the password and confirm. Check the connection details at the top of the panel to see which network you joined.

You can close Control Center to look up a password and return to the prompt. With NetworkManager the request expires after two minutes. If it disappears, start the connection again.

## Sign in on a public network

If a hotel, airport or café requires web sign-in, choose **Sign in** from the notification or **Control Center → Network**. Finish in your default browser, then choose **Check again** in Control Center if the prompt is still there.

Pollen relies on NetworkManager’s connectivity check. If checks are disabled or there’s no sign-in button, try opening an HTTP page in your browser to bring up the network’s sign-in page.

## Edit a saved connection

Open **Settings → Connections**, expand **Network** and select a saved Wi-Fi, Ethernet or mobile connection. NetworkManager lists saved networks even when they’re out of range.

Turn off **Connect automatically** to join only when you choose. To set a fixed address, choose **Manual** under IPv4 or IPv6 and include the prefix length, for example `192.0.2.10/24`. To use only your own DNS servers with automatic addressing, turn off **Use DNS from the network** and enter the server addresses.

Choose **Save**. Your computer may ask for administrator approval. If you cancel the prompt, your edits stay in the open editor. If Pollen can’t confirm the save, reopen the connection to check its settings before trying again.

Reconnect in **Control Center → Network** when you’re ready to use the new settings.

## Choose a preferred network

If your computer keeps joining the wrong network at home, open the saved connection you prefer and raise its **Priority** above the other one. NetworkManager uses this preference when choosing where to connect automatically.

## If you can’t connect

- Check the notification for the network name and the reason the connection failed. For a rejected password, check the keyboard layout and try again.
- If the computer is sharing its connection as a hotspot, the same Wi-Fi adapter may be busy. Stop sharing before looking for nearby networks.
- For a work or school network, ask the administrator for the sign-in details and certificate settings.
