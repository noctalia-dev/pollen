# new, close, reopen, duplicate; switch by keys and click; middle-click close; context menu and three of its commands
key -M ctrl -k t -m ctrl; click 400,175; key -k Return; sleep 0.5; shot
key -M ctrl -k t -m ctrl; key -k Escape; key -M alt -k Up -m alt; sleep 0.5; shot
key -M ctrl -k Tab -m ctrl; shot
key -M ctrl -M shift -k Tab -m shift -m ctrl; shot
key -M alt -k 2 -m alt; shot
click 140,33; shot
key -M ctrl -k w -m ctrl; shot
key -M ctrl -M shift -k t -m shift -m ctrl; shot
key -M ctrl -M shift -k d -m shift -m ctrl; shot
click 240,33 M; shot
# the harness pointer must stay alive while a menu is open: destroying it closes the menu
menu(){ ptr $1,${2:-33} downR upR wait wait wait wait wait wait wait wait wait wait wait wait & M=$!; sleep 0.9; }
menu 140; shot; key -k Escape; shot; wait $M
menu 140; key -k Down; key -k Down; key -k Return; shot; wait $M
menu 240; key -k Down; key -k Down; key -k Down; key -k Return; shot; wait $M
menu 240; key -k Down; key -k Down; key -k Down; key -k Down; key -k Return; shot; wait $M
menu 366 79; for i in 1 2 3 4 5; do key -k Down; done; shot; key -k Return; shot; wait $M
