import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest


class Recorder(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.env = {k: v for k, v in os.environ.items() if not k.startswith(
            ('POLLEN_DESKTOP_', 'WAYLAND_', 'DBUS_', 'DISPLAY', 'UMBRIEL_', 'XDG_'))}
        for name in ('RUNTIME_DIR', 'CONFIG_HOME', 'CACHE_HOME', 'DATA_HOME', 'STATE_HOME'):
            directory = self.root / name
            directory.mkdir(mode=0o700)
            self.env['XDG_' + name] = str(directory)
        self.socket = self.root / 'RUNTIME_DIR/desktop.sock'
        self.env.update(HOME=str(self.root), PATH=str(self.root), POLLEN_DESKTOP_SOCKET=str(self.socket))
        (self.root / 'CONFIG_HOME/user-dirs.dirs').write_text('XDG_VIDEOS_DIR="$HOME/My Videos"\n')
        self.folder = self.root / 'My Videos/Recordings'
        self.host = None

    def configure(self, settings=''):
        self.host = subprocess.Popen([host, '[recording]\n' + settings], stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, text=True, env=self.env)
        self.addCleanup(self.shutdown)
        self.wait(self.socket.exists)

    def shutdown(self):
        if not self.host.stdin.closed:
            self.host.stdin.close()
            self.assertEqual(self.host.wait(timeout=12), 0)
            self.feedback = self.host.stdout.read().splitlines()
            self.host.stdout.close()

    def install(self, mode):
        (self.root / 'mode').write_text(mode)
        program = self.root / 'gpu-screen-recorder'
        program.write_text(f'#!{sys.executable}\n' + Path(__file__).with_name('fake_recorder.py').read_text())
        program.chmod(0o700)

    def cli(self, command, *args, success=True):
        if self.host is None:
            self.configure()
        verb = command if command.startswith('replay-') else 'recording-' + command
        result = subprocess.run([msg, verb, *args], env=self.env, text=True,
                                capture_output=True, timeout=3)
        self.assertEqual(result.returncode, 0 if success else 1, result.stderr)
        return result.stdout if success else result.stderr

    def status(self):
        return json.loads(self.cli('status'))

    def wait(self, condition):
        until = time.monotonic() + 4
        while time.monotonic() < until:
            if condition():
                return
            time.sleep(0.02)
        self.fail(f'Timed out waiting for {condition}, host status {self.host.poll()}')

    def state(self, name):
        self.wait(lambda: self.status()['state'] == name)
        return self.status()

    def events(self):
        return (self.root / 'events').read_text().splitlines()

    def test_dependency_and_invalid_commands(self):
        self.assertFalse(self.status()['available'])
        self.assertIn('gpu-screen-recorder', self.cli('start', success=False))
        for command in ('stop', 'pause', 'resume', 'pause-toggle'):
            self.cli(command, success=False)
        self.install('unsupported')
        self.cli('start', 'extra', success=False)
        self.cli('start')
        self.assertIn('portal', self.state('idle')['error'])
        self.assertFalse((self.root / 'args').exists())

    def check_controls(self, backend):
        self.install(backend)
        self.cli('toggle')
        status = self.state('recording')
        self.assertTrue(status['available'])
        self.assertEqual(status['backend'], backend)
        self.cli('start', success=False)
        args = json.loads((self.root / 'args').read_text())
        file = Path(args[args.index('-o') + 1])
        self.assertEqual(file.parent, self.folder)
        self.assertEqual(file.suffix, '.mp4')
        expected = ['-w', 'portal', '-f', '60', '-c', 'mp4', '-k', 'h264', '-encoder', 'gpu', '-q', 'very_high',
                    '-fm', 'vfr', '-a', 'default_output', '-ac', 'opus', '-cursor', 'yes', '-o', str(file)]
        if backend == 'ipc':
            control = Path(args[args.index('-ipc') + 1])
            self.assertEqual(control.parent.parent, self.socket.parent)
            self.assertEqual(control.parent.stat().st_mode & 0o777, 0o700)
            expected.extend(['-ipc', str(control)])
        self.assertEqual(args, expected)
        self.wait(lambda: self.status()['elapsed_seconds'] > 0)
        self.cli('pause')
        self.cli('pause')
        paused = self.state('paused')
        if backend == 'ipc':
            time.sleep(1.05)
            self.assertEqual(paused['elapsed_seconds'], self.status()['elapsed_seconds'])
        self.cli('resume')
        self.state('recording')
        self.wait(lambda: self.status()['elapsed_seconds'] > paused['elapsed_seconds'])
        self.cli('pause-toggle')
        self.state('paused')
        self.cli('pause-toggle')
        self.state('recording')
        self.cli('toggle')
        saved = self.state('idle')
        self.assertEqual(saved['elapsed_seconds'], 0)
        self.assertEqual(saved['error'], '')
        self.assertEqual(saved['last_file'], str(file))
        self.assertEqual(file.read_text(), 'headertrailer')
        self.assertEqual(self.events(), ['pause', 'resume'] * 2 + ['stop'] if backend == 'ipc'
                         else ['SIGUSR2'] * 4 + ['SIGINT'])
        self.assertFalse(list(self.socket.parent.glob('pollen-gsr-*')))
        self.shutdown()
        self.assertIn('saved', self.feedback)

    def test_signals(self):
        self.check_controls('signals')

    def test_socket(self):
        self.check_controls('ipc')

    def test_replay(self):
        for backend in ('signals', 'ipc'):
            with self.subTest(backend=backend):
                self.install(backend)
                self.cli('replay-save', success=False)
                self.cli('replay-stop', success=False)
                self.cli('replay-start')
                status = self.state('replaying')
                self.assertEqual(status['backend'], backend)
                self.assertEqual(status['mode'], 'replay')
                self.assertEqual(status['replay_duration'], 30)
                for command in ('start', 'stop', 'pause', 'pause-toggle', 'resume', 'toggle', 'replay-start'):
                    self.cli(command, success=False)
                args = json.loads((self.root / 'args').read_text())
                self.assertEqual(args[args.index('-r') + 1], '30')
                self.assertEqual(args[args.index('-keyint') + 1], '1')
                self.assertNotIn('-replay-storage', args)
                directory = Path(args[args.index('-o') + 1])
                self.assertEqual(directory.parent, self.folder)
                self.assertEqual(directory.stat().st_mode & 0o777, 0o700)
                for _ in range(2):
                    before = self.status()['last_file']
                    self.cli('replay-save')
                    self.wait(lambda: self.status()['last_file'] != before)
                    status = self.status()
                    self.assertFalse(status['saving_replay'])
                    self.assertEqual(status['state'], 'replaying')
                    file = Path(status['last_file'])
                    self.assertEqual(file.read_text(), 'clip')
                    self.assertEqual(file.stat().st_mode & 0o777, 0o600)
                    self.assertEqual(file.parent, self.folder)
                self.cli('replay-toggle')
                self.assertEqual(self.state('idle')['last_file'], str(file))
                self.assertFalse(directory.exists())
        self.shutdown()
        self.assertEqual(len(list(self.folder.glob('Replay *.mp4'))), 4)
        self.assertEqual(self.events(), ['SIGUSR1', 'SIGUSR1', 'SIGINT', 'save', 'save', 'stop'])
        self.assertEqual(self.feedback, ['saved'] * 4)

    def test_custom_filenames_and_copy(self):
        self.install('ipc')
        self.configure("""
            filename_pattern = "Lecture %% %Y"
            replay_filename_pattern = "My clip #1"
            copy_to_clipboard = true
            container = "mkv"
        """)
        self.folder.mkdir(parents=True)
        name = time.strftime('Lecture %% %Y')
        existing = self.folder / (name + '.mkv')
        existing.write_text('keep')
        (self.folder / (name + '-1.mkv')).symlink_to(existing)
        self.cli('start')
        self.state('recording')
        self.cli('stop')
        recording = Path(self.state('idle')['last_file'])
        self.assertEqual(recording, self.folder / (name + '-2.mkv'))
        self.assertEqual(recording.read_text(), 'headertrailer')
        self.assertEqual(recording.stat().st_mode & 0o777, 0o600)
        self.assertEqual(existing.read_text(), 'keep')

        self.cli('replay-start')
        self.state('replaying')
        for suffix in ('', '-1'):
            expected = self.folder / ('My clip #1' + suffix + '.mkv')
            self.cli('replay-save')
            self.wait(lambda: self.status()['last_file'] == str(expected))
            self.assertEqual(expected.read_text(), 'clip')
        self.cli('replay-stop')
        self.state('idle')
        self.shutdown()
        self.assertEqual(self.feedback, ['saved-copy'] * 3)

    def test_invalid_filenames(self):
        self.install('ipc')
        self.configure('filename_pattern = "../elsewhere"\nreplay_filename_pattern = "clip%D"')
        for command in ('start', 'replay-start'):
            self.cli(command)
            self.assertIn('filename', self.state('idle')['error'])
        self.assertFalse((self.root / 'args').exists())
        self.assertFalse(list(self.folder.iterdir()))
        self.assertFalse((self.folder.parent / 'elsewhere.mp4').exists())

    def test_replay_picker(self):
        self.install('picker')
        self.cli('replay-toggle')
        self.wait(lambda: (self.root / 'events').exists())
        self.assertEqual(self.status()['state'], 'starting')
        self.cli('replay-save', success=False)
        self.cli('replay-stop')
        self.assertFalse(self.state('idle')['error'])
        self.assertFalse(list(self.folder.iterdir()))
        self.assertFalse(list(self.socket.parent.glob('pollen-gsr-*')))
        self.install('cancel')
        self.cli('replay-start')
        self.assertFalse(self.state('idle')['error'])
        self.shutdown()
        self.assertEqual(self.feedback, [])

    def test_replay_stop_after_save(self):
        self.install('slow-replay')
        self.configure('replay_duration = 65\ncontainer = "mkv"\nrecord_microphone = true')
        self.cli('replay-start')
        self.assertEqual(self.state('replaying')['replay_duration'], 65)
        args = json.loads((self.root / 'args').read_text())
        self.assertEqual(args[args.index('-r') + 1], '65')
        self.assertNotIn('-replay-storage', args)
        self.assertEqual(args[args.index('-a') + 1], 'default_output|default_input')
        self.cli('replay-save')
        self.cli('replay-save', success=False)
        self.cli('replay-stop')
        status = self.state('idle')
        self.assertFalse(status['error'])
        self.assertEqual(Path(status['last_file']).suffix, '.mkv')
        self.assertEqual(self.events(), ['save', 'stop'])
        self.shutdown()
        self.assertEqual(self.feedback, ['saved'])

    def test_invalid_replay_output(self):
        self.install('wrong-path')
        other = self.root / 'other.mp4'
        other.write_text('untouched')
        self.cli('replay-start')
        self.state('replaying')
        self.cli('replay-save')
        self.wait(lambda: self.status()['error'])
        self.assertEqual(other.read_text(), 'untouched')
        self.assertEqual(self.status()['last_file'], '')
        self.assertEqual(self.status()['state'], 'replaying')
        self.cli('replay-stop')
        self.state('idle')
        self.shutdown()
        self.assertEqual(self.feedback, ['failed'])

    def test_recording_excludes_replay(self):
        self.install('signals')
        self.cli('start')
        self.state('recording')
        for cmd in ('replay-save', 'replay-start', 'replay-stop', 'replay-toggle'):
            self.cli(cmd, success=False)
        self.cli('stop')
        self.assertTrue(self.state('idle')['last_file'])

    def test_shutdown_discards_replay(self):
        self.install('ipc')
        self.cli('replay-start')
        self.state('replaying')
        self.shutdown()
        self.assertEqual(self.events(), ['stop'])
        self.assertEqual(self.feedback, [])
        self.assertFalse(list(self.folder.iterdir()))
        self.assertFalse(list(self.socket.parent.glob('pollen-gsr-*')))

    def check_vp8(self, container, expected_codec):
        self.configure(f'container = "{container}"\nvideo_codec = "vp8"')
        self.install('signals')
        self.cli('start')
        self.state('recording')
        args = json.loads((self.root / 'args').read_text())
        self.assertEqual(args[args.index('-c') + 1], container)
        self.assertEqual(args[args.index('-k') + 1], expected_codec)
        self.cli('stop')
        saved = self.state('idle')
        self.assertEqual(saved['error'], '')
        self.assertEqual(Path(saved['last_file']).suffix, '.' + container)

    def test_vp8_mkv(self):
        self.check_vp8('mkv', 'vp8')

    def test_vp8_mp4_fallback(self):
        self.check_vp8('mp4', 'h264')

    def test_custom_encoding(self):
        self.configure("""
            directory = "~/Other videos"
            frame_rate = 30
            frame_rate_mode = "cfr"
            encoder = "cpu"
            video_codec = "av1"
            quality = "high"
            show_cursor = false
            record_microphone = true
            microphone_device = "alsa_input.usb-Test.analog-stereo"
            audio_codec = "aac"
            audio_bitrate = 192
        """)
        self.install('signals')
        self.cli('start')
        self.state('recording')
        self.cli('stop')
        file = Path(self.state('idle')['last_file'])
        self.assertEqual(file.parent, self.root / 'Other videos')
        self.assertEqual(json.loads((self.root / 'args').read_text()), [
            '-w', 'portal', '-f', '30', '-c', 'mp4', '-k', 'h264', '-encoder', 'cpu', '-q', 'high',
            '-fm', 'cfr', '-a', 'default_output|device:alsa_input.usb-Test.analog-stereo', '-ac', 'aac', '-ab', '192',
            '-cursor', 'no', '-o', str(file)])

    def test_default_microphone(self):
        self.configure('record_desktop_audio = false\nrecord_microphone = true')
        self.install('ipc')
        self.cli('start')
        self.state('recording')
        args = json.loads((self.root / 'args').read_text())
        self.assertEqual(args[args.index('-a') + 1], 'default_input')
        self.cli('stop')
        self.assertEqual(self.state('idle')['error'], '')

    def test_reject_device_with_track_separator(self):
        self.configure('record_microphone = true\nmicrophone_device = "mic|default_output"')
        self.install('ipc')
        self.assertIn('microphone', self.cli('start', success=False))
        self.assertFalse((self.root / 'args').exists())

    def test_silent_video(self):
        self.configure("""
            record_desktop_audio = false
            microphone_device = "saved-mic"
            audio_bitrate = 128
            video_codec = "av1"
        """)
        self.install('ipc')
        self.cli('start')
        self.state('recording')
        args = json.loads((self.root / 'args').read_text())
        self.assertEqual(args[args.index('-k') + 1], 'av1')
        for flag in ('-a', '-ac', '-ab'):
            self.assertNotIn(flag, args)
        self.cli('stop')
        self.assertEqual(self.state('idle')['error'], '')

    def test_buffered_output(self):
        self.install('buffered')
        self.cli('start')
        self.state('recording')
        self.assertEqual(next(self.folder.iterdir()).stat().st_size, 0)
        self.cli('pause')
        self.state('paused')
        self.cli('stop')
        saved = self.state('idle')
        self.assertEqual(Path(saved['last_file']).read_text(), 'headertrailer')

    def test_pending_picker(self):
        self.install('picker')
        self.cli('start')
        self.wait(lambda: (self.root / 'events').exists())
        self.cli('pause', success=False)
        self.cli('pause-toggle', success=False)
        self.assertEqual(self.status()['state'], 'starting')
        self.cli('stop')
        status = self.state('idle')
        self.assertEqual((status['last_file'], status['error']), ('', ''))
        self.assertFalse(list(self.folder.iterdir()))
        self.assertFalse(list(self.socket.parent.glob('pollen-gsr-*')))
        self.shutdown()
        self.assertEqual(self.feedback, [])

    def test_failed_or_cancelled_start(self):
        for mode in ('cancel', 'error', 'empty', 'no-encoder'):
            self.install(mode)
            self.cli('start')
            status = self.state('idle')
            self.assertEqual(bool(status['error']), mode != 'cancel')
            if mode == 'no-encoder':
                self.assertIn('codec', status['error'])
            self.assertEqual(status['last_file'], '')
            self.assertFalse(list(self.folder.iterdir()))
        self.shutdown()
        self.assertEqual(self.feedback.count('failed'), 3)

    def test_stop_with_lost_socket(self):
        self.install('lost-socket')
        self.cli('start')
        self.assertEqual(self.state('recording')['backend'], 'ipc')
        self.cli('stop')
        saved = self.state('idle')
        self.assertEqual(self.events(), ['SIGINT'])
        self.assertEqual(Path(saved['last_file']).read_text(), 'headertrailer')

    def test_pause_errors(self):
        for mode in ('bad-reply', 'timeout'):
            self.install(mode)
            self.cli('start')
            self.state('recording')
            self.cli('pause')
            self.wait(lambda: self.status()['error'])
            self.assertEqual(self.status()['state'], 'recording')
            self.cli('stop')
            self.assertEqual(self.state('idle')['error'], '')
        self.assertEqual(self.events(), ['pause', 'stop', 'pause', 'stop'])
        self.assertEqual(len(list(self.folder.glob('*.mp4'))), 2)

    def test_shutdown_finalizes_recording(self):
        self.install('picker')
        self.cli('start')
        self.wait(lambda: (self.root / 'events').exists())
        (self.root / 'accepted').touch()
        self.state('recording')
        self.shutdown()
        self.assertEqual(self.events(), ['selecting', 'stop'])
        self.assertEqual(next(self.folder.iterdir()).read_text(), 'headertrailer')
        self.assertFalse(list(self.socket.parent.glob('pollen-gsr-*')))


if __name__ == '__main__':
    host, msg = sys.argv[1:3]
    unittest.main(argv=[sys.argv[0], *sys.argv[3:]])
