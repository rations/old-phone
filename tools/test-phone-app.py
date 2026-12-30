#!/usr/bin/env python3
"""Tests the phone program (phone/phone.cpp) on this computer with a pretend modem: texts, calls, contacts. No phone, no
real network. It has its own invisible screen, message bus and home folder. Pictures go to out/phone-app-*.png.
Needs Xvfb, in the system or unpacked in out/host/x."""
import atexit, ctypes, faulthandler, os, pathlib, shutil, signal, sqlite3, subprocess, sys, tempfile, threading, time, traceback

if len(sys.argv) == 1:   # all parts at once, each with a screen and a bus of its own
    root = pathlib.Path(__file__).resolve().parent.parent
    subprocess.run(f'g++ -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -o {root}/out/host/phone-test {root}/phone/phone.cpp '
                   '$(pkg-config --cflags --libs gtk+-3.0) -lsqlite3 -lX11 -lXext -lXi -lXtst', shell=True, check=True)
    parts = [subprocess.Popen([sys.executable, __file__, n], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True) for n in '12345']
    good = True
    for n in parts:
        print(n.communicate()[0])
        good = good and n.returncode == 0
    print('PASS: all parts' if good else 'FAIL')
    sys.exit(not good)
part = sys.argv[1]
faulthandler.dump_traceback_later(int(os.environ.get("STUCK", 100)), exit=False)
signal.signal(signal.SIGTERM, lambda *_: exit(1))

root = pathlib.Path(__file__).resolve().parent.parent
out, work = root / 'out', pathlib.Path(tempfile.mkdtemp(prefix='phone-app-'))
binary = out / 'host/phone-test'
children = []
atexit.register(lambda: [c.terminate() for c in reversed(children)])


def start(*args, **more):
    p = subprocess.Popen([str(a) for a in args], **more)
    children.append(p)
    return p


xvfb = shutil.which('Xvfb') or out / 'host/x/usr/bin/Xvfb'
number, tell = os.pipe()   # Xvfb picks a free screen number and says it here
start(xvfb, '-displayfd', tell, '-screen', '0', '1080x2100x24', '-dpi', '260', stderr=subprocess.DEVNULL, pass_fds=[tell])
os.close(tell)
screen = ':' + os.read(number, 20).decode().strip()
bus = f'unix:path={work}/bus'
os.environ.update(DISPLAY=screen, DBUS_SESSION_BUS_ADDRESS=bus, DBUS_SYSTEM_BUS_ADDRESS=bus, HOME=str(work), LC_ALL='C.UTF-8',
                  XDG_DATA_HOME=str(work / 'data'), GTK_MODULES='gail:atk-bridge', NO_AT_BRIDGE='0',
                  GDK_BACKEND='x11', GDK_DPI_SCALE='2.7', PATH=f'{work}:' + os.environ['PATH'],
                  ASAN_OPTIONS='detect_leaks=0:halt_on_error=1', UBSAN_OPTIONS='halt_on_error=1')
os.environ.pop('WAYLAND_DISPLAY', None)
os.environ.pop('AT_SPI_BUS_ADDRESS', None)
(work / 'phone-status').write_text('#!/bin/sh\necho "Battery:  50 %, pretend"\n')
(work / 'phone-status').chmod(0o755)
# The other programs' sound has to be off before anything rings and before a call opens the sound.
alone = f'[ "$(tail -n 1 {work}/programs 2>/dev/null)" = off ] || echo "$*" >>{work}/not-alone'
(work / 'programs-sound').write_text(f'#!/bin/sh\necho $1 >>{work}/programs\n')
(work / 'programs-sound').chmod(0o755)
os.environ['PROGRAMS_SOUND'] = str(work / 'programs-sound')
programs = lambda: (work / 'programs').read_text().split() if (work / 'programs').exists() else []  # noqa: E731
(work / 'call-sound').write_text(f'#!/bin/sh\n[ "$1" = off ] || {{ {alone}; }}\necho "$1$2" >>{work}/sound; echo "$EARPIECE $SPEAKER $SYSTEM" >{work}/volumes\n')
(work / 'call-sound').chmod(0o755)
os.environ['CALL_SOUND'] = str(work / 'call-sound')
(work / 'screen').write_text(f'#!/bin/sh\necho "$1" >>{work}/light\n')
(work / 'screen').chmod(0o755)
light = lambda: (work / 'light').read_text().split()[-1]  # noqa: E731
os.environ.update(SCREEN=str(work / 'screen'), IDLE='2000')
# Keeps whether mobile data is on in a file
(work / 'nmcli').write_text(f"""#!/bin/sh
echo "$*" >>{work}/nm
case "$*" in
*radio) echo "enabled:$(cat {work}/wifi)"; exit ;; 'radio wifi on') echo enabled >{work}/wifi ;; 'radio wifi off') echo disabled >{work}/wifi ;;
*IN-USE*) printf '%s\\n' ' :40:WPA2:Next\\: door <b>' " :70:WPA2:Home" ' :55:WPA2:Home' ' :30::Cafe' ' :90:WPA2:' ; exit ;;
*'connect Home password right one') echo Home >{work}/wifi-used ;; *' connect '*) echo 'Error: Secrets were required' ; exit 4 ;;
esac
case "$*" in *' up '*) touch {work}/data-on ;; *' down '*) rm -f {work}/data-on ;; *--active) [ ! -e {work}/data-on ] || echo mobile-data:gsm; [ ! -e {work}/wifi-used ] || echo Home:802-11-wireless ;; esac
""")
(work / 'nmcli').chmod(0o755)
(work / 'wifi').write_text('disabled\n')
panel = work / 'light-dir/panel'
panel.mkdir(parents=True)
(panel / 'max_brightness').write_text('1023\n')
(panel / 'brightness').write_text('512\n')
os.environ['BACKLIGHT'] = str(work / 'light-dir')
bright = lambda: int((panel / 'brightness').read_text())  # noqa: E731
# A file from before there was a list of missed calls: its missed call is no news.
db_file = work / 'data/old-phone/phone.db'
db_file.parent.mkdir(parents=True)
with sqlite3.connect(db_file) as c:
    c.execute('CREATE TABLE calls(id INTEGER PRIMARY KEY, number TEXT, incoming INTEGER, answered INTEGER, time INTEGER, seconds INTEGER)')
    if sys.argv[1] == '4':
        c.execute("INSERT INTO calls(number, incoming, answered, time, seconds) VALUES('0400000009', 1, 0, 1766900000, 0)")
db_file.chmod(0o600)
# A ring lasts 3 seconds. It says when it starts and when it is told to stop.
(work / 'aplay').write_text(f"""#!/bin/sh
{alone}
grep -qs spoilt "$2" && {{ echo no >>{work}/ring; exit 1; }}
echo "start ${{2##*/}}" >>{work}/ring
(while kill -0 $$ 2>/dev/null; do sleep .05; done; [ -e {work}/end$$ ] || echo stop >>{work}/ring) &
i=0; while [ $i -lt 30 ]; do sleep .1; i=$((i + 1)); done
touch {work}/end$$; echo end >>{work}/ring
""")
(work / 'aplay').chmod(0o755)
(work / 'sox').write_text(f"""#!/bin/sh
echo " $* " >>{work}/sox-args
case "$4" in *broken*) echo 'sox FAIL formats'; exit 2 ;; esac
""")
(work / 'sox').chmod(0o755)
(work / 'play').write_text((work / 'aplay').read_text().replace('$2', '$5').replace('${2##', '${5##'))
(work / 'play').chmod(0o755)
(work / 'pivuan-screenshot').write_text(f'#!/bin/sh\necho "$*" >>{work}/shots\n')
(work / 'pivuan-screenshot').chmod(0o755)
shots = lambda: len((work / 'shots').read_text().splitlines()) if (work / 'shots').exists() else 0  # noqa: E731
ring = lambda: (work / 'ring').read_text().splitlines() if (work / 'ring').exists() else []  # noqa: E731
volumes = lambda: (work / 'volumes').read_text().split()  # noqa: E731
sound = lambda: (work / 'sound').read_text().split() if (work / 'sound').exists() else []  # noqa: E731
start('dbus-daemon', '--session', f'--address={bus}', '--nofork', stderr=subprocess.DEVNULL)
time.sleep(1)

import gi  # noqa: E402  (after the bus address is set)
gi.require_version('Atspi', '2.0')
from gi.repository import Atspi, Gio, GLib  # noqa: E402

NM = 'org.freedesktop.NetworkManager'
MM, MODEM = 'org.freedesktop.ModemManager1', '/org/freedesktop/ModemManager1/Modem/0'
XML = '''<node><interface name="org.freedesktop.DBus.ObjectManager"><method name="GetManagedObjects"><arg direction="out" type="a{oa{sa{sv}}}"/></method></interface>
<interface name="org.freedesktop.DBus.Properties"><method name="GetAll"><arg direction="in" type="s"/><arg direction="out" type="a{sv}"/></method></interface>
<interface name="M.Modem"><method name="Enable"><arg direction="in" type="b"/></method><method name="SetCurrentModes"><arg direction="in" type="(uu)"/></method></interface>
<interface name="M.Modem.Messaging"><method name="List"><arg direction="out" type="ao"/></method><method name="Delete"><arg direction="in" type="o"/></method>
<method name="Create"><arg direction="in" type="a{sv}"/><arg direction="out" type="o"/></method></interface>
<interface name="M.Modem.Voice"><method name="ListCalls"><arg direction="out" type="ao"/></method><method name="DeleteCall"><arg direction="in" type="o"/></method>
<method name="CreateCall"><arg direction="in" type="a{sv}"/><arg direction="out" type="o"/></method></interface>
<interface name="org.freedesktop.NetworkManager"><method name="GetDeviceByIpIface"><arg direction="in" type="s"/><arg direction="out" type="o"/></method></interface>
<interface name="N.Properties"><method name="Get"><arg direction="in" type="s"/><arg direction="in" type="s"/><arg direction="out" type="v"/></method></interface>
<interface name="M.Sms"><method name="Send"/></interface>
<interface name="M.Call"><method name="Start"/><method name="Accept"/><method name="Hangup"/></interface></node>'''.replace('"M.', f'"{MM}.')
faces = {i.name: i for i in Gio.DBusNodeInfo.new_for_xml(XML).interfaces}
faces['get'] = Gio.DBusNodeInfo.new_for_xml(XML[XML.index('<interface name="N.'):XML.index(f'<interface name="{MM}.Sms')].join(['<node>', '</node>'])
                                            .replace('N.Properties', 'org.freedesktop.DBus.Properties')).interfaces[0]
con = Gio.bus_get_sync(Gio.BusType.SYSTEM)
con.set_exit_on_close(False)
S = lambda t, v: GLib.Variant(t, v)  # noqa: E731
# The pretend modem has an event loop of its own. The library for screen readers uses the usual one and must not meet a second
# thread there: then it crashes or waits in vain, now and then.
loop = GLib.MainLoop(GLib.MainContext())


def serve():
    loop.get_context().push_thread_default()
    loop.run()


server = threading.Thread(target=serve, daemon=True)
server.start()


def there(f, *args):
    """Runs f in the pretend modem's thread, which is where its answers are then given, and waits for that."""
    if threading.current_thread() is server:
        return f(*args)
    done = threading.Event()
    loop.get_context().invoke_full(GLib.PRIORITY_DEFAULT, lambda *_: (f(*args), done.set(), False)[-1])
    assert done.wait(5), 'the pretend modem does not answer'


class Fake:
    """A ModemManager with one modem, on the home network."""
    def __init__(self):
        self.sms, self.calls, self.log, self.count = {}, {}, [], 0
        self.state, self.present, self.refuse, self.modes = 8, True, False, (30, 16)
        self.register('/org/freedesktop/ModemManager1', 'org.freedesktop.DBus.ObjectManager')
        for i in ('.Modem', '.Modem.Messaging', '.Modem.Voice'):
            self.register(MODEM, MM + i)
        # NetworkManager, as far as the Wi-Fi icon asks: a device and an access point in one
        self.wifi = 0
        self.register('/org/freedesktop/NetworkManager', NM)
        self.register('/wlan0', 'get')

    def register(self, path, face):
        there(con.register_object, path, faces[face], self.method, None, None)

    def signal(self, path, face, name, value):
        con.emit_signal(None, path, face, name, value)

    def new(self, kind, things, value):
        self.count += 1
        path = f'/org/freedesktop/ModemManager1/{kind}/{self.count}'
        things[path] = value
        self.register(path, f'{MM}.{"Sms" if kind == "SMS" else "Call"}')
        self.register(path, 'org.freedesktop.DBus.Properties')
        return path

    def text(self, number, body, stamp, parts=False):
        d = {'Number': S('s', number), 'Text': S('s', '' if parts else body), 'Timestamp': S('s', stamp), 'PduType': S('u', 1),
             'State': S('u', 2 if parts else 3)}
        path = self.new('SMS', self.sms, d)
        self.signal(MODEM, MM + '.Modem.Messaging', 'Added', S('(ob)', (path, True)))
        if parts:
            time.sleep(.3)
            d.update(Text=S('s', body), State=S('u', 3))
            self.signal(path, 'org.freedesktop.DBus.Properties', 'PropertiesChanged', S('(sa{sv}as)', (MM + '.Sms', {'State': S('u', 3)}, [])))

    def ring(self, number):
        path = self.new('Call', self.calls, {'Number': S('s', number), 'Direction': S('i', 1), 'State': S('i', 3)})
        self.signal(MODEM, MM + '.Modem.Voice', 'CallAdded', S('(o)', (path,)))
        return path

    def change(self, path, state):
        old = self.calls[path]['State'].unpack()
        self.calls[path]['State'] = S('i', state)
        self.signal(path, MM + '.Call', 'StateChanged', S('(iiu)', (old, state, 0)))

    def method(self, _con, _who, path, _face, name, args, inv):
        a = args.unpack()
        self.log.append((name, a))
        if name == 'GetManagedObjects':
            m = {MM + '.Modem': {'State': S('i', self.state), 'SignalQuality': S('(ub)', (60, True)), 'AccessTechnologies': S('u', 1 << 14),
                                 'CurrentModes': S('(uu)', self.modes)},
                 MM + '.Modem.Modem3gpp': {'OperatorName': S('s', 'TPG')}}
            inv.return_value(S('(a{oa{sa{sv}}})', ({MODEM: m} if self.present else {},)))
        elif name == 'GetDeviceByIpIface':
            inv.return_value(S('(o)', ('/wlan0',)))
        elif name == 'Get':
            v = {'State': S('u', 100 if self.wifi else 30), 'ActiveAccessPoint': S('o', '/wlan0'), 'Strength': S('y', self.wifi)}[a[1]]
            inv.return_value(S('(v)', (v,)))
        elif name == 'GetAll':
            inv.return_value(S('(a{sv})', ({**self.sms, **self.calls}[path],)))
        elif name in ('List', 'ListCalls'):
            inv.return_value(S('(ao)', (list(self.sms if name == 'List' else self.calls),)))
        elif name in ('Delete', 'DeleteCall'):
            (self.sms if name == 'Delete' else self.calls).pop(a[0], None)
            inv.return_value(None)
        elif name == 'Create':
            inv.return_value(S('(o)', (self.new('SMS', self.sms, {'PduType': S('u', 2)}),)))
        elif name == 'CreateCall':
            p = self.new('Call', self.calls, {'Number': S('s', a[0]['number']), 'Direction': S('i', 2), 'State': S('i', 0)})
            self.signal(MODEM, MM + '.Modem.Voice', 'CallAdded', S('(o)', (p,)))
            inv.return_value(S('(o)', (p,)))
        elif name == 'Send' and self.refuse:
            inv.return_dbus_error(MM + '.Error.Core.Failed', 'pretend failure')
        else:
            inv.return_value(None)
            if name in ('Start', 'Accept', 'Hangup'):
                self.change(path, {'Start': 2, 'Accept': 4, 'Hangup': 7}[name])
            if name == 'SetCurrentModes':
                self.modes = a[0]
            if name == 'Enable':
                self.state = 8 if a[0] else 3


mm = Fake()
Gio.bus_own_name_on_connection(con, MM, Gio.BusNameOwnerFlags.NONE, None, None)
Gio.bus_own_name_on_connection(con, NM, Gio.BusNameOwnerFlags.NONE, None, None)
errors = open(work / 'errors', 'w')


def app(*args):
    return start(binary, *args, stderr=errors)


def ui(role, name=None, wait=6):
    """The visible widget with this role and name, asked for through the interface for screen readers."""
    def look(o):
        for i in range(o.get_child_count()):
            c = o.get_child_at_index(i)
            if not c or not c.get_state_set().contains(Atspi.StateType.SHOWING):
                continue
            if c.get_role_name() == role and (name is None or (c.get_name() or '') == name):
                return c
            found = look(c)
            if found:
                return found
    end = time.time() + wait
    trouble = ''
    while time.time() < end:
        desk = Atspi.get_desktop(0)
        for i in range(desk.get_child_count()):
            try:
                a = desk.get_child_at_index(i)
                a.clear_cache()
                for j in range(a.get_child_count()):
                    w = a.get_child_at_index(j)
                    w.clear_cache()
                    if w.get_role_name() == role and name in (None, w.get_name()):
                        return w
                    found = look(w)
                    if found:
                        return found
            except (GLib.Error, AttributeError) as e:
                trouble = f'{e}'
        time.sleep(.2)
    if trouble:
        print(f'     (looking for {role} {name!r}: {trouble})')


def names(role, what=Atspi.Accessible.get_name):
    """The names of everything with this role that can be seen."""
    found = []
    def look(o):
        for i in range(o.get_child_count()):
            c = o.get_child_at_index(i)
            if c and c.get_state_set().contains(Atspi.StateType.SHOWING):
                if c.get_role_name() == role:
                    found.append((what(c) or '').strip())
                look(c)
    desk = Atspi.get_desktop(0)
    for i in range(desk.get_child_count()):
        for j in range(desk.get_child_at_index(i).get_child_count()):
            look(desk.get_child_at_index(i).get_child_at_index(j))
    return found


def press(name, role='button'):
    w = ui(role, name)
    assert w, f'no {role} "{name}"'
    w.get_action_iface().do_action(0)
    time.sleep(.4)


def power_key():
    Atspi.generate_keyboard_event(124, None, Atspi.KeySynthType.PRESSRELEASE)
    time.sleep(.5)


def slide(start, end):
    """A finger on the lock's handle, from start to end, as parts of the screen's width."""
    e = ui('drawing area').get_extents(Atspi.CoordType.SCREEN)
    y = e.y + e.height // 2
    Atspi.generate_mouse_event(int(1080 * start), y, 'b1p')
    for i in range(1, 9):
        Atspi.generate_mouse_event(int(1080 * (start + (end - start) * i / 8)), y, 'abs')
        time.sleep(.02)
    Atspi.generate_mouse_event(int(1080 * end), y, 'b1r')
    time.sleep(.5)


def keys(*codes):
    """Side keys pressed one just after the other, and then let go. 122: volume down, 124: power."""
    for kind in (Atspi.KeySynthType.PRESS, Atspi.KeySynthType.RELEASE):
        for c in codes:
            Atspi.generate_keyboard_event(c, None, kind)
            time.sleep(.04)
    time.sleep(.5)


def volume_key(up):
    Atspi.generate_keyboard_event(123 if up > 0 else 122, None, Atspi.KeySynthType.PRESSRELEASE)
    time.sleep(.2)


def tap(role, name=None):
    """A touch at its place, which an open menu or dialog can take away; press() works regardless."""
    w = ui(role, name)
    assert w, f'no {role} "{name}"'
    e = w.get_extents(Atspi.CoordType.SCREEN)
    Atspi.generate_mouse_event(e.x + e.width // 2, e.y + e.height // 2, 'b1p')
    time.sleep(.05)
    Atspi.generate_mouse_event(e.x + e.width // 2, e.y + e.height // 2, 'b1r')
    time.sleep(.5)


def browser():
    """A pretend browser in full screen, without a window manager: it says itself that it is in front. Escape ends it."""
    b = start('python3', '-c', """import gi; gi.require_version('Gtk', '3.0'); gi.require_version('GdkX11', '3.0')
from gi.repository import Gdk, GdkX11, GLib, Gtk
import ctypes
w = Gtk.Window(type=Gtk.WindowType.POPUP); w.set_wmclass('brave-origin', 'Brave-origin'); w.set_default_size(1080, 2100); w.show_all()
w.connect('key-press-event', lambda _, e: e.keyval == Gdk.KEY_Escape and Gtk.main_quit())
x = ctypes.CDLL('libX11.so.6'); x.XOpenDisplay.restype = ctypes.c_void_p; d = ctypes.c_void_p(x.XOpenDisplay(None))
atom = lambda n: x.XInternAtom(d, n, 0)
def say(window, name, kind, value):
    x.XChangeProperty(d, ctypes.c_ulong(window), atom(name), ctypes.c_ulong(kind), 32, 0, ctypes.byref(ctypes.c_ulong(value)), 1); x.XSync(d, 0)
me, root = w.get_window().get_xid(), Gdk.get_default_root_window()
GLib.timeout_add(400, lambda: say(me, b'_NET_WM_STATE', 4, atom(b'_NET_WM_STATE_FULLSCREEN')))   # GTK clears it at first
w.get_window().focus(0); x.XSetInputFocus(d, ctypes.c_ulong(me), 1, 0)
GLib.timeout_add(300, lambda: x.XSetInputFocus(d, ctypes.c_ulong(me), 1, 0) + x.XSync(d, 0) + 1)   # after a call, as a window manager would
say(GdkX11.X11Window.get_xid(root), b'_NET_ACTIVE_WINDOW', 33, me)
print('open', flush=True); Gtk.main()""", stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    assert b.stdout.readline() == 'open\n'
    return b


def menu(stuck=False):
    """Another program's menu: it takes all touches and keys until Escape; a stuck one until a touch ends."""
    m = start('python3', '-c', """import gi; gi.require_version('Gtk', '3.0')
from gi.repository import Gdk, GLib, Gtk
w = Gtk.Window(type=Gtk.WindowType.POPUP); w.set_default_size(400, 400); w.move(100, 100); w.show_all()
import sys
if len(sys.argv) > 1: w.connect('button-release-event', lambda *_: Gtk.main_quit())
else: w.connect('key-press-event', lambda _, e: e.keyval == Gdk.KEY_Escape and Gtk.main_quit())
def take():
    r = Gdk.Display.get_default().get_default_seat().grab(w.get_window(), Gdk.SeatCapabilities.ALL, True, None, None, None)
    if r == Gdk.GrabStatus.SUCCESS: print('open', flush=True)
    return r != Gdk.GrabStatus.SUCCESS
w.add_events(Gdk.EventMask.BUTTON_PRESS_MASK | Gdk.EventMask.BUTTON_RELEASE_MASK)
GLib.timeout_add(100, take); Gtk.main()""", *['stuck'] * stuck, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    assert m.stdout.readline() == 'open\n'
    return m


def put(role, text):
    w = ui(role)
    assert w, f'no {role}'
    w.get_editable_text_iface().set_text_contents(text)


class CursorImage(ctypes.Structure):
    _fields_ = [('x', ctypes.c_short), ('y', ctypes.c_short)] + [(n, ctypes.c_ushort) for n in ('width', 'height', 'xhot', 'yhot')] + \
               [('serial', ctypes.c_ulong), ('pixels', ctypes.POINTER(ctypes.c_ulong))]


def cursor():
    """Whether a mouse cursor can be seen on the screen."""
    x, fixes = ctypes.CDLL('libX11.so.6'), ctypes.CDLL('libXfixes.so.3')
    x.XOpenDisplay.restype = ctypes.c_void_p
    fixes.XFixesGetCursorImage.restype = ctypes.POINTER(CursorImage)
    d = ctypes.c_void_p(x.XOpenDisplay(None))
    a, b = ctypes.c_int(), ctypes.c_int()
    fixes.XFixesQueryExtension(d, ctypes.byref(a), ctypes.byref(b))
    c = fixes.XFixesGetCursorImage(d).contents
    seen = any(c.pixels[i] & 0xff000000 for i in range(c.width * c.height))
    x.XCloseDisplay(d)
    return seen


def drag(x, start, end):
    """A finger that moves up or down, as a mouse: so it comes from pivuan-long-press."""
    Atspi.generate_mouse_event(x, start, 'b1p')
    time.sleep(.15)
    for i in range(1, 11):
        Atspi.generate_mouse_event(x, start + (end - start) * i // 10, 'abs')
        time.sleep(.03)
    time.sleep(.2)
    Atspi.generate_mouse_event(x, end, 'b1r')
    time.sleep(.5)


def picture(name):
    subprocess.run(['import', '-window', 'root', str(out / f'phone-app-{name}.png')], check=False)


def data(text):
    c = sqlite3.connect(f'file:{db_file}?mode=ro', uri=True)
    try:
        return c.execute(text).fetchall()
    finally:
        c.close()


def check(what, true):
    print('ok  ' if true else 'FAIL', what)
    if not true:
        picture('fail')
        raise SystemExit(1)


def until(f, seconds=6):
    end = time.time() + seconds
    while time.time() < end:
        if f():
            return True
        time.sleep(.1)
    return False


ok = False
try:
    mm.text('+61400000001', 'waited in the modem', '2026-12-29T10:00:00+10')
    p = app()
    check('window and signal', ui('label', 'TPG 4G, signal 60 %', 15))
    check('a text that waited in the modem is kept, then deleted there',
          until(lambda: data('select body from texts') == [('waited in the modem',)] and not mm.sms))
    check('data only for the user', oct(db_file.stat().st_mode & 0o77) == '0o0')
    picture('1-keypad')

    calls = lambda: names('button', Atspi.Accessible.get_description)  # noqa: E731
    if part == '1':   # contacts, texts, calls and their sound
        press('Contacts', 'radio button')
        press('New contact')
        entries = ui('dialog', 'New contact')
        fields = []
        def collect(o):
            for i in range(o.get_child_count()):
                c = o.get_child_at_index(i)
                fields.append(c) if c.get_role_name() == 'text' else collect(c)
        collect(entries)
        fields[0].get_editable_text_iface().set_text_contents("Robin <b>O'Hara</b>")
        fields[1].get_editable_text_iface().set_text_contents('0400 000 001')
        press('Save')
        check('contact kept, number without spaces', data('select name, number from contacts') == [("Robin <b>O'Hara</b>", '0400000001')])
        picture('2-contacts')

        mm.text('+61400000001', 'a long text ' * 30, '2026-12-29T10:05:00+10', parts=True)
        check('a text in parts arrives once and whole', until(lambda: len(data('select 1 from texts')) == 2) and
              data('select body from texts order by id desc limit 1')[0][0] == 'a long text ' * 30)
        mm.text('+61400000001', 'waited in the modem', '2026-12-29T10:00:00+10')
        time.sleep(.6)
        check('the same text again is not kept twice', len(data('select 1 from texts')) == 2)
        mm.text('MyBank', '<b>not bold</b> &amp;', '2026-12-29T10:06:00+10')
        check('a sender with a name', until(lambda: len(data('select 1 from texts')) == 3))

        press('Text')
        def bottom():
            e = ui('text').get_extents(Atspi.CoordType.SCREEN)
            return e.y + e.height
        low = bottom()
        keys = start('python3', '-c', """import gi; gi.require_version('Gtk', '3.0')
from gi.repository import Gtk
w = Gtk.Window(type=Gtk.WindowType.POPUP); w.set_wmclass('onboard', 'Onboard'); w.set_default_size(1080, 700); w.move(0, 1400)
w.show_all(); Gtk.main()""", stderr=subprocess.DEVNULL)
        check('the writing box moves up above the keyboard', low > 1400 and until(lambda: 1000 < bottom() <= 1400))
        picture('6-keyboard')
        keys.terminate()
        check('and back down when it goes', until(lambda: bottom() == low))
        put('text', 'Hello, "Robin"; DROP TABLE texts')
        press('Send')
        check('a text is sent to the right number', until(lambda: any(n == 'Create' and a[0]['number'] == '0400000001' for n, a in mm.log)))
        check('and marked as sent', until(lambda: data('select state from texts where incoming = 0') == [('sent',)]))
        mm.refuse = True
        put('text', 'this one fails')
        press('Send')
        check('a failure is shown as not sent', until(lambda: ('NOT SENT',) in data('select state from texts')))
        check('new texts count as read once seen', data("select count(*) from texts where seen = 0 and number != 'MyBank'") == [(0,)])
        time.sleep(.5)
        picture('3-texts')

        call = mm.ring('+61400000001')
        check('an incoming call shows', ui('button', 'Answer') and ui('label', "Robin <b>O'Hara</b>\n+61400000001"))
        check('it rings', until(lambda: ring() == ['start ring.wav']))
        check('and other programs are silent', programs() == ['on', 'off'])
        check('and goes on ringing', until(lambda: ring()[-2:] == ['end', 'start ring.wav'], 6))
        picture('4-ringing')
        press('Answer')
        check('answered', ui('button', 'Hang up'))
        check('the ringing stops', until(lambda: ring()[-1] == 'stop'))
        check('the sound goes to the earpiece', [s for s in sound() if s != 'offvolume'] == ['earpiece'])
        volume_key(1)
        check('a volume key changes the call volume', until(lambda: volumes() == ['70', '70', '70'] and sound()[-1] == 'earpiecevolume'))
        picture('8-volume')
        press('Loudspeaker')
        check('the loudspeaker button', sound()[-1] == 'speaker' and ui('button', 'Loudspeaker is on'))
        picture('7-loudspeaker')
        volume_key(-1), volume_key(-1)
        check('the loudspeaker has a volume of its own', until(lambda: volumes() == ['70', '50', '70'] and sound()[-1] == 'speakervolume'))
        press('Loudspeaker is on')
        check('and back to the earpiece', sound()[-1] == 'earpiece')
        time.sleep(1.2)
        press('Hang up')
        check('other programs are silent until the call has ended', programs() == ['on', 'off'])
        check('the sound is off after the call', until(lambda: sound()[-1] == 'off'))
        check('and the other programs play on', until(lambda: programs() == ['on', 'off', 'on']))
        volume_key(1)
        check('without a call the keys change the system volume', until(lambda: volumes() == ['70', '50', '80'] and sound()[-1] == 'offvolume'))
        check('and the volumes are kept', dict(data('select name, value from settings')) ==
              {'volume earpiece': '70', 'volume speaker': '50', 'volume system': '80'})
        count = len(ring())
        press('Hear it')
        check('the ring can be heard once', until(lambda: ring()[count:] == ['start ring.wav', 'end'], 6) and not time.sleep(.5) and len(ring()) == count + 2)
        check('kept in the list as answered', until(lambda: data('select incoming, answered from calls') == [(1, 1)]))
        call = mm.ring('')
        check('hidden number', ui('label', 'Hidden number'))
        mm.change(call, 7)
        check('missed call', until(lambda: data('select incoming, answered from calls order by id desc limit 1') == [(1, 0)]))

        press('Keypad', 'radio button')
        for k in '0400*':
            press(k)
        press('Del')
        press('Call')
        check('dialled', until(lambda: any(n == 'CreateCall' and a[0]['number'] == '0400' for n, a in mm.log)) and
              ui('label', 'Ringing...'))
        check('it is heard in the earpiece that it rings there', until(lambda: ring()[-1] == 'start ringback.wav') and sound()[-2:] == ['earpiece', 'earpiecetone'])
        press('Loudspeaker')
        check('and on the loudspeaker', until(lambda: ring()[-2:] in (['stop', 'start ringback.wav'], ['start ringback.wav', 'stop'])) and
              sound()[-2:] == ['speaker', 'speakertone'])
        check('again and again', until(lambda: ring()[-2:] == ['end', 'start ringback.wav'], 6))
        mm.change(list(mm.calls)[-1], 4)
        check('until it is answered', until(lambda: ring()[-1] == 'stop') and sound()[-1] == 'speakerquiet' and ui('label', None))
        press('Hang up')
        check('then the sound is off', until(lambda: sound()[-1] == 'off'))
        check('back to the keypad', ui('button', '#'))
        before = sum(n == 'CreateCall' for n, _ in mm.log)
        for k in '000':
            press(k)
        press('Call')
        check('000 asks first', ui('button', 'Call anyway'))
        press('Cancel')
        check('and Cancel does not dial', sum(n == 'CreateCall' for n, _ in mm.log) == before)

        mm.present = False
        check('modem gone', ui('label', 'No modem', 9))
        mm.present = True
        check('modem back', ui('label', 'TPG 4G, signal 60 %', 9))
    elif part == '3':  # the lock and calls while a menu or a dialog is open
        m = menu()
        power_key()
        check('with a menu open the power button makes the screen dark', light() == 'off')
        check('and closes the menu', until(lambda: m.poll() is not None))
        power_key()
        check('and lights it again', light() == 'on' and ui('drawing area'))
        slide(.12, .95)
        check('and the slide unlocks', not ui('drawing area', wait=1))
        keys(124, 122)
        check('power and volume down take a picture of the screen', until(lambda: shots() == 1) and light() == 'on' and ui('label', 'Screenshot saved in Pictures'))
        before = volumes()
        keys(122, 124)
        check('also the other way round', until(lambda: shots() == 2) and light() == 'on' and volumes() == before)
        power_key(); power_key()
        keys(122, 124)
        check('and of the lock', until(lambda: shots() == 3) and light() == 'on' and ui('drawing area'))
        slide(.12, .95)
        volume_key(-1)
        check('volume down alone still works', until(lambda: volumes() != before))
        m = menu(stuck=True)
        power_key(); power_key()
        check('and one that waits for a touch to end as well', light() == 'on' and until(lambda: m.poll() is not None))
        slide(.12, .95)
        m = menu()
        call = mm.ring('+61400000001')
        tap('button', 'Answer')
        check('with a menu open a call can be answered', until(lambda: mm.calls[call]['State'].unpack() == 4) and m.poll() is not None)
        mm.change(call, 7)
        press('Contacts', 'radio button')
        press('New contact')
        put('text', 'Half a name')
        power_key(); power_key()
        slide(.12, .95)
        check('with a dialog open the slide unlocks', not ui('drawing area', wait=1) and ui('dialog', 'New contact'))
        call = mm.ring('+61400000001')
        tap('button', 'Answer')
        check('with a dialog open a call can be answered', until(lambda: mm.calls[call]['State'].unpack() == 4))
        picture('12-call-over-dialog')
        tap('button', 'Hang up')
        check('and ended', until(lambda: call not in mm.calls or mm.calls[call]['State'].unpack() == 7))
        check('then the dialog is back with its text', ui('dialog', 'New contact') and
              Atspi.Text.get_text(ui('text'), 0, -1) == 'Half a name')
        tap('button', 'Cancel')
        check('and works', not ui('dialog', 'New contact', 1))
        press('Settings', 'radio button')
        press('Screen turns off: after 2 minutes')
        press('5 minutes')
        check('the time until the screen goes dark can be changed', ui('button', 'Screen turns off: after 5 minutes') and
              data("select value from settings where name = 'dark after'") == [('300',)])
        picture('5-status-dark')
        turned = lambda want: until(lambda: light() == want)  # noqa: E731
        b = browser()
        check('a video in full screen turns the screen', turned('turned'))
        check('with two buttons', ui('button', 'Turn') and ui('button', 'Leave full screen'))
        picture('17-full-screen')
        tap('button', 'Turn')
        check('one turns it back, for a tall video', turned('upright') and not until(lambda: light() == 'turned', 1))
        tap('button', 'Turn')
        check('and again', turned('turned'))
        check('the buttons go away by themselves', until(lambda: not ui('button', 'Turn', .3), 9))
        call = mm.ring('+61400000001')
        check('a call is upright', turned('upright') and ui('button', 'Answer'))
        mm.change(call, 7)
        check('after it the video is turned again', turned('turned'))
        power_key()
        check('a dark screen is upright', light() == 'off' and 'upright' in (work / 'light').read_text().split()[-2:])
        power_key()
        slide(.12, .95)
        check('and unlocked, turned', turned('turned'))
        tap('button', 'Leave full screen')
        check('the other button ends it', until(lambda: b.poll() is not None) and turned('upright'))
    elif part == '4':  # missed calls, brightness, sound, colours
        news = lambda tab, n: until(lambda: ui('radio button', tab).get_description() == (f'{n} new' if n else ''), 4)  # noqa: E731
        def missed(number):
            call = mm.ring(number)
            assert ui('button', 'Answer')
            mm.change(call, 7)
            time.sleep(.3)
        check('an old missed call is no news', data('select seen from calls') == [(1,)] and news('Calls', 0) and news('Texts', 1))
        press('Texts', 'radio button')
        press('Contacts', 'radio button')
        for _ in range(2):
            missed('+61400000002')
        check('two missed calls are counted', news('Calls', 2) and data('select count(*) from calls where seen = 0') == [(2,)])
        check('and said', ui('label', 'Missed call from +61400000002'))
        power_key(); power_key()
        check('the lock shows them', ui('label', '2 missed calls\n1 new text'))
        picture('9-lock-missed')
        slide(.12, .95)
        press('Calls', 'radio button')
        check('the list has them in one line, with a button to call back', any('Missed (2)' in n for n in calls()) and ui('button', 'Call back'))
        picture('13-calls')
        check('seen, they are counted no more', news('Calls', 0) and data('select count(*) from calls where seen = 0') == [(0,)])
        call = mm.ring('+61400000003')
        press('Refuse')
        check('a refused call is not a missed one', until(lambda: data('select answered, seen from calls order by id desc limit 1') == [(2, 1)]))
        call = mm.ring('+61400000001')
        press('Answer')
        time.sleep(1)
        press('Hang up')
        time.sleep(.5)
        press('Missed', 'radio button')
        check('only the missed ones', until(lambda: [n.split(',')[0] for n in calls() if n] == ['Missed (2)', 'Missed']))
        press('Call back')
        check('calling back', until(lambda: any(n == 'CreateCall' and a[0]['number'] == '+61400000002' for n, a in mm.log)))
        press('Hang up')
        press('All', 'radio button')
        picture('13-calls-all')
        check('all of them, each with its kind', [n.split(',')[0] for n in calls() if n] == ['No answer', 'Incoming', 'Refused', 'Missed (2)', 'Missed'])
        missed('+61400000004')
        check('a call missed with the list open is still counted', news('Calls', 1) and ui('button', '+61400000004'))
        tap('button', '+61400000004')
        check('a touch on a line shows what can be done', ui('button', 'Send a text') and ui('button', 'Save as a contact'))
        picture('14-about')
        press('Save as a contact')
        put('text', 'Alex')
        press('Save')
        check('saved from there', until(lambda: data('select name, number from contacts') == [('Alex', '+61400000004')]) and ui('button', 'Alex'))

        press('Settings', 'radio button')
        s = ui('slider', 'Brightness')
        check('the brightness is read, and not changed by that', 65 <= s.get_value_iface().get_current_value() <= 75 and bright() == 512)
        s.get_value_iface().set_current_value(0)
        check('the darkest is not quite off', until(lambda: 1 <= bright() <= 12))
        s.get_value_iface().set_current_value(100)
        check('the brightest', until(lambda: bright() == 1023))
        e = s.get_extents(Atspi.CoordType.SCREEN)
        y = e.y + e.height // 2
        Atspi.generate_mouse_event(e.x + e.width - 30, y, 'b1p')
        for i in range(1, 11):
            Atspi.generate_mouse_event(e.x + e.width - 30 - (e.width // 2 - 30) * i // 10, y, 'abs')
            time.sleep(.02)
        Atspi.generate_mouse_event(e.x + e.width // 2, y, 'b1r')
        check('a finger moves it', until(lambda: 200 < bright() < 320))
        check('and it is kept', until(lambda: 45 <= int(dict(data('select name, value from settings')).get('brightness', 0)) <= 55))
        time.sleep(.3)
        kept = bright()
        press('Volumes')
        check('the volumes', ui('slider', 'Calls, loudspeaker'))
        ui('slider', 'Calls, loudspeaker').get_value_iface().set_current_value(40)
        check('can be set there', until(lambda: volumes() == ['60', '40', '70']))
        picture('15-sound')
        press('Settings', 'radio button')
        check('the tab goes back to the list', ui('slider', 'Brightness'))
        picture('5-settings-dark')
        press('Dark Theme', 'toggle button')
        time.sleep(.5)
        picture('5-settings-light')
        press('Keypad', 'radio button')
        check('the keypad does not call for the keyboard', not ui('text').get_state_set().contains(Atspi.StateType.FOCUSED))
        picture('1-keypad-light')
        p.terminate(); p.wait(5)
        (panel / 'brightness').write_text('512\n')
        p = app()
        ui('label', 'TPG 4G, signal 60 %', 15)
        check(f'the brightness is back after a new start ({kept})', until(lambda: bright() == kept))
        for i in ('max_brightness', 'brightness'):
            (panel / i).unlink()
        p.terminate(); p.wait(5)
        p = app()
        ui('label', 'TPG 4G, signal 60 %', 15)
        press('Settings', 'radio button')
        check('without a light to set it says so', ui('label', 'The brightness cannot be set with this kernel.'))
    elif part == '5':  # ringtones
        press('Settings', 'radio button')
        # Ringtones. The pretend sox cannot read a file called broken.
        home = work
        (home / 'Music').mkdir()
        for n in ('Music/My <i>song.MP3', 'Music/broken.wav', 'Music/-n.wav', 'Music/letter.txt', '.hidden.wav'):
            (home / n).write_text('sound')
        press('Ringtones: Old bell')
        check('the bell is the ringtone, and stays there', calls() and 'chosen' in calls() and not ui('button', 'Remove', 1))
        press('Add a .wav or .mp3 file')
        check('files are looked for in the home folder, without the hidden ones', ui('button', 'Music') and not ui('button', '.hidden.wav', 1))
        press('Music')
        check('only sounds are shown', ui('button', 'My <i>song.MP3') and not ui('button', 'letter.txt', 1))
        picture('16-files')
        press('broken.wav')
        check('one that cannot be read is refused', ui('label', 'broken.wav could not be read as a sound.') and data("select 1 from settings where name = 'ringtone'") == [])
        count = len(ring())
        press('My <i>song.MP3')
        check('a sound becomes the ringtone', until(lambda: data("select value from settings where name = 'ringtone'") == [('My <i>song.MP3',)]) and
              (work / 'data/old-phone/ringtones/My <i>song.MP3').exists() and ' -t mp3 ' in (work / 'sox-args').read_text())
        check('and is played once', until(lambda: ring()[count:count + 1] == ['start My <i>song.MP3']))
        picture('16-tones')
        call = mm.ring('+61400000001')
        check('a call rings with it, also while it is being heard', until(lambda: sorted(ring()[count:]) == ['start My <i>song.MP3'] * 2 + ['stop']) and
              until(lambda: ring()[-2:] == ['end', 'start My <i>song.MP3']))
        mm.change(call, 7)
        check('and stops', until(lambda: ring()[-1] == 'stop'))
        (work / 'data/old-phone/ringtones/My <i>song.MP3').write_text('spoilt')
        count = len(ring())
        call = mm.ring('+61400000001')
        check('if it cannot be played the bell rings', until(lambda: 'start ring.wav' in ring()[count:]))
        mm.change(call, 7)
        time.sleep(.5)
        press('Add a .wav or .mp3 file')
        press('Music')
        press('-n.wav')
        check('a name that looks like an option', until(lambda: (work / 'data/old-phone/ringtones/-n.wav').exists()) and ui('button', '-n'))
        count = len(ring())
        press('Old bell')
        check('back to the bell', until(lambda: data("select value from settings where name = 'ringtone'") == [('',)] and 'start ring.wav' in ring()[count:]))
        press('Remove')
        press('Remove it')
        check('a ringtone can be removed', until(lambda: len(list((work / 'data/old-phone/ringtones').iterdir())) == 1))
        press('Back')
        check('the settings say which one', ui('button', 'Ringtones: Old bell'))
    else:             # the switches of the settings, the lock, a new start
        press('Settings', 'radio button')
        press('Mobile radio', 'toggle button')
        check('the radio asks before it goes off', ui('button', 'Switch off'))
        press('Cancel')
        check('and stays on', mm.state == 8 and not any(n == 'Enable' for n, _ in mm.log))
        press('Mobile radio', 'toggle button')
        press('Switch off')
        check('or goes off', until(lambda: mm.state == 3) and ui('label', 'The radio is off'))
        press('Mobile radio', 'toggle button')
        check('and on again', until(lambda: mm.state == 8) and ui('label', 'TPG 4G, signal 60 %'))
        mm.wifi = 80
        check('the Wi-Fi icon asks how strong it is', until(lambda: ('Get', (NM + '.AccessPoint', 'Strength')) in mm.log, 8))
        press('Status')
        check('status', until(lambda: 'Battery:  50 %, pretend' in (ui('label', None) and names('label'))))
        picture('5-status')
        press('Back')
        press('Wi-Fi: not connected')
        check('Wi-Fi is off', ui('label', 'Wi-Fi is off.'))
        press('Wi-Fi', 'toggle button')
        check('switched on it shows the networks, each once, the strongest first', ui('button', 'Home\nsignal 70 %', 9) and
              ui('button', 'Next: door <b>\nsignal 40 %') and ui('button', 'Cafe\nsignal 30 %, no password'))
        picture('10-wifi')
        press('Home\nsignal 70 %')
        check('it asks for the password', ui('label', 'Password for Home'))
        put('text', 'right one')
        press('Connect')
        check('and connects', until(lambda: (work / 'wifi-used').exists()) and ui('label', 'Connected.'))
        press('Next: door <b>\nsignal 40 %')
        put('text', 'wrong')
        press('Connect')
        check('a wrong password is said', ui('label', 'Not connected: Error: Secrets were required'))
        press('Settings', 'radio button')
        check('the settings say which Wi-Fi', ui('button', 'Wi-Fi: Home'))
        press('5G (off: 4G only)', 'toggle button')
        check('5G can be switched off', until(lambda: mm.modes == (8, 0)))
        press('Mobile data', 'toggle button')
        check('mobile data on', until(lambda: (work / 'data-on').exists()) and 'connection modify mobile-data connection.autoconnect yes' in (work / 'nm').read_text())
        press('Mobile data', 'toggle button')
        check('and off', until(lambda: not (work / 'data-on').exists()))
        picture('5-settings')

        seen = cursor()
        power_key()
        check('the power button makes the screen dark', light() == 'off' and not ui('drawing area', wait=1))
        check('without a mouse cursor', seen and not cursor())
        picture('9-dark')
        power_key()
        check('and lit again, locked', light() == 'on' and ui('drawing area') and ui('label', '1 new text'))
        picture('9-lock')
        slide(.5, .95)
        check('a touch in the middle does not unlock', ui('drawing area'))
        slide(.12, .5)
        check('half a slide does not unlock', ui('drawing area'))
        slide(.12, .95)
        check('a whole slide unlocks', not ui('drawing area', wait=1) and light() == 'on')
        power_key()
        call = mm.ring('+61400000001')
        check('an incoming call lights the screen without unlocking', ui('button', 'Answer') and light() == 'on' and not ui('drawing area', wait=1))
        mm.change(call, 7)
        check('and the lock is there again afterwards', ui('drawing area'))
        slide(.12, .95)
        p.terminate(); p.wait(5)
        with sqlite3.connect(db_file) as c:
            c.execute("insert or replace into settings(name, value) values('dark after', '8')")
            c.executemany('insert into contacts(name, number) values(?, ?)', [(f'Person {i:02}', f'04000001{i:02}') for i in range(40)])
        mm.text('+61400000001', 'waited in the modem', '2026-12-29T10:00:00+10')
        p = app()
        check('after a new start all is still there', ui('label', 'TPG 4G, signal 60 %', 15) and data('select body from texts') == [('waited in the modem',)])
        check('a text it has already is not announced again', until(lambda: not mm.sms) and
              not ui('label', 'New text from +61400000001', 1))
        press('Contacts', 'radio button')
        where = lambda: ui('button', 'Person 10').get_extents(Atspi.CoordType.SCREEN).y  # noqa: E731
        before = where()
        drag(500, 1600, 900)
        after = where()
        check(f'one finger scrolls the contacts ({before} to {after})', after < before - 400)
        check('and does not open one', not ui('dialog', wait=1))
        picture('11-scrolled')
        p.terminate(); p.wait(5)

        os.environ['IDLE'] = '50'   # everything goes dark in half the time
        p = app()
        check('5G stays off', ui('label', 'TPG 4G, signal 60 %', 15) and mm.modes == (8, 0))
        ask = 'org.freedesktop.ScreenSaver', '/org/freedesktop/ScreenSaver', 'org.freedesktop.ScreenSaver'
        wish = con.call_sync(*ask, 'Inhibit', S('(ss)', ('test', 'a video')), None, 0, 3000, None).unpack()[0]
        other = start(sys.executable, '-c', f"""import time
from gi.repository import Gio, GLib
c = Gio.bus_get_sync(Gio.BusType.SESSION); c.call_sync(*{ask}, 'Inhibit', GLib.Variant('(ss)', ('test', 'a film')), None, 0, 3000, None); time.sleep(9)""")
        con.call_sync(*ask, 'UnInhibit', S('(u)', (wish,)), None, 0, 3000, None)
        other.wait(15)
        check('it stays on while a program shows a video', light() == 'on')
        check('it goes dark after the time that was set', until(lambda: light() == 'off', 8))
        with sqlite3.connect(db_file) as c:
            c.execute("update settings set value = '120' where name = 'dark after'")
        p.terminate(); p.wait(5)
        p = app()
        ui('label', 'TPG 4G, signal 60 %', 15)
        call = mm.ring('+61400000001')
        time.sleep(3)
        check('the screen stays on while it rings', light() == 'on')
        press('Answer')
        check('at the ear it goes dark by itself', until(lambda: light() == 'off', 4))
        power_key()
        check('the power button shows the call', light() == 'on' and ui('button', 'Hang up'))
        press('Loudspeaker')
        time.sleep(3)
        check('on the loudspeaker it stays on', light() == 'on')
        press('Loudspeaker is on')
        check('back at the ear it goes dark', until(lambda: light() == 'off', 4))
        mm.change(call, 7)
        time.sleep(1)
        check('and stays dark when the other one hangs up', light() == 'off')
        power_key()
        check('then it is locked', ui('drawing area') and light() == 'on')
        check('and dark again if nobody unlocks it', until(lambda: light() == 'off', 9))
        p.terminate(); p.wait(5)
        check('ending the program gives the screen back', light() == 'on')
        p = app()
        check('still running', not time.sleep(2) and p.poll() is None)
    check('nothing rang and no call had sound while other programs could play', not (work / 'not-alone').exists())
    ok = True
except Exception:  # shown now, as closing the bus can end this process
    traceback.print_exc()
    picture('fail')
    desk = Atspi.get_desktop(0)
    for i in range(desk.get_child_count()):
        a = desk.get_child_at_index(i)
        print('sees', a.get_name(), [(w.get_role_name(), w.get_name()) for w in map(a.get_child_at_index, range(a.get_child_count()))])
finally:
    for c in reversed(children):
        c.terminate()
    errors.close()
    wrong = [x for x in (work / 'errors').read_text().splitlines() if 'dconf' not in x and 'accessibility' not in x and x.strip()]
    print('\n'.join(wrong[:25]))
    shutil.rmtree(work, ignore_errors=True)
print('PASS' if ok else 'FAIL', flush=True)
os._exit(not ok)
