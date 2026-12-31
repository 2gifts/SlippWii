"""The capture card on the Wii's video output: which one, and how ffmpeg reads it.

Two cards have been used, and a capture says which one made it (capture.json beside capture.mkv), because the
decoder reads each differently:

- gv-usb2 (I-O DATA GV-USB2, from 2026-12-13): every field. 720x480 YUY2 at 59.94 pictures a second, uncompressed
  over USB. Each picture is a weave of the newest field and the one before, so exactly one field is new in every
  picture, the even and the odd rows in turn (checked on the Wii's 480i: 0 breaks in 1194 pictures). A break in
  that alternation is a field lost or doubled by the card. Kept lossless (x264 at qp 0, about a fifth of one core).
- av2usb ("AV TO USB2.0", to 2026-12-12): 720x480 MJPEG at 25 pictures a second, one field in two refreshes and
  every sixth of those dropped. Copied as the card sends it.

The card is found by its DirectShow name (`--capture-card auto`, the default, takes the first one plugged in, the
GV-USB2 first), or named. ffmpeg's `-list_devices true -f dshow -i dummy` lists what is plugged in.
"""
import json
import shutil
import subprocess
from pathlib import Path

FFMPEG = shutil.which('ffmpeg') or str(next(Path.home().glob(
    'AppData/Local/Microsoft/WinGet/Packages/Gyan.FFmpeg*/ffmpeg-*/bin/ffmpeg.exe')))

CARDS = {
    'gv-usb2': {
        'device': 'GV-USB2, Analog Capture',
        'size': '720x480', 'rate': '60000/1001', 'fields_per_picture': 'one new field a picture, even and odd in turn',
        # (its crossbar: input 0 is the composite jack, 1 S-Video; pinned so a driver default can't change it)
        'input': ['-pixel_format', 'yuyv422', '-crossbar_video_input_pin_number', '0'],
        'output': ['-c:v', 'libx264', '-qp', '0', '-preset', 'ultrafast', '-tune', 'zerolatency',
                   '-pix_fmt', 'yuv422p'],
    },
    'av2usb': {
        'device': 'AV TO USB2.0',
        'size': '720x480', 'rate': '25', 'fields_per_picture': 'one field in two refreshes, every sixth dropped',
        'input': ['-vcodec', 'mjpeg'],
        'output': ['-c', 'copy'],
    },
}


def plugged_in():
    """The DirectShow video devices ffmpeg sees now."""
    r = subprocess.run([FFMPEG, '-hide_banner', '-list_devices', 'true', '-f', 'dshow', '-i', 'dummy'],
                       capture_output=True, text=True, errors='replace')
    return [line.split('"')[1] for line in r.stderr.splitlines() if '(video)' in line or '(audio, video)' in line]


def pick(name='auto'):
    """The card's settings by name, or the first card plugged in for 'auto'. Exits with what is plugged in if none."""
    if name != 'auto':
        return name, CARDS[name]
    seen = plugged_in()
    for key, card in CARDS.items():
        if card['device'] in seen:
            return key, card
    raise SystemExit(f'no capture card plugged in (DirectShow video devices: {seen or "none"})')


def input_args(card, buffer='200M'):
    """ffmpeg's arguments to open the card."""
    return ['-f', 'dshow', '-rtbufsize', buffer, *card['input'], '-video_size', card['size'],
            '-framerate', card['rate'], '-i', f'video={card["device"]}']


def record_cmd(name, card, out):
    """The command that records the card to `out` (a .mkv) until it is told to stop (stop())."""
    return [FFMPEG, '-y', '-hide_banner', *input_args(card), *card['output'], str(out)]


def write_info(name, card, out):
    """capture.json beside the video: which card made it, so the decoder reads it the right way."""
    Path(out).with_suffix('.json').write_text(json.dumps(
        {'card': name, 'device': card['device'], 'size': card['size'], 'rate': card['rate'],
         'fields_per_picture': card['fields_per_picture'], 'encoding': ' '.join(card['output'])}, indent=1))


def info(video):
    """The card that made a capture (capture.json); the old card for captures from before the file existed."""
    p = Path(video).with_suffix('.json')
    return json.loads(p.read_text()) if p.exists() else {'card': 'av2usb', **CARDS['av2usb']}


def stop(proc, timeout=15):
    """Ends a recording so the file is whole: 'q' on ffmpeg's input, then a kill if it doesn't stop.
    (A kill alone leaves an x264 .mkv without its index and loses the pictures still in the encoder.)"""
    if proc.poll() is not None:
        return
    try:
        proc.stdin.write(b'q')
        proc.stdin.flush()
        proc.wait(timeout=timeout)
    except (OSError, ValueError, AttributeError, subprocess.TimeoutExpired):
        proc.terminate()


def still_cmd(card, out, *after):
    """The command for pictures to PNG files: `after` holds ffmpeg's output options (frames, fps filter, length).
    The card's first pictures after it opens are black (the GV-USB2's first 5, 12-13), so the first 15 are skipped."""
    after = list(after)
    skip = 'select=gte(n\\,15)'
    if '-vf' in after:
        k = after.index('-vf') + 1
        after[k] = f'{skip},{after[k]}'
    else:
        after = ['-vf', skip, *after]
    return [FFMPEG, '-y', '-loglevel', 'error', *input_args(card, '100M'), *after, str(out)]
