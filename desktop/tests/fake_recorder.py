"""Protocol fixture installed as gpu-screen-recorder on the test's private PATH."""

import json
from pathlib import Path
import signal
import socket
import sys
import time


root = Path.home()
mode = (root / 'mode').read_text()
legacy = mode == 'signals'
if sys.argv[1:] == ['--help']:
    if mode != 'unsupported':
        print('usage: gpu-screen-recorder -w <monitor|portal>' + ('' if legacy else ' [-ipc <socket_path>]'))
    sys.exit(1)

signal.alarm(15)
args = sys.argv[1:]
file = Path(args[args.index('-o') + 1])
(root / 'args').write_text(json.dumps(args))


def event(value):
    with (root / 'events').open('a') as log:
        print(value, file=log)


def finish():
    with file.open('a') as video:
        video.write('headertrailer' if mode == 'buffered' else 'trailer')


if mode == 'cancel':
    sys.exit(60)
if mode == 'error':
    sys.exit(1)
if mode == 'no-encoder':
    sys.exit(54)
if mode == 'empty':
    sys.exit(0)

if legacy:
    signals = {signal.SIGUSR2, signal.SIGINT}
    signal.pthread_sigmask(signal.SIG_BLOCK, signals)
    file.write_text('header')
    while True:
        received = signal.sigwait(signals)
        event(received.name)
        if received == signal.SIGINT:
            finish()
            sys.exit(0)

if mode == 'lost-socket':
    signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGINT})
    file.write_text('header')
    event(signal.sigwait({signal.SIGINT}).name)
    finish()
    sys.exit(0)

control = socket.socket(socket.AF_UNIX)
control.bind(args[args.index('-ipc') + 1])
control.listen()
if mode == 'picker':
    event('selecting')
    while not (root / 'accepted').exists():
        time.sleep(0.01)

file.write_text('' if mode == 'buffered' else 'header')
while True:
    client, _ = control.accept()
    with client:
        request = json.loads(client.makefile('rb').readline())
        reply = {'id': request['id'], 'result': 'ok'}
        if request['name'] == 'stop':
            event('stop')
            finish()
            reply['data'] = str(file)
        elif request['name'] == 'set-paused' and isinstance(request['data'], bool):
            event('pause' if request['data'] else 'resume')
            if mode == 'bad-reply':
                reply['id'] += 1
            if mode == 'timeout':
                time.sleep(1.3)
                continue
        else:
            sys.exit(2)
        client.sendall((json.dumps(reply) + '\n').encode())
        if request['name'] == 'stop':
            sys.exit(0)
