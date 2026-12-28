# second window, Ctrl+W on its last tab, moving a tab by menu to a new and to the next window, by drag to a new window
menu(){ ptr $1,33 downR upR wait wait wait wait wait wait wait wait & M=$!; sleep 0.9; }
key -M ctrl -k t -m ctrl; click 400,175; key -k Return; sleep 0.5; shot
key -M ctrl -k n -m ctrl; sleep 2; shot
key -M ctrl -k w -m ctrl; sleep 1; shot
menu 140; key -k Up; key -k Up; shot; key -k Return; sleep 2; shot; wait $M
key -M ctrl -k t -m ctrl; sleep 0.5; shot
ptr 300,33 downR upR wait wait wait wait & M=$!; sleep 0.9; key -k Up; shot; key -k Return; sleep 1; shot; wait $M
key -M ctrl -M shift -k w -m shift -m ctrl; sleep 1; shot
ptr 140,33 down 150,60 300,300 400,400 wait up; sleep 2; shot
key -M ctrl -k w -m ctrl; sleep 1; shot
key -M ctrl -k w -m ctrl; sleep 1; key -M ctrl -k w -m ctrl; sleep 1; key -M ctrl -k w -m ctrl; sleep 1; shot
