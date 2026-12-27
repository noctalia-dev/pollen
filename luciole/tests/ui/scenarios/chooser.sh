# FileChooser windows over the portal interface: open, then save; the answers go to the output
export "$(tr '\0' '\n' < "/proc/$(pgrep -x umbriel)/environ" | grep ^DBUS_SESSION_BUS_ADDRESS=)"
"$LUC" --file-chooser-service >> $B/log 2>&1 & sleep 1
ask(){ gdbus call --session -t 60 -d org.freedesktop.impl.portal.desktop.luciole -o /org/freedesktop/portal/desktop -m org.freedesktop.impl.portal.FileChooser.$1 /org/freedesktop/portal/desktop/request/r/$2 app '' "$3" "$4" & }
D="[$(printf '%s\0' $F | od -An -v -tu1 | tr -s ' \n' ',,' | sed 's/^,//;s/,$//;s/,/,byte /g;s/^/byte /')]"
ask OpenFile 1 'Pick one' "{'current_folder': <$D>}"; sleep 3; shot
key -k F3; key -M ctrl -k t -m ctrl; key -M ctrl -M shift -k w -m shift -m ctrl; shot
ptr 600,400; ptr 600,400 down up; sleep 0.5; shot
key -k Escape; key -k Escape; key -k Escape; sleep 1; shot
"$LUC" --file-chooser-service >> $B/log 2>&1 & sleep 1
ask SaveFile 2 'Save it' "{'current_folder': <$D>, 'current_name': <'new.txt'>}"; sleep 3; shot
key -k Return; sleep 1; shot
