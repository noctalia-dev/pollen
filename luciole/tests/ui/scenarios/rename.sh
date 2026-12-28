# inline rename: Tab and Shift+Tab to the next file, arrows, a name in use, Escape, the same in Grid and Columns;
# a pinned place renamed from its menu; a setting that changes the page
click 400,325; key -k F2; sleep 0.5; shot
key first; key -k Tab; sleep 1; shot
key second; key -M shift -k Tab -m shift; sleep 1; shot
key -k Down; sleep 0.6; shot
key -k Escape; sleep 0.5; shot
click 400,205; key -k F2; sleep 0.5; key -M ctrl -k a -m ctrl; key gamma; key -k Return; sleep 0.8; shot
key -k Escape; key -k Escape; key -M ctrl -k 1 -m ctrl; sleep 0.8; key -k Home; key -k F2; sleep 0.6; shot
key grid; key -k Return; sleep 1; shot
key -M ctrl -k 3 -m ctrl; sleep 1; key -k Home; key -k F2; sleep 0.6; shot
key column; key -k Return; sleep 1; shot
c z 1.2; shot
click 160,166 R; sleep 0.6; key -k Down; key -k Down; key -k Down; key -k Return; sleep 1; shot
key place; key -k Return; sleep 1; shot
c comma 1; shot
click 1033,359; key -k Escape; sleep 0.8; shot
find $F | sed "s#$F##" | sort
