// Pivuan Camera: photos and videos on a phone, with buttons for a finger. GStreamer and libcamera bring the picture.
//
// Photos go to Pictures and videos to Videos. Tap the picture to focus on that point; without a tap it focuses by itself when
// what it sees has changed. The camera, its light and the microphone are off whenever this window cannot be seen. A call ends a
// recording: the phone program has the microphone first (/usr/lib/old-phone/programs-sound).
//
// Both sensors sit sideways in the phone, with their top to the right. Photos are turned before they are saved; videos carry a
// note that they are to be shown turned. The front camera's picture is shown as in a mirror, but saved as others see it.
#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <linux/v4l2-controls.h>
#include <linux/videodev2.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

#include <gdk/gdkx.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <gst/app/gstappsink.h>
#include <gst/gst.h>
#include <gst/video/video.h>
#include <gst/video/videooverlay.h>
#include <gtk/gtk.h>

#include "dimlight.h"
#include "tonv12.h"

using std::string;

static const char LOOKS[] = R"(
@define-color page #000000; @define-color card #1f2b32; @define-color press #2f4450; @define-color ink #eef2f4; @define-color accent #5fb0dd;
window { background-color: @page; color: @ink; }
button { padding: 8px 18px; border: none; border-radius: 18px; background: @card; color: @ink; box-shadow: none; text-shadow: none; font-size: 11pt; min-height: 96px; }
button:active { background: @press; } button:disabled { opacity: .4; }
.tabs button { border-radius: 0; min-width: 190px; } .tabs button:checked { background: @accent; color: @page; }
.tabs button:first-child { border-radius: 18px 0 0 18px; } .tabs button:last-child { border-radius: 0 18px 18px 0; }
button.last { padding: 0; min-width: 170px; min-height: 170px; border-radius: 24px; }
button.take { min-width: 176px; min-height: 176px; padding: 0; border-radius: 100px; border: 10px solid #9fb0b9; background: #f6f8f9; }
button.take:active { background: #9fb0b9; }
button.take.video { background: #d8433b; } button.take.running { border-radius: 40px; background: #d8433b; border-color: #f6f8f9; }
.says { font-size: 11pt; } .running { color: #ff6b63; font-weight: bold; }
)";

static const char LIGHT[] = "/sys/class/leds/white:torch/brightness";
static const int LIGHT_FULL = 131;   // 200 mA, the most this phone's own software lets it have for longer than a flash
static const char CARD[] = "MotorolaG51";
static const guint64 KEEP_FREE = 300ull << 20;   // bytes left alone on the card

enum Mode { PHOTO, VIDEO };
enum What { NOTHING, PREVIEW, TAKING, RECORDING, ENDING };   // what the pipeline is doing

static struct {
    GtkApplication *app;
    GtkWidget *window, *picture, *take, *says, *last, *light, *side, *modes[2];
    GdkWindow *square = nullptr;   // around the point it focuses on, above the picture
    GstElement *pipe = nullptr;
    guint bus = 0, retry = 0, square_off = 0, ending = 0, says_off = 0;
    What what = NOTHING;
    Mode mode = PHOTO;
    int light_mode = 0;   // 0 off, 1 while a photo is taken, 2 on
    bool front = false;   // the camera beside the screen
    bool seen = false, lit = true;
    bool shown = false, covered = false;   // it is not put away; something lies over all of it, such as the lock
    string file, last_file;
    gint64 since = 0, touched = 0;
    guint wish = 0;       // our request that the screen stays on
    bool wishing = false;
    int saving = 0;       // photos on their way to the card
    int tries = 0;
} A;

static void show_preview();
static void stop(bool keep_lens = false);
static void end_recording();
static void show_light();

// ---------------------------------------------------------------- files

static bool write_number(const char *file, int n) {
    int f = open(file, O_WRONLY | O_CLOEXEC);
    if (f < 0) return false;
    string s = std::to_string(n);
    bool ok = write(f, s.data(), s.size()) == ssize_t(s.size());
    close(f);
    return ok;
}

static string read_line(const string &file) {
    std::ifstream in(file);
    string s;
    std::getline(in, s);
    return s;
}

static void light(bool on) {
    static int now = -1;
    if (now == on) return;
    now = on;
    write_number(LIGHT, on ? LIGHT_FULL : 0);
}

// A light left on would drain the battery and grow warm. This small process waits for the end of the program, however it ends.
static void guard_light() {
    int ends[2];
    if (access(LIGHT, W_OK) || pipe2(ends, O_CLOEXEC)) return;
    pid_t child = fork();
    if (child == 0) {
        if (fork() == 0) {
            close(ends[1]);
            setsid();
            for (int s : {SIGINT, SIGTERM, SIGHUP}) signal(s, SIG_IGN);
            prctl(PR_SET_NAME, "camera-light");
            char c;
            while (read(ends[0], &c, 1) < 0 && errno == EINTR) {}
            write_number(LIGHT, 0);
        }
        _exit(0);
    }
    close(ends[0]);   // the other end stays open as long as we live
    if (child > 0) waitpid(child, nullptr, 0);
}

static string folder(GUserDirectory which, const char *name) {
    const char *home = g_get_home_dir(), *set = g_get_user_special_dir(which);
    // A system without the settings for these folders answers with nothing, or with the home folder.
    string dir = set && strcmp(set, home) ? set : string(home) + "/" + name;
    g_mkdir_with_parents(dir.c_str(), 0755);
    return dir;
}

static string new_name(Mode mode) {
    char when[32];
    time_t t = time(nullptr);
    struct tm now;
    strftime(when, sizeof when, "%Y%m%d_%H%M%S", localtime_r(&t, &now));
    string start = mode == PHOTO ? folder(G_USER_DIRECTORY_PICTURES, "Pictures") + "/IMG_" : folder(G_USER_DIRECTORY_VIDEOS, "Videos") + "/VID_";
    string end = mode == PHOTO ? ".jpg" : ".mp4", name = start + when + end;
    for (int i = 2; !access(name.c_str(), F_OK); i++) name = start + when + "_" + std::to_string(i) + end;
    return name;
}

static guint64 free_space(const string &file) {
    struct statvfs v;
    string dir = file.substr(0, file.rfind('/'));
    return statvfs(dir.c_str(), &v) ? 0 : guint64(v.f_bavail) * v.f_frsize;
}

static void say(const string &text, int seconds = 0) {
    if (A.says_off) g_source_remove(A.says_off), A.says_off = 0;
    if (!A.window) return;
    gtk_label_set_text(GTK_LABEL(A.says), text.c_str());
    if (seconds) A.says_off = g_timeout_add_seconds(seconds, [](gpointer) -> gboolean {
        A.says_off = 0;
        gtk_label_set_text(GTK_LABEL(A.says), "");
        return G_SOURCE_REMOVE;
    }, nullptr);
}

// ---------------------------------------------------------------- focus

static string v4l_device(std::initializer_list<const char *> names) {
    for (int i = 0; i < 64; i++) {
        string n = std::to_string(i), name = read_line("/sys/class/video4linux/v4l-subdev" + n + "/name");
        for (const char *want : names) if (!name.compare(0, strlen(want), want)) return "/dev/v4l-subdev" + n;
    }
    return "";
}

// The sensors: the device tree says which way each one looks. libcamera calls them by their place in that tree.
static struct Sensor { string device, name; } sensors[2];   // back, front

static void find_sensors() {
    for (int i = 0; i < 64; i++) {
        string sys = "/sys/class/video4linux/v4l-subdev" + std::to_string(i) + "/device/of_node", way = read_line(sys + "/orientation");
        char path[PATH_MAX];
        if (way.size() != 4 || way[3] > 1 || !realpath(sys.c_str(), path)) continue;
        string place = path;
        size_t base = place.find("/base/");
        if (base != string::npos) sensors[way[3] == 0] = {"/dev/v4l-subdev" + std::to_string(i), place.substr(base)};
    }
}

// How much the sensor amplifies now, in its own steps of 1/32. 0: not known.
static int sensor_gain() {
    string device = sensors[A.front].device;
    int fd = device.empty() ? -1 : open(device.c_str(), O_RDWR | O_CLOEXEC);
    v4l2_control c = {V4L2_CID_ANALOGUE_GAIN, 0};
    if (fd >= 0) { if (ioctl(fd, VIDIOC_G_CTRL, &c)) c.value = 0; close(fd); }
    return c.value;
}

// The motor of the lens: 0 is far, 1023 near. While its device is open it has power and holds its place.
static struct Lens {
    int fd = -1, at = -1;
    bool woke = false;   // just switched on: it comes from its resting place, wherever that is
    void on() {
        if (fd >= 0) return;
        string device = v4l_device({"dw9719", "dw9800"});
        if (!device.empty()) fd = open(device.c_str(), O_RDWR | O_CLOEXEC);
        woke = true;
        if (fd >= 0 && at >= 0) set(at);
    }
    void off() {
        if (fd >= 0) close(fd);
        fd = -1;
    }
    void set(int position) {
        at = std::clamp(position, 0, 1023);
        v4l2_control c = {V4L2_CID_FOCUS_ABSOLUTE, at};
        if (fd >= 0) ioctl(fd, VIDIOC_S_CTRL, &c);
    }
} lens;

// Focus by contrast: the lens steps through its range and the sharpest place wins, then the same in small steps around it. That takes
// two seconds and shows, so it is only for the start and for a tap. By itself it focuses when the picture has lost its fine lines, and
// then climbs in small steps from where the lens is.
// It runs in the thread that brings the pictures. The lens moves on every third picture, while earlier ones are still on
// their way: which position a picture was taken at follows from its time.
// Measured on the G51: a room is sharp from 500 to 580, and below 400 nothing is.
static const int FAR = 320, NEAR = 1023, USUAL = 512, COARSE = 64, FINE = 16, CLIMB = 32;
static const gint64 SETTLE = 24000, FRAME = 33333;   // microseconds: the lens stands still; from the first light to the picture's time

static struct Focus {
    std::mutex lock;
    bool wanted = false;
    double x = .5, y = .5;     // where, in the picture as it is shown
    // The rest belongs to the pictures' thread.
    std::atomic<int> step{0};  // 0: not focusing; 1, 2: the whole range, then around the best; 3: climbing
    std::vector<int> plan;
    size_t next = 0;
    std::vector<std::pair<gint64, int>> moves;
    std::map<int, double> sharp;
    int frames = 0, wait = 0, quiet = 0;   // pictures until the lens moves on; pictures waited for; pictures since it was focused
    int home = -1;             // the last place that was found
    double fine = 0;           // fine_lines() when it was focused
    bool searched = false;     // the whole range, for this view
    int blurred = 0;           // looks in a row that found it far from sharp
    std::vector<double> was, focused;   // what the picture looked like: the last time, and when it was focused
    std::atomic<bool> done{false}, good{false};
    std::atomic<bool> gentle{false};   // a video: it waits longer before it focuses by itself
} focus;

static void ask_focus(double x, double y) {
    std::lock_guard<std::mutex> hold(focus.lock);
    focus.x = x, focus.y = y, focus.wanted = true;
}

// How sharp it is around a point: how much brightness changes from one pixel to the next, whatever the brightness.
static double sharpness(const GstVideoFrame &f, double x, double y) {
    int w = GST_VIDEO_FRAME_WIDTH(&f), h = GST_VIDEO_FRAME_HEIGHT(&f), stride = GST_VIDEO_FRAME_PLANE_STRIDE(&f, 0);
    const guint8 *data = static_cast<const guint8 *>(GST_VIDEO_FRAME_PLANE_DATA(&f, 0));
    int ww = w / 5, hh = h / 5;
    // The picture is shown turned to the left by a quarter: its left is the sensor's top, its top the sensor's right.
    int x0 = std::clamp(int((1 - y) * w) - ww / 2, 0, w - ww), y0 = std::clamp(int(x * h) - hh / 2, 0, h - hh);
    guint64 change = 0, light = 0, n = 0;
    for (int j = y0; j < y0 + hh; j += 2) {
        const guint8 *p = data + size_t(j) * stride + size_t(x0) * 4 + 1;   // green
        for (int i = 0; i + 3 < ww; i += 2) {
            int d = p[i * 4] + p[i * 4 + 4] - p[i * 4 + 8] - p[i * 4 + 12];
            change += guint64(d * d), light += p[i * 4], n++;
        }
    }
    double mean = double(light) / double(n) + 2;
    return double(change) / double(n) / (mean * mean);
}

// The picture as 8 x 6 patches of brightness, each compared with all: moving the phone changes them, more light does not.
static std::vector<double> look(const GstVideoFrame &f) {
    int w = GST_VIDEO_FRAME_WIDTH(&f), h = GST_VIDEO_FRAME_HEIGHT(&f), stride = GST_VIDEO_FRAME_PLANE_STRIDE(&f, 0);
    const guint8 *data = static_cast<const guint8 *>(GST_VIDEO_FRAME_PLANE_DATA(&f, 0));
    std::vector<double> v(48);
    double all = 0;
    for (int j = 0; j < 6; j++) for (int i = 0; i < 8; i++) {
        double sum = 0;
        for (int b = 0; b < 8; b++) for (int a = 0; a < 8; a++)
            sum += data[size_t((j * 8 + b) * h / 48) * stride + size_t((i * 8 + a) * w / 64) * 4 + 1];
        v[j * 8 + i] = sum / 64;
        all += sum / 64;
    }
    for (double &d : v) d /= all / 48 + 2;
    return v;
}

static double differ(const std::vector<double> &a, const std::vector<double> &b) {
    if (a.size() != b.size()) return 9;
    double d = 0;
    for (size_t i = 0; i < a.size(); i++) d += fabs(a[i] - b[i]);
    return d / double(a.size());
}

// How much of the detail is fine: changes from one pixel to the next against changes over eight. It falls when the picture blurs,
// and depends little on what is in the picture.
static double fine_lines(const GstVideoFrame &f) {
    int w = GST_VIDEO_FRAME_WIDTH(&f), h = GST_VIDEO_FRAME_HEIGHT(&f), stride = GST_VIDEO_FRAME_PLANE_STRIDE(&f, 0);
    const guint8 *data = static_cast<const guint8 *>(GST_VIDEO_FRAME_PLANE_DATA(&f, 0));
    double fine = 0, wide = 0;
    for (int j = h / 4; j < h * 3 / 4; j += 6) {
        const guint8 *p = data + size_t(j) * stride + size_t(w / 4) * 4 + 1;
        int last = -1;
        for (int i = 0; i + 8 <= w / 2; i += 8, p += 32) {
            int sum = 0;
            for (int k = 0; k < 8; k++) sum += p[k * 4];
            for (int k = 0; k < 6; k += 2) { int d = p[k * 4] + p[k * 4 + 4] - p[k * 4 + 8] - p[k * 4 + 12]; fine += d * d; }
            if (last >= 0) wide += double(sum - last) * (sum - last) / 16;
            last = sum;
        }
    }
    return fine / (wide + 1);
}

static void begin_climb() {
    focus.step = 3, focus.next = 0, focus.frames = 0, focus.wait = 0;
    focus.sharp.clear();
    focus.moves = {{0, lens.at}};   // it stands there already
    focus.plan = {lens.at, lens.at + CLIMB <= NEAR ? lens.at + CLIMB : lens.at - CLIMB};
}

static void begin_step(int step, int from, int to, int by) {
    focus.step = step, focus.next = 0, focus.frames = 0, focus.wait = 0;
    focus.plan.clear();
    if (step == 1) focus.sharp.clear(), focus.moves.clear();
    for (int p = std::max(from, FAR); p <= std::min(to, NEAR); p += by) focus.plan.push_back(p);
}

static void begin_middle() { std::lock_guard<std::mutex> hold(focus.lock); focus.x = focus.y = .5; }

static void focus_frame(const GstVideoFrame &f, gint64 time) {
    double x, y;
    bool wanted;
    {
        std::lock_guard<std::mutex> hold(focus.lock);
        x = focus.x, y = focus.y, wanted = focus.wanted;
        focus.wanted = false;
    }
    if (lens.fd < 0) return;
    if (wanted) begin_step(1, FAR, NEAR, COARSE);
    if (!focus.step) {
        // By itself: when the picture stands still, and is less sharp than it was, or quite another one.
        if (++focus.quiet % 5) return;
        auto now = look(f);
        double fine = fine_lines(f);
        const auto before = focus.was;
        bool still = differ(now, before) < .05;
        focus.was = now;
        focus.wait = still ? focus.wait + 1 : 0;
        if (focus.focused.empty()) {   // the start
            if (focus.wait == 2) { begin_middle(); begin_step(1, FAR, NEAR, COARSE); }
            return;
        }
        if (focus.quiet == 10) focus.focused = now;
        if (focus.quiet >= 10 && differ(now, focus.focused) < .3) focus.fine = std::max(focus.fine, fine);
        double change = differ(now, focus.focused), left = fine / (focus.fine + 1e-9);
        focus.blurred = left < .4 ? focus.blurred + 1 : 0;
        if (g_getenv("CAMERA_DEBUG")) g_message("focus: moved %.3f, change %.2f, fine %.3f, %.2f of what it was", differ(now, before), change, fine, left);
        if (focus.quiet < (focus.gentle ? 60 : 30)) return;
        if (focus.gentle && focus.blurred >= 20 && focus.quiet >= 150) { /* moving all the time, and nothing sharp for three seconds */ }
        else {
            if (focus.wait < 3) return;
            if (left > .9) { if (change > .3) focus.focused = now, focus.searched = false; return; }   // as sharp as before
            if (left > (change > .3 ? .75 : .55)) return;
        }
        focus.blurred = 0;
        if (change > .3) focus.searched = false;
        begin_middle();
        begin_climb();
        return;
    }
    // Where was the lens for this picture? Only if it stood still all the while.
    gint64 begin = time - FRAME, end = time + FRAME / 2;
    for (size_t i = focus.moves.size(); i-- > 0;) {
        if (focus.moves[i].first > end) continue;
        if (focus.moves[i].first + SETTLE <= begin) {
            double s = sharpness(f, x, y);
            auto it = focus.sharp.find(focus.moves[i].second);
            if (it == focus.sharp.end()) focus.sharp[focus.moves[i].second] = s;
            else it->second = (it->second + s) / 2;
        }
        break;
    }
    if (focus.next < focus.plan.size()) {
        if (focus.frames-- > 0) return;
        bool far_away = lens.woke || abs(lens.at - focus.plan[focus.next]) > COARSE;   // a long way: it swings for a while
        lens.woke = false;
        lens.set(focus.plan[focus.next++]);
        focus.moves.push_back({g_get_monotonic_time() + (far_away ? 80000 : 0), lens.at});
        focus.frames = far_away ? 4 : 2;
        return;
    }
    // All positions tried: once their pictures are here, or do not come.
    if (!focus.sharp.count(focus.plan.back()) && ++focus.wait < 15) return;
    if (focus.sharp.empty()) { focus.step = 0; return; }
    auto best = std::max_element(focus.sharp.begin(), focus.sharp.end(), [](auto &a, auto &b) { return a.second < b.second; });
    auto worst = std::min_element(focus.sharp.begin(), focus.sharp.end(), [](auto &a, auto &b) { return a.second < b.second; });
    bool good = best->second > worst->second * (focus.step == 3 ? 1.05 : 1.2);
    if (g_getenv("CAMERA_DEBUG")) {
        string s;
        for (auto &p : focus.sharp) s += " " + std::to_string(p.first) + ":" + std::to_string(p.second);
        g_message("focus step %d:%s -> %d", int(focus.step), s.c_str(), good ? best->first : -1);
    }
    if (good && focus.step == 1) return begin_step(2, best->first - COARSE + FINE, best->first + COARSE - FINE, FINE);
    int place = best->first;
    if (focus.step == 3) {
        // On, in the direction in which it gets sharper, until it gets less sharp again.
        int next = best == focus.sharp.begin() ? place - CLIMB : best == std::prev(focus.sharp.end()) ? place + CLIMB : -1;
        if (good && next >= FAR && next <= NEAR && focus.sharp.size() < 12) { focus.plan.push_back(next), focus.wait = 0; return; }
        if (!good) {
            place = focus.plan[0];
            // Far from sharp, every step looks the same. Then the whole range, once for each view.
            if (!focus.searched) { focus.searched = true; return begin_step(1, FAR, NEAR, COARSE); }
        } else if (best != focus.sharp.begin() && best != std::prev(focus.sharp.end())) {   // the top lies between the steps
            double a = std::prev(best)->second, b = best->second, c = std::next(best)->second;
            place += int(CLIMB * std::clamp((a - c) / (2 * (a - 2 * b + c) - 1e-9), -.5, .5));
        }
    } else if (!good) place = USUAL;   // nothing to hold on to, such as a white wall
    lens.set(place);
    focus.home = place;
    focus.step = 0, focus.wait = 0, focus.quiet = 0;
    focus.focused = focus.was = look(f);
    focus.fine = 0;   // measured again once the lens stands still
    focus.good = good, focus.done = true;
}

static std::atomic<int> skip{0};   // the first pictures: brightness and colours are not found yet

static GstPadProbeReturn on_frame(GstPad *pad, GstPadProbeInfo *info, gpointer) {
    if (skip > 0) { skip--; return GST_PAD_PROBE_DROP; }
    GstBuffer *buffer = GST_PAD_PROBE_INFO_BUFFER(info);
    GstVideoInfo v;
    GstCaps *caps = gst_pad_get_current_caps(pad);
    bool ok = caps && gst_video_info_from_caps(&v, caps);
    if (caps) gst_caps_unref(caps);
    GstVideoFrame f;
    if (!ok || !gst_video_frame_map(&f, &v, buffer, GST_MAP_READ)) return GST_PAD_PROBE_OK;
    GstElement *element = gst_pad_get_parent_element(pad);
    gint64 time = g_get_monotonic_time() - FRAME;
    if (element && GST_BUFFER_PTS_IS_VALID(buffer))
        time = gint64((GST_BUFFER_PTS(buffer) + gst_element_get_base_time(element)) / 1000);
    if (element) gst_object_unref(element);
    focus_frame(f, time);
    gst_video_frame_unmap(&f);
    return GST_PAD_PROBE_OK;
}

// The square around the point. The picture is a window of its own, above anything GTK draws; so is this, and it is only a frame.
static void hide_square() {
    if (A.square_off) g_source_remove(A.square_off), A.square_off = 0;
    if (A.square) gdk_window_hide(A.square);
}

static void show_square(double x, double y, const char *colour, int ms) {
    const int side = 200, edge = 6;
    GdkWindow *over = gtk_widget_get_window(A.picture);
    if (!over) return;
    if (!A.square) {
        GdkWindowAttr a = {};
        a.window_type = GDK_WINDOW_CHILD, a.wclass = GDK_INPUT_OUTPUT, a.width = a.height = side;
        A.square = gdk_window_new(over, &a, 0);
        cairo_rectangle_int_t all = {0, 0, side, side}, in = {edge, edge, side - 2 * edge, side - 2 * edge};
        cairo_region_t *shape = cairo_region_create_rectangle(&all), *none = cairo_region_create();
        cairo_region_subtract_rectangle(shape, &in);
        gdk_window_shape_combine_region(A.square, shape, 0, 0);
        gdk_window_input_shape_combine_region(A.square, none, 0, 0);
        cairo_region_destroy(shape), cairo_region_destroy(none);
    }
    GdkRGBA c;
    gdk_rgba_parse(&c, colour);
G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    gdk_window_set_background_rgba(A.square, &c);
G_GNUC_END_IGNORE_DEPRECATIONS
    gdk_window_move(A.square, int(x) - side / 2, int(y) - side / 2);
    gdk_window_show(A.square);
    gdk_window_raise(A.square);
    gdk_window_invalidate_rect(A.square, nullptr, FALSE);
    XClearWindow(GDK_WINDOW_XDISPLAY(A.square), GDK_WINDOW_XID(A.square));
    if (A.square_off) g_source_remove(A.square_off);
    A.square_off = g_timeout_add(ms, [](gpointer) -> gboolean { A.square_off = 0; hide_square(); return G_SOURCE_REMOVE; }, nullptr);
}

// The part of the area that the picture fills: it keeps its shape.
static void picture_place(double &x, double &y, double &w, double &h) {
    double aw = gtk_widget_get_allocated_width(A.picture), ah = gtk_widget_get_allocated_height(A.picture);
    double shape = A.mode == PHOTO ? 1536. / 2032 : 1080. / 1920;
    w = std::min(aw, ah * shape), h = w / shape, x = (aw - w) / 2, y = (ah - h) / 2;
}

static gboolean tap(GtkWidget *, GdkEventButton *e, gpointer) {
    A.touched = g_get_monotonic_time();
    if (e->type != GDK_BUTTON_PRESS) return TRUE;
    if (A.what == NOTHING) { A.tries = 0; show_preview(); return TRUE; }
    double x, y, w, h;
    picture_place(x, y, w, h);
    if ((A.what != PREVIEW && A.what != RECORDING) || lens.fd < 0 || e->x < x || e->y < y || e->x > x + w || e->y > y + h) return TRUE;
    ask_focus((e->x - x) / w, (e->y - y) / h);
    show_square(e->x, e->y, "#f6f8f9", 4000);
    return TRUE;
}

// ---------------------------------------------------------------- the photo

static void put16(string &s, unsigned v) { s += char(v & 255), s += char(v >> 8 & 255); }
static void put32(string &s, unsigned v) { put16(s, v & 65535), put16(s, v >> 16); }

// When and with what it was taken, as photo programs expect it (Exif). No place: this program does not know it.
static string exif() {
    char when[32];
    time_t t = time(nullptr);
    struct tm now;
    strftime(when, sizeof when, "%Y:%m:%d %H:%M:%S", localtime_r(&t, &now));
    string model = read_line("/sys/firmware/devicetree/base/model"), make = "Motorola";
    model = model.substr(0, model.find('\0'));
    if (!model.compare(0, make.size() + 1, make + " ")) model = model.substr(make.size() + 1);
    if (model.empty()) model = "Phone";
    make += '\0', model += '\0';
    string date = string(when) + '\0', table = "II*", rest;
    table += '\0';
    put32(table, 8);
    const unsigned entries = 5, start = 8 + 2 + entries * 12 + 4;
    auto text = [&](unsigned tag, const string &value) {
        put16(table, tag), put16(table, 2), put32(table, unsigned(value.size()));
        if (value.size() <= 4) { table += value + string(4 - value.size(), '\0'); return; }
        put32(table, start + unsigned(rest.size()));
        rest += value;
        if (rest.size() & 1) rest += '\0';
    };
    put16(table, entries);
    text(0x10f, make), text(0x110, model);
    put16(table, 0x112), put16(table, 3), put32(table, 1), put32(table, 1);   // the right way up
    text(0x132, date);
    put16(table, 0x8769), put16(table, 4), put32(table, 1), put32(table, start + unsigned(rest.size()));
    put32(table, 0);
    unsigned at = start + unsigned(rest.size());
    put16(rest, 1), put16(rest, 0x9003), put16(rest, 2), put32(rest, unsigned(date.size())), put32(rest, at + 2 + 12 + 4), put32(rest, 0);
    rest += date;
    string body = string("Exif\0\0", 6) + table + rest, part = "\xff\xe1";
    part += char((body.size() + 2) >> 8), part += char((body.size() + 2) & 255);
    return part + body;
}

struct Still { std::vector<dim::Bytes> frames; int width, height; bool calm; string file; GdkPixbuf *small = nullptr; string wrong; };

static void set_last(GdkPixbuf *small, const string &file) {
    if (!A.window) return;
    if (small) {
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 170, 170);
        cairo_t *c = cairo_create(s);
        cairo_arc(c, 24, 24, 24, M_PI, 1.5 * M_PI), cairo_arc(c, 146, 24, 24, 1.5 * M_PI, 2 * M_PI);
        cairo_arc(c, 146, 146, 24, 0, .5 * M_PI), cairo_arc(c, 24, 146, 24, .5 * M_PI, M_PI);
        cairo_clip(c);
        gdk_cairo_set_source_pixbuf(c, small, (170 - gdk_pixbuf_get_width(small)) / 2., (170 - gdk_pixbuf_get_height(small)) / 2.);
        cairo_paint(c);
        cairo_destroy(c);
        gtk_button_set_image(GTK_BUTTON(A.last), gtk_image_new_from_surface(s));
        cairo_surface_destroy(s);
    } else
        gtk_button_set_image(GTK_BUTTON(A.last), gtk_image_new_from_icon_name("video-x-generic", GTK_ICON_SIZE_DIALOG));
    gtk_button_set_always_show_image(GTK_BUTTON(A.last), TRUE);
    A.last_file = file;
    gtk_widget_set_sensitive(A.last, !file.empty());
}

static GdkPixbuf *small_one(GdkPixbuf *full) {   // fills the button
    double by = 170. / std::min(gdk_pixbuf_get_width(full), gdk_pixbuf_get_height(full));
    return gdk_pixbuf_scale_simple(full, int(gdk_pixbuf_get_width(full) * by + .5), int(gdk_pixbuf_get_height(full) * by + .5), GDK_INTERP_BILINEAR);
}

static gboolean photo_saved(gpointer data) {
    Still *s = static_cast<Still *>(data);
    A.saving--;
    if (!s->wrong.empty()) say("The photo could not be saved: " + s->wrong, 8);
    else if (s->small) set_last(s->small, s->file);
    if (s->small) g_object_unref(s->small);
    delete s;
    g_application_release(G_APPLICATION(A.app));
    return G_SOURCE_REMOVE;
}

static void save_photo(Still *s) {   // in a thread of its own
    dim::Bytes picture = std::move(s->frames[0]);
    s->frames.erase(s->frames.begin());
    const int w = s->width, h = s->height;
    if (!s->frames.empty()) dim::merge(picture, s->frames, w, h);
    s->frames.clear(), s->frames.shrink_to_fit();
    if (s->calm) dim::calm_colours(picture, w, h);
    // A quarter turn to the left, in blocks that fit the processor's cache.
    const gssize across = -gssize(h) * 3;
    std::vector<guint8> rgb(size_t(w) * h * 3);
    dim::share((h + 31) / 32, [&](int from, int to) {
        for (int y0 = from * 32; y0 < to * 32; y0 += 32) for (int x0 = 0; x0 < w; x0 += 32)
            for (int y = y0; y < std::min(y0 + 32, h); y++) {
                const guint8 *p = &picture[(size_t(y) * w + x0) * 4];
                guint8 *o = &rgb[(size_t(w - 1 - x0) * h + size_t(y)) * 3];
                for (int x = x0; x < std::min(x0 + 32, w); x++, p += 4, o += across) o[0] = p[0], o[1] = p[1], o[2] = p[2];
            }
    });
    dim::Bytes().swap(picture);
    GdkPixbuf *p = gdk_pixbuf_new_from_data(rgb.data(), GDK_COLORSPACE_RGB, FALSE, 8, h, w, h * 3, nullptr, nullptr);
    gchar *jpeg = nullptr;
    gsize size = 0;
    GError *e = nullptr;
    if (gdk_pixbuf_save_to_buffer(p, &jpeg, &size, "jpeg", &e, "quality", "93", nullptr) && size > 2) {
        // Under a name of its own until it is complete.
        string part = s->file + ".part", info = exif();
        FILE *f = fopen(part.c_str(), "wbe");
        bool ok = f && fwrite(jpeg, 1, 2, f) == 2 && fwrite(info.data(), 1, info.size(), f) == info.size() &&
                  fwrite(jpeg + 2, 1, size - 2, f) == size - 2 && !fflush(f) && !fsync(fileno(f));
        int why = errno;
        if (f && fclose(f)) ok = false;
        if (!ok || rename(part.c_str(), s->file.c_str())) s->wrong = g_strerror(ok ? errno : why), unlink(part.c_str());
        else s->small = small_one(p);
    } else s->wrong = e ? e->message : "no picture";
    g_clear_error(&e);
    g_free(jpeg);
    g_object_unref(p);
    g_idle_add(photo_saved, s);
}

static gboolean photo_taken(gpointer) {   // the frame has been copied
    if (A.what != TAKING) return G_SOURCE_REMOVE;   // the window was left meanwhile; the photo is saved all the same
    stop(A.seen && A.lit);
    show_preview();
    return G_SOURCE_REMOVE;
}

// The pictures for a photo: the first ones are too dark or too bright. The photo is the first after the brightness stands still;
// in dim light, that and the next three.
static struct { int frames; double was; int steady; int wanted; bool over; string file; Still *still; } shot;

static GstFlowReturn on_still(GstAppSink *sink, gpointer) {
    GstSample *sample = gst_app_sink_pull_sample(sink);
    if (!sample) return GST_FLOW_EOS;
    GstVideoInfo v;
    GstVideoFrame f;
    if (!shot.over && gst_video_info_from_caps(&v, gst_sample_get_caps(sample)) && gst_video_frame_map(&f, &v, gst_sample_get_buffer(sample), GST_MAP_READ)) {
        const int w = v.width, h = v.height, stride = GST_VIDEO_FRAME_PLANE_STRIDE(&f, 0);
        const guint8 *data = static_cast<const guint8 *>(GST_VIDEO_FRAME_PLANE_DATA(&f, 0));
        if (!shot.still) {
            double sum = 0;
            for (int j = 0; j < 64; j++) for (int i = 0; i < 64; i++) sum += data[size_t(j * h / 64) * stride + size_t(i * w / 64) * 4 + 1];
            sum = sum / 4096 + 1;
            shot.steady = fabs(sum - shot.was) < .02 * shot.was ? shot.steady + 1 : 0;
            shot.was = sum;
            if (++shot.frames >= 45 || (shot.frames >= 8 && shot.steady >= 3)) {
                int gain = sensor_gain();
                shot.wanted = gain >= 8 * 32 ? 4 : 1;
                shot.still = new Still{{}, w, h, gain >= 3 * 32, shot.file, nullptr, ""};
                if (g_getenv("CAMERA_DEBUG")) g_message("photo after %d pictures, brightness %.1f, gain %.1f", shot.frames, sum, gain / 32.);
            }
        }
        if (shot.still) {
            shot.still->frames.emplace_back(size_t(w) * h * 4);
            for (int y = 0; y < h; y++) memcpy(&shot.still->frames.back()[size_t(y) * w * 4], data + size_t(y) * stride, size_t(w) * 4);
            if (int(shot.still->frames.size()) == shot.wanted) {
                shot.over = true;
                g_idle_add([](gpointer) -> gboolean { light(A.light_mode == 2); return G_SOURCE_REMOVE; }, nullptr);
                g_thread_unref(g_thread_new("save", [](gpointer s) -> gpointer { save_photo(static_cast<Still *>(s)); return nullptr; }, shot.still));
                shot.still = nullptr;
                g_idle_add(photo_taken, nullptr);
            }
        }
        gst_video_frame_unmap(&f);
    }
    gst_sample_unref(sample);
    return GST_FLOW_OK;
}

// ---------------------------------------------------------------- the pipeline

static gboolean on_bus(GstBus *, GstMessage *m, gpointer) {
    if (GST_MESSAGE_TYPE(m) == GST_MESSAGE_ERROR) {
        GError *e = nullptr;
        gchar *more = nullptr;
        gst_message_parse_error(m, &e, &more);
        g_warning("%s (%s)", e->message, more ? more : "");
        What was = A.what;
        g_error_free(e), g_free(more);
        A.bus = 0;   // this watch ends with our answer
        if (was == RECORDING || was == ENDING) {
            say("The recording stopped by itself", 8);
            string file = A.file;
            stop();
            set_last(nullptr, file);
        } else stop();
        // It may be in use for a moment longer, by a program that just ended.
        if (++A.tries < 4) A.retry = g_timeout_add(700, [](gpointer) -> gboolean { A.retry = 0; show_preview(); return G_SOURCE_REMOVE; }, nullptr);
        else say("The camera does not start. Tap here to try again.");
        return G_SOURCE_REMOVE;
    }
    if (GST_MESSAGE_TYPE(m) == GST_MESSAGE_EOS && A.what == ENDING) {
        string file = A.file;
        A.bus = 0;
        stop(true);
        set_last(nullptr, file);
        say("Video saved", 3);
        show_preview();
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static void sound_route(const char *how) {
    const char *args[] = {"/usr/lib/old-phone/call-sound", how, nullptr};
    if (const char *other = g_getenv("CALL_SOUND")) args[0] = other;   // for the test
    g_spawn_sync(nullptr, const_cast<char **>(args), nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
}

static string quiet_file() { return string(g_get_user_runtime_dir()) + "/old-phone-quiet"; }   // there while it rings, and in a call
static bool calling() { return !access(quiet_file().c_str(), F_OK); }

static void stop(bool keep_lens) {
    if (A.retry) g_source_remove(A.retry), A.retry = 0;
    if (A.ending) g_source_remove(A.ending), A.ending = 0;
    if (A.bus) g_source_remove(A.bus), A.bus = 0;
    hide_square();
    bool sound = A.what == RECORDING || A.what == ENDING, taking = A.what == TAKING;
    if (A.pipe) {
        gst_element_set_state(A.pipe, GST_STATE_NULL);
        gst_object_unref(A.pipe);
        A.pipe = nullptr;
    }
    if (taking && !shot.over) {   // no photo after all
        delete shot.still;
        shot.still = nullptr, shot.over = true;
        A.saving--;
        g_application_release(G_APPLICATION(A.app));
    }
    // In a call the microphone is the call's: hands off.
    if (sound && !calling()) sound_route("record-end");
    if (sound && A.window) gtk_style_context_remove_class(gtk_widget_get_style_context(A.take), "running");
    if (focus.step && focus.home >= 0) lens.set(focus.home);   // not where the search happens to be
    focus.step = 0, focus.quiet = 0, focus.done = false;
    A.what = NOTHING;
    if (!keep_lens) light(false), lens.off();
}

static bool start(const string &text, What what) {
    GError *e = nullptr;
    A.pipe = gst_parse_launch(text.c_str(), &e);
    if (e) {   // also when only one part of it is missing
        g_warning("%s", e->message);
        g_clear_error(&e);
        if (A.pipe) gst_object_unref(A.pipe), A.pipe = nullptr;
    }
    if (!A.pipe) { A.what = NOTHING, A.tries = 9; say("A part of GStreamer is missing", 8); return false; }
    skip = 5;
    if (GstElement *q = gst_bin_get_by_name(GST_BIN(A.pipe), "look")) {
        GstPad *pad = gst_element_get_static_pad(q, "sink");
        gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER, on_frame, nullptr, nullptr);
        gst_object_unref(pad), gst_object_unref(q);
    }
    if (GstElement *s = gst_bin_get_by_name(GST_BIN(A.pipe), "screen")) {
        gst_video_overlay_set_window_handle(GST_VIDEO_OVERLAY(s), GDK_WINDOW_XID(gtk_widget_get_window(A.picture)));
        gst_video_overlay_handle_events(GST_VIDEO_OVERLAY(s), FALSE);
        gst_object_unref(s);
    }
    GstBus *bus = gst_element_get_bus(A.pipe);
    A.bus = gst_bus_add_watch(bus, on_bus, nullptr);
    gst_object_unref(bus);
    A.what = what;
    focus.gentle = what == RECORDING;
    if (A.front) lens.off();   // the front one has no motor
    else lens.on();
    gst_element_set_state(A.pipe, GST_STATE_PLAYING);
    return true;
}

// Widths whose lines are a multiple of 64 bytes go from the graphics chip to the screen without being copied.
static string source(What what) {
    const char *other = g_getenv("CAMERA_SOURCE");   // for the test: a picture without a camera
    const string &name = sensors[A.front].name;
    string text = other ? other : name.empty() ? "libcamerasrc" : "libcamerasrc camera-name=\"" + name + "\"";
    const char *size = A.front ? "width=2080,height=1560" : "width=2032,height=1536";
    if (what == TAKING) size = A.front ? "width=4192,height=3120" : "width=4064,height=3072";
    else if (A.mode == VIDEO) {
        size = "width=1920,height=1080";
        if (!other) text += " ae-exposure-mode=short";   // 30 pictures a second also in dim light (the tuning files, s5kjn1.yaml and s5k3l6.yaml)
    }
    return text + " ! video/x-raw,format=RGBx,framerate=30/1," + size;
}

static string screen() {
    const char *other = g_getenv("CAMERA_SCREEN");
    // A quarter turn to the left; the front one then as in a mirror, which together is a flip over one diagonal.
    return string(" ! ") + (other ? other : "glimagesink name=screen sync=false rotate-method=") + (other ? "" : A.front ? "upper-right-diagonal" : "counterclockwise");
}

static void show_preview() {
    if (A.what != NOTHING || !A.seen || !A.lit) return;
    if (A.retry) g_source_remove(A.retry), A.retry = 0;
    light(A.light_mode == 2);
    start(source(PREVIEW) + " ! queue name=look max-size-buffers=2 leaky=downstream" + screen(), PREVIEW);
}

static void take_photo() {
    // While it is focusing, the photo waits for the end of that.
    static int waits;
    if (focus.step && lens.fd >= 0 && waits < 25) {
        if (!waits++) say("Focusing...", 2);
        g_timeout_add(100, [](gpointer) -> gboolean { if (A.what == PREVIEW && A.mode == PHOTO) take_photo(); else waits = 0; return G_SOURCE_REMOVE; }, nullptr);
        return;
    }
    waits = 0;
    string file = new_name(PHOTO);
    if (free_space(file) < KEEP_FREE) return say("The card is full", 6);
    if (A.saving >= 2) return say("One moment, saving", 2);   // up to 250 MB of memory each
    stop(true);
    light(A.light_mode > 0);
    shot = {0, 0, 0, 1, false, file, nullptr};
    if (!start(source(TAKING) + " ! appsink name=still max-buffers=2 drop=true sync=false", TAKING)) return;
    A.saving++;
    g_application_hold(G_APPLICATION(A.app));   // until it is saved, also when the window is closed
    GstElement *sink = gst_bin_get_by_name(GST_BIN(A.pipe), "still");
    GstAppSinkCallbacks calls = {};
    calls.new_sample = on_still;
    gst_app_sink_set_callbacks(GST_APP_SINK(sink), &calls, nullptr, nullptr);
    gst_object_unref(sink);
}

static void start_recording() {
    if (calling()) return say("Not during a call", 4);
    A.file = new_name(VIDEO);
    if (free_space(A.file) < 2 * KEEP_FREE) return say("The card is full", 6);
    stop(true);
    light(A.light_mode == 2);
    sound_route("record");
    const char *mic = g_getenv("CAMERA_MICROPHONE");
    gchar *place = g_strescape(A.file.c_str(), nullptr);
    string text = source(RECORDING) + " ! queue name=look max-size-buffers=3 ! tee name=t"
        " t. ! queue max-size-buffers=2 leaky=downstream" + screen() +
        " t. ! queue max-size-buffers=3 ! tonv12 ! queue max-size-buffers=6"
        " ! x264enc speed-preset=ultrafast threads=4 bframes=0 b-adapt=false rc-lookahead=0 bitrate=14000 key-int-max=30 ! video/x-h264,profile=baseline,stream-format=avc"
        " ! taginject tags=\"image-orientation=(string)rotate-270\" ! queue max-size-time=3000000000 max-size-buffers=0 max-size-bytes=0"
        " ! mp4mux name=file fragment-duration=1000 fragment-mode=first-moov-then-finalise ! filesink location=\"" + place + "\" " +
        (mic ? mic : "alsasrc device=hw:" + string(CARD) + ",1 provide-clock=false buffer-time=400000 latency-time=20000") +
        " ! queue max-size-time=3000000000 max-size-buffers=0 max-size-bytes=0 ! audioconvert ! audioresample ! audio/x-raw,format=F32LE,rate=48000,channels=1"
        // Without rumble; quiet voices louder, and loud ones not distorted.
        " ! audiocheblimit mode=high-pass cutoff=100 poles=4 ! volume volume=5 ! audiodynamic characteristics=soft-knee mode=compressor threshold=0.3 ratio=0.2 ! audioconvert"
        " ! avenc_aac bitrate=96000 ! aacparse ! file.";
    g_free(place);
    if (!start(text, RECORDING)) { sound_route("record-end"); return; }
    A.since = g_get_monotonic_time();
    gtk_style_context_add_class(gtk_widget_get_style_context(A.take), "running");
}

static void end_recording() {
    if (A.what != RECORDING) return;
    A.what = ENDING;
    say("Saving...");
    gst_element_send_event(A.pipe, gst_event_new_eos());
    A.ending = g_timeout_add_seconds(5, [](gpointer) -> gboolean {   // what is on the card plays, only without its index
        A.ending = 0;
        string file = A.file;
        stop(true);
        set_last(nullptr, file);
        say("Video saved", 3);
        show_preview();
        return G_SOURCE_REMOVE;
    }, nullptr);
}

// The window is gone or dark: everything off at once. A recording gets its end first.
static void leave() {
    if (A.what == RECORDING || A.what == ENDING) {
        if (A.what == RECORDING) gst_element_send_event(A.pipe, gst_event_new_eos());
        A.what = ENDING;
        if (A.bus) g_source_remove(A.bus), A.bus = 0;
        GstBus *bus = gst_element_get_bus(A.pipe);
        if (GstMessage *m = gst_bus_timed_pop_filtered(bus, 3 * GST_SECOND, GstMessageType(GST_MESSAGE_EOS | GST_MESSAGE_ERROR))) gst_message_unref(m);
        gst_object_unref(bus);
        string file = A.file;
        stop();
        set_last(nullptr, file);
        say("Video saved", 6);
    } else stop();
}

// ---------------------------------------------------------------- the screen

static void stay_lit(bool want) {
    if (want == A.wishing) return;
    A.wishing = want;
    GDBusConnection *bus = g_application_get_dbus_connection(G_APPLICATION(A.app));
    if (!bus) return;
    auto call = [bus](const char *method, GVariant *with, const char *back) {
        return g_dbus_connection_call_sync(bus, "org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver", method, with,
                                           back ? G_VARIANT_TYPE(back) : nullptr, G_DBUS_CALL_FLAGS_NO_AUTO_START, 500, nullptr, nullptr);
    };
    GVariant *r = want ? call("Inhibit", g_variant_new("(ss)", "Pivuan Camera", "The camera is in use"), "(u)")
                       : A.wish ? call("UnInhibit", g_variant_new("(u)", A.wish), nullptr) : nullptr;
    if (want && r) g_variant_get(r, "(u)", &A.wish);
    if (!want) A.wish = 0;
    if (r) g_variant_unref(r);
}

static bool screen_lit() {
    static string file;
    if (file.empty()) {
        file = "-";
        if (GDir *d = g_dir_open("/sys/class/backlight", 0, nullptr)) {
            if (const char *n = g_dir_read_name(d)) file = string("/sys/class/backlight/") + n + "/bl_power";
            g_dir_close(d);
        }
    }
    string s = read_line(file);
    return s.empty() || s == "0";
}

static void check() {
    bool on = A.seen && A.lit;
    if (!on && A.what != NOTHING && A.what != TAKING) leave();
    if (!on && A.light_mode == 2) A.light_mode = 0, show_light();   // it does not come on again by itself
    if (on && A.what == NOTHING && !A.retry && A.tries < 4) show_preview();
}

// Can the owner see the picture? X tells when a window is covered completely, but a program that fills the screen often leaves a
// line of it free. So another program with a large window in front counts as well; the keyboard and the menu do not.
static bool can_be_seen() {
    if (!A.shown || A.covered) return false;
    if (gtk_window_is_active(GTK_WINDOW(A.window))) return true;
    GdkDisplay *d = gtk_widget_get_display(A.window);
    bool behind = false;
    gdk_x11_display_error_trap_push(d);   // it may vanish while we ask
G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    GdkWindow *front = gdk_screen_get_active_window(gtk_widget_get_screen(A.window));
G_GNUC_END_IGNORE_DEPRECATIONS
    if (front && front != gtk_widget_get_window(A.window)) {
        int w = gdk_window_get_width(front), h = gdk_window_get_height(front);
        behind = w * h > gtk_widget_get_allocated_width(A.window) * gtk_widget_get_allocated_height(A.window) / 4;
    }
    if (front) g_object_unref(front);
    gdk_x11_display_error_trap_pop_ignored(d);
    return !behind;
}

static void look_around() {
    bool seen = can_be_seen(), lit = screen_lit();
    if (seen == A.seen && lit == A.lit) return;
    A.seen = seen, A.lit = lit, A.tries = 0;
    if (seen && lit) A.touched = g_get_monotonic_time();
    check();
}

static gboolean every_now(gpointer) {   // four times a second
    static int n = 0;
    if (!A.window) return G_SOURCE_REMOVE;
    look_around();
    if (A.what == RECORDING) {
        int s = int((g_get_monotonic_time() - A.since) / G_USEC_PER_SEC);
        char text[32];
        snprintf(text, sizeof text, "\u25cf  %d:%02d", s / 60, s % 60);
        say(text);
        if (n % 8 == 0 && free_space(A.file) < KEEP_FREE) end_recording(), say("The card is full", 8);
    }
    if (focus.done.exchange(false) && A.square_off) {   // only after a tap
        int x, y;
        gdk_window_get_position(A.square, &x, &y);
        show_square(x + 100, y + 100, focus.good ? "#5fd38a" : "#ff6b63", 700);
    }
    // For two minutes after the last touch, and as long as it records.
    if (n++ % 4 == 0) stay_lit(A.what == RECORDING || (A.what != NOTHING && g_get_monotonic_time() - A.touched < 120 * G_USEC_PER_SEC));
    if (A.what == PREVIEW && A.tries && n % 8 == 0) A.tries = 0;
    return G_SOURCE_CONTINUE;
}

static void press(GtkButton *, gpointer) {
    A.touched = g_get_monotonic_time();
    if (A.what == RECORDING) end_recording();
    else if (A.what == PREVIEW && A.mode == PHOTO) take_photo();
    else if (A.what == PREVIEW) start_recording();
}

static void show_light() {
    static const char *const names[] = {"Light: off", "Light: photo", "Light: on"};
    gtk_button_set_label(GTK_BUTTON(A.light), names[A.light_mode]);
    gtk_widget_set_sensitive(A.light, !A.front);   // it shines to the back
}

static void next_light(GtkButton *, gpointer) {
    A.touched = g_get_monotonic_time();
    A.light_mode = (A.light_mode + 1) % 3;
    if (A.light_mode == 1 && A.mode == VIDEO) A.light_mode = 2;
    show_light();
    if (A.what == PREVIEW || A.what == RECORDING) light(A.light_mode == 2);
}

static void set_mode(GtkToggleButton *b, gpointer which) {
    Mode mode = Mode(GPOINTER_TO_INT(which));
    if (!gtk_toggle_button_get_active(b) || mode == A.mode) return;
    A.touched = g_get_monotonic_time();
    if (A.what != PREVIEW && A.what != NOTHING) {   // first finish what it does
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(A.modes[A.mode]), TRUE);
        return;
    }
    A.mode = mode;
    GtkStyleContext *c = gtk_widget_get_style_context(A.take);
    if (mode == VIDEO) gtk_style_context_add_class(c, "video");
    else gtk_style_context_remove_class(c, "video");
    if (mode == VIDEO && A.light_mode == 1) A.light_mode = 0, show_light();
    stop(true);
    show_preview();
}

static void other_side(GtkButton *, gpointer) {
    A.touched = g_get_monotonic_time();
    if (A.what != PREVIEW && A.what != NOTHING) return;   // first finish what it does
    A.front = !A.front, A.light_mode = 0, A.tries = 0;
    show_light();
    gtk_button_set_label(GTK_BUTTON(A.side), A.front ? "Back" : "Front");
    stop();
    show_preview();
}

static void open_last(GtkButton *, gpointer) {
    if (A.last_file.empty() || A.what == RECORDING || A.what == ENDING) return;
    GFile *f = g_file_new_for_path(A.last_file.c_str());
    gchar *uri = g_file_get_uri(f);
    GError *e = nullptr;
    if (!g_app_info_launch_default_for_uri(uri, nullptr, &e)) say(e->message, 6), g_clear_error(&e);
    g_free(uri);
    g_object_unref(f);
}

// The newest of what is there already, for the button that shows it.
static void find_last() {
    string newest;
    time_t when = 0;
    for (const string &dir : {folder(G_USER_DIRECTORY_PICTURES, "Pictures"), folder(G_USER_DIRECTORY_VIDEOS, "Videos")}) {
        DIR *d = opendir(dir.c_str());
        if (!d) continue;
        while (dirent *e = readdir(d)) {
            string name = e->d_name;
            bool ours = (!name.compare(0, 4, "IMG_") && name.size() > 8 && !name.compare(name.size() - 4, 4, ".jpg")) ||
                        (!name.compare(0, 4, "VID_") && name.size() > 8 && !name.compare(name.size() - 4, 4, ".mp4"));
            struct stat st;
            if (ours && !stat((dir + "/" + name).c_str(), &st) && st.st_mtime >= when) when = st.st_mtime, newest = dir + "/" + name;
        }
        closedir(d);
    }
    if (newest.empty()) return;
    GdkPixbuf *p = newest[newest.size() - 1] == 'g' ? gdk_pixbuf_new_from_file_at_scale(newest.c_str(), 170, -1, TRUE, nullptr) : nullptr;
    set_last(p, newest);
    if (p) g_object_unref(p);
}

static GtkWidget *styled(GtkWidget *w, const char *name) {
    gtk_style_context_add_class(gtk_widget_get_style_context(w), name);
    return w;
}

static void build(GApplication *, gpointer) {
    if (A.window) { gtk_window_present(GTK_WINDOW(A.window)); return; }
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, LOOKS, -1, nullptr);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    A.window = gtk_application_window_new(A.app);
    gtk_window_set_title(GTK_WINDOW(A.window), "Camera");
    gtk_window_set_icon_name(GTK_WINDOW(A.window), "pivuan-camera");
    gtk_window_set_default_size(GTK_WINDOW(A.window), 900, 1500);
    gtk_window_maximize(GTK_WINDOW(A.window));
    GtkWidget *all = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(A.window), all);

    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16), *tabs = styled(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0), "tabs");
    g_object_set(top, "margin", 14, nullptr);
    GtkRadioButton *first = nullptr;
    for (int i : {PHOTO, VIDEO}) {
        A.modes[i] = gtk_radio_button_new_with_label_from_widget(first, i == PHOTO ? "Photo" : "Video");
        first = GTK_RADIO_BUTTON(A.modes[i]);
        gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(A.modes[i]), FALSE);
        g_signal_connect(A.modes[i], "toggled", G_CALLBACK(set_mode), GINT_TO_POINTER(i));
        gtk_box_pack_start(GTK_BOX(tabs), A.modes[i], FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(top), tabs, FALSE, FALSE, 0);
    A.light = gtk_button_new();
    show_light();
    g_signal_connect(A.light, "clicked", G_CALLBACK(next_light), nullptr);
    if (!access(LIGHT, W_OK)) gtk_box_pack_end(GTK_BOX(top), A.light, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(all), top, FALSE, FALSE, 0);

    A.picture = gtk_drawing_area_new();
    gtk_widget_add_events(A.picture, GDK_BUTTON_PRESS_MASK);
    g_signal_connect(A.picture, "button-press-event", G_CALLBACK(tap), nullptr);
    g_signal_connect(A.picture, "draw", G_CALLBACK(+[](GtkWidget *, cairo_t *c, gpointer) -> gboolean {
        cairo_set_source_rgb(c, 0, 0, 0);
        cairo_paint(c);
        return TRUE;
    }), nullptr);
    gtk_box_pack_start(GTK_BOX(all), A.picture, TRUE, TRUE, 0);

    A.says = styled(gtk_label_new(""), "says");
    gtk_widget_set_size_request(A.says, -1, 56);
    gtk_label_set_ellipsize(GTK_LABEL(A.says), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(all), A.says, FALSE, FALSE, 0);

    GtkWidget *bottom = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    g_object_set(bottom, "margin", 20, nullptr);
    A.last = styled(gtk_button_new(), "last");
    gtk_widget_set_sensitive(A.last, FALSE);
    g_signal_connect(A.last, "clicked", G_CALLBACK(open_last), nullptr);
    A.take = styled(gtk_button_new(), "take");
    g_signal_connect(A.take, "clicked", G_CALLBACK(press), nullptr);
    gtk_widget_set_valign(A.last, GTK_ALIGN_CENTER), gtk_widget_set_valign(A.take, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(bottom), A.last, FALSE, FALSE, 20);
    gtk_box_set_center_widget(GTK_BOX(bottom), A.take);
    A.side = gtk_button_new_with_label("Front");   // says where it goes
    gtk_widget_set_size_request(A.side, 170, -1);
    gtk_widget_set_valign(A.side, GTK_ALIGN_CENTER);
    g_signal_connect(A.side, "clicked", G_CALLBACK(other_side), nullptr);
    if (!sensors[0].name.empty() && !sensors[1].name.empty()) gtk_box_pack_end(GTK_BOX(bottom), A.side, FALSE, FALSE, 20);
    gtk_box_pack_start(GTK_BOX(all), bottom, FALSE, FALSE, 0);

    // Fully behind something (another program, the lock) or put away: the camera is off.
    gtk_widget_add_events(A.window, GDK_VISIBILITY_NOTIFY_MASK);
    g_signal_connect(A.window, "visibility-notify-event", G_CALLBACK(+[](GtkWidget *, GdkEventVisibility *e, gpointer) -> gboolean {
        A.covered = e->state == GDK_VISIBILITY_FULLY_OBSCURED;
        look_around();
        return FALSE;
    }), nullptr);
    for (const char *event : {"map-event", "unmap-event"}) g_signal_connect(A.window, event, G_CALLBACK(+[](GtkWidget *, GdkEvent *e, gpointer) -> gboolean {
        A.shown = e->type == GDK_MAP;
        look_around();
        return FALSE;
    }), nullptr);
    g_signal_connect(A.window, "delete-event", G_CALLBACK(+[](GtkWidget *, GdkEvent *, gpointer) -> gboolean {
        A.shown = A.seen = false;
        if (A.what != TAKING) leave();   // a photo is finished first
        return FALSE;
    }), nullptr);
    g_signal_connect(A.window, "destroy", G_CALLBACK(+[](GtkWidget *, gpointer) {   // the program ends once the last photo is saved
        if (A.square_off) { g_source_remove(A.square_off); A.square_off = 0; }
        if (A.says_off) { g_source_remove(A.says_off); A.says_off = 0; }
        A.window = nullptr;
        A.square = nullptr;
    }), nullptr);

    // A call: the microphone is needed at once.
    GFile *q = g_file_new_for_path(quiet_file().c_str());
    GFileMonitor *watch = g_file_monitor_file(q, G_FILE_MONITOR_NONE, nullptr, nullptr);
    if (watch) g_signal_connect(watch, "changed", G_CALLBACK(+[](GFileMonitor *, GFile *, GFile *, GFileMonitorEvent, gpointer) {
        if (!calling() || (A.what != RECORDING && A.what != ENDING)) return;
        leave();
        check();
    }), nullptr);
    g_object_unref(q);

    A.touched = g_get_monotonic_time();
    find_last();
    gtk_widget_show_all(A.window);
    gtk_widget_grab_focus(A.take);
    g_timeout_add(250, every_now, nullptr);
}

int main(int argc, char **argv) {
    guard_light();   // before there are threads
    // The graphics chip turns the sensor's data into colours, and puts them on the screen.
    g_setenv("LIBCAMERA_SOFTISP_MODE", "gpu", FALSE);
    g_setenv("LIBCAMERA_LOG_LEVELS", "*:ERROR", FALSE);
    g_setenv("GST_GL_PLATFORM", "egl", FALSE);
    g_setenv("GST_GL_API", "gles2", FALSE);
    g_set_prgname("pivuan-camera");
    g_set_application_name("Camera");
    gst_init(&argc, &argv);
    gst_element_register(nullptr, "tonv12", GST_RANK_NONE, to_nv12_get_type());
    find_sensors();
    A.front = sensors[0].name.empty() && !sensors[1].name.empty();
    A.app = gtk_application_new("org.pivuan.Camera", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(A.app, "activate", G_CALLBACK(build), nullptr);
    for (int s : {SIGINT, SIGTERM, SIGHUP})
        g_unix_signal_add(s, [](gpointer) -> gboolean { A.seen = false; leave(); g_application_quit(G_APPLICATION(A.app)); return G_SOURCE_REMOVE; }, nullptr);
    int result = g_application_run(G_APPLICATION(A.app), argc, argv);
    if (A.what != NOTHING) leave();
    for (int i = 0; A.saving > 0 && i < 200; i++) { g_main_context_iteration(nullptr, FALSE); g_usleep(50000); }   // a photo on its way
    light(false);
    lens.off();
    return result;
}
