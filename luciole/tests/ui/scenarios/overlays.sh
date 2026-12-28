# Settings (full-page overlay) with the split view behind it, a dialog that dims the window, tooltips, sidebar focus
key -k F3; sleep 0.8; key -M ctrl -k comma -m ctrl; sleep 1; shot
click 600,300; ptr 400,33; sleep 1; shot
key -k Escape; sleep 0.8; shot
key -M ctrl -M shift -k n -m shift -m ctrl; sleep 1; shot
key -k Escape; sleep 0.8; shot
key -k F1; sleep 1; shot
key -k Escape; sleep 0.8; ptr 400,343; sleep 1.5; shot
key -k Tab; key -k Tab; key -k Tab; shot
key -k Tab; key -k Tab; key -k Tab; key -k Tab; shot
key -k Tab; key -k Tab; key -k Tab; key -k Tab; shot
ptr 1000,20 down 1010,24 up; sleep 0.3; ptr 1179,709; shot
