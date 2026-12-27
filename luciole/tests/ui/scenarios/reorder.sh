# tab drag: preview, reorder, Escape during the drag, pane tabs in a split view, a tab dropped in the other pane
key -M ctrl -k t -m ctrl; click 400,175; key -k Return; sleep 0.5; key -M ctrl -k t -m ctrl; sleep 0.5; shot
ptr 140,33 down 160,33 200,34 260,34 370,34 & sleep 0.8; wait $!; sleep 0.6; shot
ptr 140,33 down 160,33 260,34 370,34 wait up; sleep 0.8; shot
( ptr 140,33 down 160,33 260,34 370,34 wait wait wait wait up ) & sleep 1.2; shot; key -k Escape; shot; wait $!; sleep 0.5; shot
key -k F3; sleep 0.8; shot
click 1000,800; ptr 400,500 down up; sleep 0.5; shot
