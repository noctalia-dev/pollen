---
section: Manage files
order: 5
icon: monitor
label: Connect to a server
references:
  Network in the sidebar: reference/luciole/README.md#browser.show_network
---

# Open a shared folder on the network

Choose **Network** in Luciole’s sidebar to look for nearby servers. Open a server to see its shared folders. If you have an address, you can go straight there.

## Enter an address

1. [Connect to the network](network.md) where the folder is available.
2. Press **Ctrl + L** in Luciole and enter the address you were given, such as **smb://server/share**.
3. Press **Enter**. If prompted, sign in with the account for that server. Choose **Guest** only if the server offers it.

Luciole can also open SFTP and WebDAV addresses. [Pin the folder](places.md) if you’ll be coming back.

## Copy a file to your computer

Open the destination in a [second pane](file-tabs.md), select the remote file and copy it across. Wait for the transfer to finish before disconnecting.

If the folder looks out of date, press **F5**. If Luciole says the operation is unsupported, the system may be missing support for that type of server.
