# split on, focus by click and key, divider by drag, Escape and keys, preview edge by drag and Escape, mouse back, split off
key -k F3; sleep 0.8; shot
click 400,500; shot
key -k F6; shot
key -k F6; shot
ptr 587,400 down 600,400 640,400 660,400 wait up; sleep 0.5; shot
( ptr 660,400 down 640,400 560,400 520,400 wait wait wait wait up ) & sleep 1.2; shot; key -k Escape; shot; wait $!; sleep 0.5; shot
ptr 859,400 down 840,400 800,400 780,400 wait up; sleep 0.8; shot
( ptr 780,400 down 820,400 900,400 wait wait wait wait up ) & sleep 1.2; shot; key -k Escape; shot; wait $!; sleep 0.5; shot
key -k F8; sleep 0.8; ptr 1000,300; shot
ptr 900,175 down up down up; sleep 1; shot
ptr 400,500 down up; sleep 0.5; shot
ptr 1000,600 downB upB; sleep 1; shot
key -k F3; sleep 0.8; shot
key -k F3; sleep 0.8; key -M ctrl -M alt -k w -m alt -m ctrl; sleep 0.8; shot
