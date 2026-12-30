#!/usr/bin/env python3
"""Tests Pivuan Player (apps/pivuan-player) on this computer: a pretend mpv notes what it is told and says what mpv would say.
No sound, no phone. Pictures go to out/player-*.png. Needs Xvfb, in the system or unpacked in out/host/x."""
import atexit, json, os, pathlib, shutil, subprocess, sys, tempfile, time

root = pathlib.Path(__file__).resolve().parent.parent
out, work = root / 'out', pathlib.Path(tempfile.mkdtemp(prefix='player-'))
children = []
atexit.register(lambda: [c.terminate() for c in reversed(children)] and shutil.rmtree(work, ignore_errors=True))


def start(*args, **more):
    children.append(subprocess.Popen([str(a) for a in args], **more))
    return children[-1]


number, tell = os.pipe()
start(shutil.which('Xvfb') or out / 'host/x/usr/bin/Xvfb', '-displayfd', tell, '-screen', '0', '1080x2300x24', '-dpi', '260', stderr=subprocess.DEVNULL, pass_fds=[tell])
os.environ.update(DISPLAY=':' + os.read(number, 20).decode().strip(), HOME=str(work), XDG_DATA_HOME=str(work / 'd'), XDG_CONFIG_HOME=str(work / 'c'), LC_ALL='C.UTF-8',
                  DBUS_SESSION_BUS_ADDRESS=f'unix:path={work}/bus', GTK_MODULES='gail:atk-bridge', NO_AT_BRIDGE='0', GDK_BACKEND='x11', GDK_DPI_SCALE='2.7', PATH=f'{work}:' + os.environ['PATH'])
for n in ('WAYLAND_DISPLAY', 'AT_SPI_BUS_ADDRESS', 'XDG_MUSIC_DIR'):
    os.environ.pop(n, None)
start('dbus-daemon', '--session', f'--address=unix:path={work}/bus', '--nofork', stderr=subprocess.DEVNULL)
time.sleep(1)
# mpv: files with "bad" in the name cannot be played, those with "film" have a picture, each lasts 100 seconds.
(work / 'mpv').write_text(f'''#!{sys.executable}
import json, os, socket, sys
fd = next(int(a.split('fd://')[1]) for a in sys.argv if 'fd://' in a)
s = socket.socket(fileno=fd); files = []; at = -1; vals = {{}}; log = open({str(work / 'told')!r}, 'a')
def say(**w): s.sendall(json.dumps(w).encode() + b"\\n")
def prop(n, v): vals[n] = v; say(event='property-change', id=1, name=n, data=v)
def go(i):
    global at
    at = i
    if not 0 <= i < len(files):
        for n in ('path', 'duration', 'time-pos', 'current-tracks/video'): prop(n, None)
        prop('idle-active', True); return
    f = files[i]; say(event='start-file'); prop('idle-active', False); prop('path', f); prop('playlist-pos', i)
    if 'bad' in f: say(event='end-file', reason='error'); return go(i + 1)
    prop('media-title', os.path.basename(f)); prop('duration', 100.0); prop('time-pos', 0.0)
    film = 'film' in f; prop('current-tracks/video', dict(id=1, albumart=False, image=False) if film else None)
    prop('video-params/aspect', 1.78 if film else None); say(event='file-loaded')
for line in s.makefile():
    c = json.loads(line)['command']; log.write(json.dumps(c) + '\\n'); log.flush()
    if c[0] == 'quit': break
    if c[0] == 'observe_property' and c[2] == 'idle-active': prop('idle-active', True)
    if c[0] == 'stop': files = []; go(-1)
    if c[0] == 'loadfile': files.append(c[1]); prop('playlist-count', len(files))
    if c[:2] == ['set_property', 'playlist-pos']: go(c[2])
    if c[:2] == ['set_property', 'pause']: prop('pause', c[2])
    if c == ['cycle', 'pause']: prop('pause', not vals.get('pause'))
    if c[0] == 'seek': prop('time-pos', max(0, c[1] + (vals['time-pos'] if c[2] == 'relative' else 0)))
    if c[0] == 'playlist-next': go(at + 1)
    if c[0] == 'playlist-prev': go(at - 1)
''')
(work / 'mpv').chmod(0o755)
told = lambda: [json.loads(x) for x in (work / 'told').read_text().splitlines() if 'observe' not in x]  # noqa: E731
for f in ('Music/B side/second.mp3', 'Music/A side/first.ogg', 'Music/A side/-bad one.mp3', 'Music/notes.txt', 'Music/.hidden.mp3', 'Videos/a film.mp4', 'Downloads/http:tricky film.webm'):
    (work / f).parent.mkdir(parents=True, exist_ok=True)
    (work / f).write_bytes(b'x')

import gi  # noqa: E402
gi.require_version('Atspi', '2.0'); gi.require_version('Gdk', '3.0')
from gi.repository import Atspi, Gdk, Gio, GLib  # noqa: E402

wishes = []
face = Gio.DBusNodeInfo.new_for_xml("<node><interface name='org.freedesktop.ScreenSaver'><method name='Inhibit'><arg type='s' direction='in'/><arg type='s' direction='in'/>"
                                    "<arg type='u' direction='out'/></method><method name='UnInhibit'><arg type='u' direction='in'/></method></interface></node>").interfaces[0]
bus = Gio.bus_get_sync(Gio.BusType.SESSION)
bus.set_exit_on_close(False)
bus.register_object('/org/freedesktop/ScreenSaver', face, lambda c, s, p, i, m, a, call: (wishes.append(m), call.return_value(GLib.Variant('(u)', (7,)) if m == 'Inhibit' else None))[0], None, None)
Gio.bus_own_name_on_connection(bus, 'org.freedesktop.ScreenSaver', 0, None, None)


def turn(seconds=.05):
    end = time.time() + seconds
    while time.time() < end:
        GLib.MainContext.default().iteration(False) or time.sleep(.005)


def look(role, name, node=None):
    if node is None:
        return next((f for i in range(Atspi.get_desktop(0).get_child_count()) if (f := look(role, name, Atspi.get_desktop(0).get_child_at_index(i)))), None)
    try:
        if node.get_role_name() == role and node.get_name() == name and node.get_state_set().contains(Atspi.StateType.SHOWING):
            return node
        return next((f for i in range(node.get_child_count()) if (c := node.get_child_at_index(i)) and (f := look(role, name, c))), None)
    except GLib.Error:
        return None


def ui(role, name, wait=6):
    end = time.time() + wait
    while not (w := look(role, name)) and time.time() < end:
        turn()
    return w


def press(name, role='button'):
    w = ui(role, name) or ui('push button', name, 1)
    assert w, 'no button ' + name
    if role == 'label':
        r = w.get_extents(Atspi.CoordType.SCREEN)
        Atspi.generate_mouse_event(r.x + 5, r.y + r.height // 2, 'b1c')
    else:
        w.get_action_iface().do_action(0)
    turn(.4)


def check(what, true):
    print('ok   ' if true else 'FAIL ', what, flush=True)
    if not true:
        picture('fail')
        print(told()[-8:])
        sys.exit(1)


def picture(name):
    w = Gdk.get_default_root_window()
    Gdk.pixbuf_get_from_window(w, 0, 0, w.get_width(), w.get_height()).savev(str(out / f'player-{name}.png'), 'png', [], [])


app = start(sys.executable, root / 'apps/pivuan-player/pivuan-player')
check('it lists the music by folder', ui('label', 'first', 15) and ui('label', 'second') and ui('label', '-bad one'))
check('and nothing else', not ui('label', 'notes', .3) and not ui('label', '.hidden', .3) and not ui('label', 'a film', .3))
turn(1)
picture('1-list')
press('first', 'label')
check('a tap plays it', ui('button', 'Pause') and [c[1][len(str(work)):] for c in told() if c[0] == 'loadfile'] == ['/Music/A side/-bad one.mp3', '/Music/A side/first.ogg', '/Music/B side/second.mp3'])
check('with its name', ui('label', 'first'))
check('music does not keep the screen on', not wishes)
turn(.5)
picture('2-music')
press('Ten seconds on')
check('ten seconds on', told()[-1] == ['seek', 10, 'relative'] and ui('label', '0:10'))
press('The one before')
check('back to the beginning first', told()[-1] == ['seek', 0, 'absolute'])
press('Pause')
check('pause', told()[-1] == ['cycle', 'pause'] and ui('button', 'Play'))
press('Play')
press('The next one')
check('the next one', ui('label', 'second'))
press('Back to the list')
check('back in the list it still says what plays', ui('button', 'Show what plays') and not any(c[0] == 'quit' for c in told()))
press('Videos', 'radio button')
check('the videos', ui('label', 'a film') and ui('label', 'http:tricky film'))
press('a film', 'label')
check('a video keeps the screen on', ui('button', 'Whole screen') and wishes == ['Inhibit'])
picture('3-video')
press('Whole screen')
check('the whole screen, turned', told()[-1] == ['set_property', 'video-rotate', 90] and not ui('button', 'Pause', .5))
Atspi.generate_keyboard_event(Gdk.KEY_Escape, None, Atspi.KeySynthType.SYM)
check('and back', ui('button', 'Pause') and told()[-1] == ['set_property', 'video-rotate', 0])
press('Pause')
check('a paused video does not keep it on', wishes == ['Inhibit', 'UnInhibit'])
press('Play')
press('The next one')
check('any name can be played', told()[-1] == ['playlist-next'] and ui('label', 'http:tricky film'))
subprocess.run([sys.executable, root / 'apps/pivuan-player/pivuan-player', work / 'Music/A side/-bad one.mp3'], timeout=10)
check('a file from outside goes to the open window', [c for c in told() if c[0] == 'loadfile'][-1][1].endswith('-bad one.mp3'))
check('and says if it cannot be played', ui('label', 'Cannot be played: -bad one.mp3'))
turn(.5)
check('the wish for a lit screen has ended', wishes[-1] == 'UnInhibit')
app.terminate()
print('PASS')
