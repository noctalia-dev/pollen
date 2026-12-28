click 500,170; sleep 0.4; shot
ptr 500,170 down up wait down up; sleep 1; shot
key -M alt -k Up -m alt; sleep 0.8; click 500,240 R; sleep 0.9; shot
key -k Escape; sleep 0.4; ptr 800,500 down 500,200 480,160; sleep 0.2; ptr up; shot
ptr 500,330 down 510,300 500,200 480,170 wait up; sleep 1.5; shot
c z 1.5; shot
ptr 500,230; sleep 1.8; shot
click 700,110; sleep 0.8; shot
click 700,110; sleep 0.8; shot
ptr 500,300 scrollN; sleep 0.5; shot
key -k F8; sleep 1; ptr 892,400 down 850,400 800,400 up; sleep 0.8; shot
click 400,250 M; sleep 1; shot
click 900,600 R; sleep 0.8; shot
key -k Escape; key -k F9; sleep 0.8; shot
find $F | sed "s#$F##" | sort
