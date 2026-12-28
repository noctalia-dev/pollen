for i in $(seq -w 1 80); do echo $i > $F/many$i.txt; done; sleep 2
shot
ptr 700,400; sleep 0.5; ptr 710,410; sleep 0.5; shot
ptr 700,400 scroll5; shot
ptr 866,300; sleep 0.8; shot
key -k F8; sleep 0.9; ptr 1174,300; sleep 0.8; shot
key -M ctrl -k 1 -m ctrl; sleep 0.8; ptr 900,400 scroll3; shot
key -M ctrl -k 3 -m ctrl; sleep 1; ptr 500,400 scroll3; shot
key -M ctrl -k 2 -m ctrl; sleep 0.8; key -k Home; key -k Down; ptr 1173,250; sleep 0.8; shot
ptr 1173,250 down 1173,400 1173,500 up; sleep 0.6; shot
key -k F3; sleep 1.2; shot
for i in $(seq -w 1 80); do echo $i > $F/many$i.txt; done; sleep 2
ptr 854,190 down 854,260 854,400 up; sleep 0.8; shot
click 854,640; sleep 0.8; shot
key -k F8; sleep 0.9; key -M ctrl -k 1 -m ctrl; sleep 0.8; ptr 1173,600 down 1173,400 1173,130 up; sleep 0.8; shot
