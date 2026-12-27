click 400,290; c c; click 400,170; key -k Return; sleep 1; c v 1.5; shot; find $F | sed "s#$F##" | sort | md5sum
c z 1.5; shot; key -M ctrl -M shift -k z -m shift -m ctrl; sleep 1.5; shot; find $F | sed "s#$F##" | sort | md5sum
key -M alt -k Up -m alt; sleep 0.8; click 400,325; c x; click 400,205; key -k Return; sleep 1; c v 1.5; shot; find $F | sed "s#$F##" | sort
c z 1.5; key -M alt -k Up -m alt; sleep 0.8; shot; find $F | sed "s#$F##" | sort | md5sum
click 400,290; c c; click 400,170; key -k Return; sleep 1; c v 1.5; shot
key -k Escape; sleep 0.5; key -M alt -k Up -m alt; sleep 0.8; click 400,325; key -k F2; sleep 0.4; key renamed; key -k Return; sleep 1; shot
c z 1.2; shot
c a; key -k F2; sleep 1; shot
key -k Escape; sleep 0.4; click 400,170; key -M alt -k Return -m alt; sleep 1; shot
key -k Escape; sleep 0.4; key -M ctrl -M shift -k n -m shift -m ctrl; sleep 0.8; key fresh; key -k Return; sleep 1; c z 1.2; shot
find $F | sed "s#$F##" | sort
