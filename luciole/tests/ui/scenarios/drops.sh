# dragging files: onto the other pane, onto a tab, to another window
key -M ctrl -k t -m ctrl; click 400,175; key -k Return; sleep 0.5; key -k F3; sleep 0.8; shot
click 350,79; sleep 0.5; shot
( ptr 400,343 down 420,350 500,360 680,300 wait wait wait 440,79 wait wait wait 700,500 wait up ) & sleep 1.1; shot; sleep 1.6; shot; wait $!; sleep 1; shot
key -k Escape; key -k Escape; sleep 0.5; key -k F3; sleep 0.5; key -M ctrl -k n -m ctrl; sleep 2; shot
( ptr 620,217 down 640,230 660,260 500,300 150,300 wait wait 130,217 wait up ) & sleep 1.8; shot; wait $!; sleep 1; shot
