ptr 700,560 down 500,400 480,330 ; sleep 0.2; ptr up; shot
ptr 380,343 down 390,330 400,260 385,215 wait up; sleep 1.5; shot
c z 1.8; shot
ptr 380,343 down 390,330 400,260 385,215; key -k Escape; ptr up; sleep 0.6; shot
ptr 660,118 down 690,118 720,118 up; sleep 0.8; shot
c 1; ptr 420,200 down 430,210 700,200 wait up; sleep 1.3; shot
c 3 1; ptr 400,170 down up down up; sleep 1; shot
key -k F3; sleep 1; c 2; shot
c 1; key -k space; sleep 1; shot
find $F | sed "s#$F##" | sort
