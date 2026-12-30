// The phone program: calls, texts, contacts and settings in one window, and the signal icon in the tray.
// It talks to ModemManager over D-Bus and keeps its data in ~/.local/share/old-phone/phone.db (SQLite), readable by
// the user only. Incoming texts are deleted from the modem once they are safely in that file.
// Text from outside (texts, numbers, names) is only ever shown as plain text, never as markup.
#include <gtk/gtk.h>
#include <gtk/gtkdebug.h>
#include <gdk/gdkx.h>
#include <glib-unix.h>
#include <X11/Xatom.h>
#include <X11/XKBlib.h>
#include <X11/Xutil.h>
#include <X11/XF86keysym.h>
#include <X11/extensions/sync.h>
#include <X11/extensions/XInput2.h>
#include <X11/extensions/XTest.h>
#include <sqlite3.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <algorithm>
#include <cstring>
#include <ctime>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

using std::string;
using Row = std::vector<string>;

static const char MM[] = "org.freedesktop.ModemManager1", ROOT[] = "/org/freedesktop/ModemManager1";
#define IF_MODEM "org.freedesktop.ModemManager1.Modem"
#define IF_PROPS "org.freedesktop.DBus.Properties"

// ---------------------------------------------------------------- data

static sqlite3 *db;

static bool sql(const char *text, const Row &args = {}, const std::function<void(const Row &)> &each = nullptr) {
    sqlite3_stmt *st = nullptr;
    if (sqlite3_prepare_v2(db, text, -1, &st, nullptr) != SQLITE_OK) {
        g_warning("database: %s", sqlite3_errmsg(db));
        return false;
    }
    for (size_t i = 0; i < args.size(); i++)
        sqlite3_bind_text(st, int(i) + 1, args[i].data(), int(args[i].size()), SQLITE_TRANSIENT);
    int rc;
    std::vector<Row> rows;
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        Row row;
        for (int i = 0; i < sqlite3_column_count(st); i++) {
            auto p = reinterpret_cast<const char *>(sqlite3_column_text(st, i));
            row.emplace_back(p ? p : "");
        }
        rows.push_back(row);
    }
    if (rc != SQLITE_DONE) g_warning("database: %s", sqlite3_errmsg(db));
    sqlite3_finalize(st);
    if (each) for (auto &r : rows) each(r);
    return rc == SQLITE_DONE;
}

static string one(const char *text, const Row &args = {}) {
    string v;
    sql(text, args, [&](const Row &r) { v = r[0]; });
    return v;
}

static bool open_data() {
    string dir = string(g_get_user_data_dir()) + "/old-phone";
    g_mkdir_with_parents(dir.c_str(), 0700);
    mode_t old = umask(077);
    int rc = sqlite3_open((dir + "/phone.db").c_str(), &db);
    umask(old);
    return rc == SQLITE_OK &&
           sql("CREATE TABLE IF NOT EXISTS contacts(id INTEGER PRIMARY KEY, name TEXT, number TEXT)") &&
           // stamp: the time the network gave the text; with it, the same text is never kept twice
           sql("CREATE TABLE IF NOT EXISTS texts(id INTEGER PRIMARY KEY, number TEXT, key TEXT, incoming INTEGER, "
               "time INTEGER, stamp TEXT, body TEXT, state TEXT, seen INTEGER)") &&
           sql("CREATE UNIQUE INDEX IF NOT EXISTS once ON texts(number, stamp, body) WHERE incoming = 1") &&
           sql("CREATE TABLE IF NOT EXISTS calls(id INTEGER PRIMARY KEY, number TEXT, incoming INTEGER, "
               "answered INTEGER, time INTEGER, seconds INTEGER)") &&
           sql("CREATE TABLE IF NOT EXISTS settings(name TEXT PRIMARY KEY, value TEXT)") &&
           // Files from before there was a list of missed calls: those calls are no news.
           (one("SELECT count(*) FROM pragma_table_info('calls') WHERE name = 'seen'") != "0" ||
            sql("ALTER TABLE calls ADD COLUMN seen INTEGER DEFAULT 1"));
}

static string setting(const string &name, const string &otherwise = "") {
    string v = one("SELECT value FROM settings WHERE name = ?", {name});
    return v.empty() ? otherwise : v;
}

static void keep(const string &name, const string &value) {
    sql("INSERT OR REPLACE INTO settings(name, value) VALUES(?, ?)", {name, value});
}

// Incoming, not answered and not refused either. calls.answered: 0 no, 1 yes, 2 refused.
#define MISSED "incoming = 1 AND answered = 0"
static int unseen_texts() { return atoi(one("SELECT count(*) FROM texts WHERE incoming = 1 AND seen = 0").c_str()); }
static int unseen_calls() { return atoi(one("SELECT count(*) FROM calls WHERE " MISSED " AND seen = 0").c_str()); }

static string clean(const string &number) {   // what may be dialled: digits, * and #, and + at the start
    string v;
    for (char c : number)
        if (g_ascii_isdigit(c) || c == '*' || c == '#' || (c == '+' && v.empty())) v += c;
    return v;
}

// The same for 0412 345 678 and +61412345678. Short codes and sender names stay as they are.
static string key(const string &number) {
    string v;
    for (char c : number)
        if (g_ascii_isdigit(c)) v += c;
        else if (g_ascii_isalpha(c)) return number;
    return v.size() > 9 ? v.substr(v.size() - 9) : v.empty() ? number : v;
}

static string name_of(const string &number) {
    string found, k = key(number);
    sql("SELECT name, number FROM contacts", {}, [&](const Row &r) { if (key(r[1]) == k) found = r[0]; });
    return !found.empty() ? found : number.empty() ? "Hidden number" : number;
}

static string when(const string &seconds) {
    time_t t = atoll(seconds.c_str()), now = time(nullptr);
    tm a = *localtime(&t), b = *localtime(&now);
    char s[40];
    strftime(s, sizeof s, a.tm_yday == b.tm_yday && a.tm_year == b.tm_year ? "%H:%M" : "%d %b %H:%M", &a);
    return s;
}

// ---------------------------------------------------------------- state and widgets

struct Call { string path, number; bool incoming = false, answered = false, refused = false; int state = 0; time_t start = 0; };

static struct {
    GtkApplication *app;
    GDBusConnection *bus;
    string modem;                       // its path, or nothing
    int bars = -1;                      // -1 no modem, 0 no network, 1 to 4
    string kind, words = "Starting";
    std::set<string> done;              // texts that have been handled
    std::map<string, Call> calls;
    string shown;                       // the call on the screen
    string talk;                        // the conversation on the screen
    string sound = "off";               // where the call's sound goes: off, earpiece or speaker
    int earpiece = 60, speaker = 70, system = 70;   // the volumes, 0 to 100: calls in the earpiece, calls on the loudspeaker, the rest
    GPid ring = 0;                      // the program that rings
    bool ring_more = false;             // again and again, for a call; else once, to hear it
    string ringback;                    // where the tone is heard that says it rings at the other end; nothing: it is not
    int ring_fails = 0;
    guint ring_later = 0, ring_once = 0;
    string folder;                      // where a new ringtone is looked for
    bool dark = false, locked = false;  // the screen is off; it has to be unlocked
    bool all_modes = true, data = false, updating = false;   // 5G allowed; mobile data on; a switch is being set by the program
    double slide = 0;                   // how far the finger has slid to unlock, 0 to 1
    gint64 lit = 0;                     // when the screen was last switched on
    guint clock = 0, fit = 0, louder = 0, slid = 0;
    int icon_size = 64, dark_after = 120;   // seconds; 0: never
    int brightness = -1;                    // 0 to 100, or -1: this screen has no light to set
    guint light = 0;
    bool only_missed = false, looks_dark = true;
    std::map<string, GtkWidget *> tabs, badges;   // the buttons of the bar at the bottom, by page
    Display *keys = nullptr;            // a connection of its own for the side keys
    std::vector<GtkWidget *> dialogs;   // the open ones
    GtkWidget *window, *top, *pages, *bar, *dial, *dial_name, *recent, *threads, *lines, *body, *send, *title, *people, *status,
        *who, *what, *answer, *hangup, *loud, *note, *lines_box, *signal, *volumes, *shade, *shade_box, *shade_clock, *shade_date,
        *shade_news, *slider, *settings, *with_radio, *with_5g, *with_data, *with_wifi, *networks, *wifi_line, *dark_line, *tone_line, *tones, *files,
        *call_name, *call_slider, *system_slider, *sound_sliders[3];
    GtkStatusIcon *icon, *wifi_icon;
    int wifi = -1, wifi_size = 64;      // the strength of the Wi-Fi network in use, 0 to 100, or -1: none
} A;

static gboolean poll(gpointer), watch_browser(gpointer);
static void set_modes(bool with_5g), set_switch(GtkWidget *w, bool on), show_data(), show_badges(), looked(), open_page(const string &);
static void set_dark(bool dark), show_recent(), show_threads(), show_lines(), show_people(), show_status(), show_call(), draw_icon(), draw_wifi(), who_gets_fingers(), set_turned(bool);

static void say(const string &text) {   // for some seconds, over the page
    static guint timer;
    if (timer) g_source_remove(timer);
    timer = 0;
    gtk_label_set_text(GTK_LABEL(A.note), text.c_str());
    gtk_widget_set_visible(A.note, !text.empty());
    if (!text.empty()) timer = g_timeout_add_seconds(8, [](gpointer) -> gboolean {
        timer = 0;
        gtk_widget_hide(A.note);
        return G_SOURCE_REMOVE;
    }, nullptr);
}

// Runs f just after the press, not during it: f may open a dialog or remove the button itself, and programs that work
// the buttons from outside (the on-screen keyboard's helper, the test) must not have to wait for that.
static void on_click(GtkWidget *w, std::function<void()> f, const char *signal = "clicked") {
    using F = std::function<void()>;
    g_signal_connect_data(w, signal, G_CALLBACK(+[](GtkWidget *, gpointer p) {
        g_idle_add([](gpointer q) -> gboolean {
            std::unique_ptr<F> f(static_cast<F *>(q));
            (*f)();
            return G_SOURCE_REMOVE;
        }, new F(*static_cast<F *>(p)));
    }), new F(std::move(f)), [](gpointer p, GClosure *) { delete static_cast<F *>(p); }, GConnectFlags(0));
}

static GtkWidget *button(const char *text, std::function<void()> f, const char *style = nullptr) {
    GtkWidget *b = gtk_button_new_with_label(text);
    if (style) gtk_style_context_add_class(gtk_widget_get_style_context(b), style);
    on_click(b, std::move(f));
    return b;
}

static GtkWidget *image(const char *name, int size, const char *style = nullptr) {
    GtkWidget *i = gtk_image_new_from_icon_name(name, GTK_ICON_SIZE_DIALOG);
    gtk_image_set_pixel_size(GTK_IMAGE(i), size);
    if (style) gtk_style_context_add_class(gtk_widget_get_style_context(i), style);
    return i;
}

// A button with only a picture. The name is for the test and for programs that read the screen aloud.
static GtkWidget *picture_button(const char *icon, const char *name, std::function<void()> f, const char *style = nullptr) {
    GtkWidget *b = button("", std::move(f), style);
    gtk_container_remove(GTK_CONTAINER(b), gtk_bin_get_child(GTK_BIN(b)));
    gtk_container_add(GTK_CONTAINER(b), image(icon, 56));
    atk_object_set_name(gtk_widget_get_accessible(b), name);
    gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
    return b;
}

static GtkWidget *label(const string &text, double x = 0, const char *style = nullptr) {
    GtkWidget *l = gtk_label_new(text.c_str());
    gtk_label_set_xalign(GTK_LABEL(l), float(x));
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
    if (style) gtk_style_context_add_class(gtk_widget_get_style_context(l), style);
    return l;
}

static GtkWidget *box(bool upright, int gap = 8) {
    return gtk_box_new(upright ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL, gap);
}

static void add(GtkWidget *b, GtkWidget *w, bool wide = false) { gtk_box_pack_start(GTK_BOX(b), w, wide, wide, 0); }

static GtkWidget *scrolled(GtkWidget *w) {
    GtkWidget *s = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(s), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(s), w);
    return s;
}

static void empty(GtkWidget *w) {
    gtk_container_foreach(GTK_CONTAINER(w), [](GtkWidget *c, gpointer) { gtk_widget_destroy(c); }, nullptr);
}

static string text_of(GtkWidget *entry) { return gtk_entry_get_text(GTK_ENTRY(entry)); }

static void go(const char *page) { gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(A.tabs[page]), TRUE); }

// Room for fingers around what a dialog holds.
static void roomy(GtkWidget *dialog) {
    gtk_window_set_default_size(GTK_WINDOW(dialog), 900, -1);
    gtk_container_set_border_width(GTK_CONTAINER(dialog), 24);
    gtk_box_set_spacing(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), 16);
    gtk_style_context_add_class(gtk_widget_get_style_context(dialog), "dialog");
}

// Waits for the answer of a dialog.
static int run(GtkWidget *d) {
    A.dialogs.push_back(d);
    int r = gtk_dialog_run(GTK_DIALOG(d));
    A.dialogs.erase(std::remove(A.dialogs.begin(), A.dialogs.end(), d), A.dialogs.end());
    return r;
}

// During a call an open dialog waits behind it, with what is typed in it: as a modal window it would keep the call's buttons from working.
static void dialogs_aside(bool aside) {
    for (GtkWidget *d : A.dialogs) {
        gtk_window_set_modal(GTK_WINDOW(d), !aside);
        gtk_window_set_transient_for(GTK_WINDOW(d), aside ? nullptr : GTK_WINDOW(A.window));
        if (!aside) gtk_window_present(GTK_WINDOW(d));
    }
}

static bool ask(const string &question, const char *yes) {
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(A.window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                                          "%s", question.c_str());
    gtk_dialog_add_buttons(GTK_DIALOG(d), "Cancel", GTK_RESPONSE_CANCEL, yes, GTK_RESPONSE_YES, nullptr);
    roomy(d);
    int r = run(d);
    gtk_widget_destroy(d);
    return r == GTK_RESPONSE_YES;
}

// ---------------------------------------------------------------- D-Bus

using Done = std::function<void(GVariant *, const string &)>;   // the answer, or null and what went wrong

static void call_bus(const char *who, const string &path, const char *iface, const char *method, GVariant *args, Done done, int seconds) {
    g_dbus_connection_call(A.bus, who, path.c_str(), iface, method, args, nullptr, G_DBUS_CALL_FLAGS_NO_AUTO_START, seconds * 1000, nullptr, [](GObject *o, GAsyncResult *r, gpointer p) {
        std::unique_ptr<Done> f(static_cast<Done *>(p));
        GError *e = nullptr;
        GVariant *v = g_dbus_connection_call_finish(G_DBUS_CONNECTION(o), r, &e);
        string wrong;
        if (e) {
            g_dbus_error_strip_remote_error(e);
            wrong = e->message;
            g_error_free(e);
        }
        if (*f) (*f)(v, wrong);
        else if (!wrong.empty()) g_warning("ModemManager: %s", wrong.c_str());
        if (v) g_variant_unref(v);
    }, new Done(std::move(done)));
}

static void call_mm(const string &path, const char *iface, const char *method, GVariant *args, Done done = nullptr, int seconds = 25) {
    call_bus(MM, path, iface, method, args, std::move(done), seconds);
}

static string get_string(GVariant *dict, const char *name) {
    const char *s = nullptr;
    return dict && g_variant_lookup(dict, name, "&s", &s) ? s : "";
}

static void properties(const string &path, const char *iface, std::function<void(GVariant *)> f) {
    call_mm(path, IF_PROPS, "GetAll", g_variant_new("(s)", iface), [f](GVariant *v, const string &) {
        if (!v) return;
        GVariant *d = g_variant_get_child_value(v, 0);
        f(d);
        g_variant_unref(d);
    });
}

// ---------------------------------------------------------------- texts

static void fetch_text(const string &path) {
    if (A.done.count(path)) return;
    properties(path, "org.freedesktop.ModemManager1.Sms", [path](GVariant *d) {
        guint32 state = 0, type = 0;
        g_variant_lookup(d, "State", "u", &state);
        g_variant_lookup(d, "PduType", "u", &type);
        // Only whole, delivered texts. A long one comes in parts and changes to "received" (3) at the end.
        if (type != 1 || state != 3 || A.done.count(path)) return;
        A.done.insert(path);
        string number = get_string(d, "Number"), body = get_string(d, "Text"), stamp = get_string(d, "Timestamp");
        if (body.empty()) body = "(This message has no text. It may be a picture message.)";
        if (!sql("INSERT OR IGNORE INTO texts(number, key, incoming, time, stamp, body, state, seen) "
                 "VALUES(?, ?, 1, ?, ?, ?, 'received', 0)",
                 {number, key(number), std::to_string(time(nullptr)), stamp, body})) {
            say("A text could not be saved. It stays in the modem.");
            return;
        }
        bool is_new = sqlite3_changes(db) > 0;
        call_mm(A.modem, IF_MODEM ".Messaging", "Delete", g_variant_new("(o)", path.c_str()));
        // ModemManager could not delete it last time and still lists it: no news.
        if (!is_new) return;
        gtk_window_set_urgency_hint(GTK_WINDOW(A.window), TRUE);
        say("New text from " + name_of(number));
        if (A.talk == key(number)) show_lines();
        show_threads();
        draw_icon();
    });
}

static void send_text(const string &number, const string &body) {
    if (A.modem.empty()) return say("No modem.");
    sql("INSERT INTO texts(number, key, incoming, time, stamp, body, state, seen) VALUES(?, ?, 0, ?, '', ?, 'sending', 1)",
        {number, key(number), std::to_string(time(nullptr)), body});
    string id = std::to_string(sqlite3_last_insert_rowid(db));
    auto finish = [id](const string &path, const string &wrong) {
        sql("UPDATE texts SET state = ? WHERE id = ?", {wrong.empty() ? "sent" : "NOT SENT", id});
        if (!wrong.empty()) say("The text was not sent: " + wrong);
        if (!path.empty()) call_mm(A.modem, IF_MODEM ".Messaging", "Delete", g_variant_new("(o)", path.c_str()));
        show_lines();
        show_threads();
    };
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "number", g_variant_new_string(number.c_str()));
    g_variant_builder_add(&b, "{sv}", "text", g_variant_new_string(body.c_str()));
    call_mm(A.modem, IF_MODEM ".Messaging", "Create", g_variant_new("(a{sv})", &b), [finish](GVariant *v, const string &wrong) {
        if (!v) return finish("", wrong);
        const char *p;
        g_variant_get(v, "(&o)", &p);
        string path = p;
        A.done.insert(path);
        call_mm(path, "org.freedesktop.ModemManager1.Sms", "Send", nullptr,
                [finish, path](GVariant *, const string &wrong) { finish(path, wrong); }, 120);
    });
    show_lines();
    show_threads();
}

// ---------------------------------------------------------------- calls

// Leads the call's sound to the earpiece or the loudspeaker. Before the call starts, as the sound opens with it.
// "off": no call; what programs play, and the ringing, goes to the loudspeaker.
static void run_sound(const char *what) {
    const char *args[] = {"/usr/lib/old-phone/call-sound", A.sound.c_str(), what, nullptr};
    if (const char *other = g_getenv("CALL_SOUND")) args[0] = other;   // for the test
    char **env = g_get_environ();
    env = g_environ_setenv(env, "EARPIECE", std::to_string(A.earpiece).c_str(), TRUE);
    env = g_environ_setenv(env, "SPEAKER", std::to_string(A.speaker).c_str(), TRUE);
    env = g_environ_setenv(env, "SYSTEM", std::to_string(A.system).c_str(), TRUE);
    int status = 0;
    GError *e = nullptr;
    // It takes a moment only, and has to be done before the next step.
    bool ok = g_spawn_sync(nullptr, const_cast<char **>(args), env, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, nullptr, &status, &e) &&
              g_spawn_check_wait_status(status, &e);
    if (!ok) g_warning("call sound: %s", e ? e->message : "failed");
    g_clear_error(&e);
    g_strfreev(env);
}

// Other programs play through PulseAudio, and only while there is no call and nothing rings: the loudspeaker takes one player
// at a time. Off at once, before the bell or the call. On a moment later, when what played has let go of the loudspeaker.
static void programs_sound(bool on) {
    static int now = -1;
    if (now == on) return;
    now = on;
    const char *args[] = {"/usr/lib/old-phone/programs-sound", on ? "on" : "off", nullptr};
    if (const char *other = g_getenv("PROGRAMS_SOUND")) args[0] = other;   // for the test
    g_spawn_sync(nullptr, const_cast<char **>(args), nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
}

static void programs_play_on() {
    static guint later = 0;
    if (later) g_source_remove(later);
    later = g_timeout_add(700, [](gpointer) -> gboolean {
        later = 0;
        if (A.sound == "off" && !A.ring && !A.ring_more && A.calls.empty()) programs_sound(true);
        return G_SOURCE_REMOVE;
    }, nullptr);
}

static void set_sound(const string &where) {
    if (where == A.sound) return;
    if (where != "off") programs_sound(false);
    A.sound = where;
    run_sound(nullptr);
}

static const char BELL[] = "/usr/share/old-phone/ring.wav";   // one "ring-ring" and the quiet after it
static const char LOUDSPEAKER[] = "plughw:MotorolaG51,0";      // straight, not through PulseAudio
static const char RINGBACK[] = "/usr/share/old-phone/ringback.wav";

static bool ends_with(const string &name, const char *end) {   // in small or capital letters
    size_t n = strlen(end);
    return name.size() > n && !g_ascii_strcasecmp(name.c_str() + name.size() - n, end);
}

static string tone_folder() { return string(g_get_user_data_dir()) + "/old-phone/ringtones"; }
static string tone_file(const string &name) { return tone_folder() + "/" + name; }

static string tone() {   // the file name of the chosen ringtone, or nothing: the bell
    string name = setting("ringtone");
    return !name.empty() && !access(tone_file(name).c_str(), R_OK) ? name : "";
}

static void stop_ring() {
    for (guint *t : {&A.ring_later, &A.ring_once}) if (*t) g_source_remove(*t), *t = 0;
    // Asked to end, play first plays what it has read: the loudspeaker is busy for 0.6 s, and a call could not ring at once.
    if (A.ring) kill(A.ring, SIGKILL);
    A.ring = 0;
    A.ring_more = false;
    programs_play_on();
}

static gboolean play_tone(gpointer) {
    A.ring_later = 0;
    // A call must not be silent because of a file: if the chosen one cannot be played, it is the bell.
    static string file;
    file = !A.ringback.empty() ? RINGBACK : tone().empty() || A.ring_fails > 1 ? BELL : tone_file(tone());
    // play (from sox) takes .wav and .mp3 as they are. A second of quiet at the end keeps a very short one from hammering.
    const char *bell[] = {"aplay", "-q", file.c_str(), "-D", LOUDSPEAKER, nullptr}, **args = bell,
               *other[] = {"play", "-q", "-V1", "-t", ends_with(file, ".mp3") ? "mp3" : "wav", file.c_str(), "pad", "0", "1", nullptr};
    if (file != BELL && file != RINGBACK) args = other;
    static gint64 since;
    since = g_get_monotonic_time();
    GError *e = nullptr;
    char **env = g_environ_setenv(g_environ_setenv(g_get_environ(), "AUDIODRIVER", "alsa", TRUE), "AUDIODEV", LOUDSPEAKER, TRUE);   // for play
    bool ok = g_spawn_async(nullptr, const_cast<char **>(args), env, GSpawnFlags(G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD),
                            nullptr, nullptr, &A.ring, &e);
    g_strfreev(env);
    if (!ok) {
        g_warning("ringing: %s", e->message);
        g_clear_error(&e);
        A.ring = 0;
        return G_SOURCE_REMOVE;
    }
    g_child_watch_add(A.ring, [](GPid pid, gint, gpointer) {
        g_spawn_close_pid(pid);
        if (pid != A.ring) return;
        A.ring = 0;
        if (!A.ring_more) { programs_play_on(); return; }
        // If it ended at once it could not play, perhaps because something else was just playing. Not for ever, though.
        bool failed = g_get_monotonic_time() - since < G_USEC_PER_SEC / 2;
        A.ring_fails = failed ? A.ring_fails + 1 : 0;
        if (!failed) play_tone(nullptr);
        else if (A.ring_fails < 8) A.ring_later = g_timeout_add(300, play_tone, nullptr);
    }, nullptr);
    return G_SOURCE_REMOVE;
}

// Rings until stop_ring(). Or, to hear it, once and not longer than ten seconds.
static void start_ring(bool again = true) {
    if (A.ring_more) return;
    stop_ring();
    A.ring_more = again;
    A.ring_fails = 0;
    programs_sound(false);
    play_tone(nullptr);
    if (!again) A.ring_once = g_timeout_add_seconds(10, [](gpointer) -> gboolean {
        A.ring_once = 0;
        stop_ring();
        return G_SOURCE_REMOVE;
    }, nullptr);
}

static void stop_hearing() { if (!A.ring_more) stop_ring(); }

// The tone that says it rings at the other end. The network leaves it to the phone (VoLTE). It is played by Linux, over the open
// sound of the call. After a change to the loudspeaker or back it has to start anew, as a sound keeps the outputs it began with.
static void set_ringback(bool on) {
    string where = on ? A.sound : "";
    if (where == A.ringback) return;
    stop_ring();
    if (!on && A.ringback == A.sound) run_sound("quiet");
    A.ringback = where;
    if (!on) return;
    run_sound("tone");
    start_ring();
}

static void end_call(const string &path) {
    auto it = A.calls.find(path);
    if (it == A.calls.end()) return;
    Call c = it->second;
    A.calls.erase(it);
    bool missed = c.incoming && !c.answered && !c.refused;
    sql("INSERT INTO calls(number, incoming, answered, time, seconds, seen) VALUES(?, ?, ?, ?, ?, ?)",
        {c.number, c.incoming ? "1" : "0", c.answered ? "1" : c.refused ? "2" : "0", std::to_string(time(nullptr)),
         std::to_string(c.answered ? time(nullptr) - c.start : 0), missed ? "0" : "1"});
    call_mm(A.modem, IF_MODEM ".Voice", "DeleteCall", g_variant_new("(o)", path.c_str()), [](GVariant *, const string &) {});
    if (A.shown == path) A.shown = A.calls.empty() ? "" : A.calls.begin()->first;
    show_recent();
    draw_icon();
    show_call();
    if (missed) say("Missed call from " + name_of(c.number));
}

static void call_state(const string &path, int state) {
    auto it = A.calls.find(path);
    if (it == A.calls.end()) return;
    it->second.state = state;
    if (state == 4 && !it->second.answered) {
        it->second.answered = true;
        it->second.start = time(nullptr);
    }
    if (state == 7) end_call(path);
    else show_call();
}

static void fetch_call(const string &path) {
    properties(path, "org.freedesktop.ModemManager1.Call", [path](GVariant *d) {
        gint32 state = 0, direction = 0;
        g_variant_lookup(d, "State", "i", &state);
        g_variant_lookup(d, "Direction", "i", &direction);
        if (state == 7) return;
        Call &c = A.calls[path];
        c.path = path;
        c.number = get_string(d, "Number");
        c.incoming = direction == 1;
        if (A.shown.empty() || state == 3) A.shown = path;
        call_state(path, state);
    });
}

static void start_call(const string &typed) {
    string number = clean(typed);
    if (number.empty()) return;
    if (A.modem.empty() || A.bars < 1) return say("No network, so no calls.");
    if (!A.calls.empty()) return say("There is a call already.");
    if ((number == "000" || number == "112" || number == "911" || number == "106") &&
        !ask("Emergency calls are NOT proven to work on this phone.\n\nUse another phone if there is one.", "Call anyway"))
        return;
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "number", g_variant_new_string(number.c_str()));
    call_mm(A.modem, IF_MODEM ".Voice", "CreateCall", g_variant_new("(a{sv})", &b), [number](GVariant *v, const string &wrong) {
        if (!v) return say("No call: " + wrong);
        const char *p;
        g_variant_get(v, "(&o)", &p);
        string path = p;
        Call &c = A.calls[path];
        c.path = path;
        c.number = number;
        c.state = 1;
        A.shown = path;
        set_sound("earpiece");
        show_call();
        call_mm(path, "org.freedesktop.ModemManager1.Call", "Start", nullptr, [path](GVariant *v, const string &wrong) {
            if (v) return;
            say("No call: " + wrong);
            end_call(path);
        }, 60);
    });
    gtk_entry_set_text(GTK_ENTRY(A.dial), "");
}

static void show_call() {
    if (A.clock) g_source_remove(A.clock);
    A.clock = 0;
    auto it = A.calls.find(A.shown);
    bool was = string(gtk_stack_get_visible_child_name(GTK_STACK(A.top))) == "call";
    if (it == A.calls.end()) {
        set_ringback(false);
        stop_ring();   // this lets the programs play on, too
        set_sound("off");
        gtk_stack_set_visible_child_name(GTK_STACK(A.top), "main");
        gtk_window_set_keep_above(GTK_WINDOW(A.window), FALSE);
        gtk_window_unfullscreen(GTK_WINDOW(A.window));
        if (was) {
            // In the dark at the ear: it stays dark, and is locked.
            if (A.dark) A.locked = true;
            else if (A.locked) set_dark(false);
            dialogs_aside(false);
        }
        return;
    }
    const Call &c = it->second;
    bool rings_there = !c.incoming && c.state == 2;
    if (!rings_there) set_ringback(false);
    if (c.incoming && c.state == 3) {
        if (A.sound != "off") set_sound("off");
        start_ring();
    } else {
        if (!rings_there) stop_ring();
        if (A.sound == "off") set_sound("earpiece");
        if (rings_there) set_ringback(true);
    }
    static const char *words[] = {"...", "Calling...", "Ringing...", "Incoming call", "In a call", "On hold", "Another call"};
    string text = words[c.state >= 0 && c.state < 7 ? c.state : 0];
    if (c.answered) {
        long s = time(nullptr) - c.start;
        char t[32];
        g_snprintf(t, sizeof t, "  %ld:%02ld", s / 60, s % 60);
        text += t;
        A.clock = g_timeout_add_seconds(1, [](gpointer) -> gboolean { A.clock = 0; show_call(); return G_SOURCE_REMOVE; }, nullptr);
    }
    string name = name_of(c.number);
    gtk_label_set_text(GTK_LABEL(A.who), (name == c.number || c.number.empty() ? name : name + "\n" + c.number).c_str());
    gtk_label_set_text(GTK_LABEL(A.what), text.c_str());
    bool ringing = c.incoming && (c.state == 3 || c.state == 6);
    gtk_widget_set_visible(A.answer, ringing);
    bool loud = A.sound == "speaker";
    gtk_button_set_label(GTK_BUTTON(A.loud), loud ? "Loudspeaker is on" : "Loudspeaker");
    GtkStyleContext *look = gtk_widget_get_style_context(A.loud);
    loud ? gtk_style_context_add_class(look, "on") : gtk_style_context_remove_class(look, "on");
    gtk_widget_set_visible(A.loud, !ringing);
    gtk_button_set_label(GTK_BUTTON(A.hangup), ringing ? "Refuse" : "Hang up");
    gtk_stack_set_visible_child_name(GTK_STACK(A.top), "call");
    if (!was) {
        set_turned(false);
        dialogs_aside(true);
        // Over everything, the panel too: nothing but the buttons of the call can be touched.
        gtk_window_fullscreen(GTK_WINDOW(A.window));
        set_dark(false);
        gtk_window_set_keep_above(GTK_WINDOW(A.window), TRUE);
        gtk_widget_show(A.window);
        gtk_window_deiconify(GTK_WINDOW(A.window));
        gtk_window_present(GTK_WINDOW(A.window));
    }
}

// ---------------------------------------------------------------- the modem's state

static void read_modem(GVariant *objects) {
    string path;
    int state = -1;
    guint quality = 0, tech = 0, modes = 0, preferred = 0;
    string op;
    if (objects) {
        GVariantIter *outer;
        const char *p;
        GVariant *ifaces;
        g_variant_get(objects, "(a{oa{sa{sv}}})", &outer);
        while (g_variant_iter_next(outer, "{&o@a{sa{sv}}}", &p, &ifaces)) {
            GVariant *m = g_variant_lookup_value(ifaces, IF_MODEM, G_VARIANT_TYPE("a{sv}"));
            if (m && path.empty()) {
                path = p;
                g_variant_lookup(m, "State", "i", &state);
                gboolean recent;
                g_variant_lookup(m, "SignalQuality", "(ub)", &quality, &recent);
                g_variant_lookup(m, "AccessTechnologies", "u", &tech);
                g_variant_lookup(m, "CurrentModes", "(uu)", &modes, &preferred);
                GVariant *g = g_variant_lookup_value(ifaces, IF_MODEM ".Modem3gpp", G_VARIANT_TYPE("a{sv}"));
                op = get_string(g, "OperatorName");
                if (g) g_variant_unref(g);
            }
            if (m) g_variant_unref(m);
            g_variant_unref(ifaces);
        }
        g_variant_iter_free(outer);
    }
    bool fresh = path != A.modem;
    A.modem = path;
    A.kind = "";
    if (path.empty()) A.bars = -1, A.words = "No modem";
    else if (state == -1 || state == 2) A.bars = -1, A.words = state == 2 ? "The SIM is locked" : "Problem with the SIM or the modem";
    else if (state < 8) A.bars = 0, A.words = state <= 4 ? "The radio is off" : "Looking for a network";
    else {
        A.bars = std::min(4, 1 + int(quality) / 25);
        A.kind = tech & 1 << 15 ? "5G" : tech & 1 << 14 ? "4G" : tech & (0x1e0 | 1 << 9) ? "3G" : tech ? "2G" : "";
        A.words = op + " " + A.kind + ", signal " + std::to_string(quality) + " %";
    }
    gtk_label_set_text(GTK_LABEL(A.signal), A.words.c_str());
    set_switch(A.with_radio, !path.empty() && state > 4);
    gtk_widget_set_sensitive(A.with_radio, !path.empty());
    if (modes) set_switch(A.with_5g, modes & 16);
    draw_icon();
    // The modem forgets this when it starts again.
    if (path.empty()) A.all_modes = true;
    else if (state >= 6 && modes & 16 && A.all_modes && setting("5g") == "off") {
        A.all_modes = false;
        set_modes(false);
    }
    if (!fresh) return;
    A.calls.clear();
    A.shown.clear();
    A.done.clear();
    show_call();
    if (path.empty()) return;
    auto each = [](void (*f)(const string &)) {
        return [f](GVariant *v, const string &) {
            if (!v) return;
            GVariantIter *it;
            const char *p;
            g_variant_get(v, "(ao)", &it);
            while (g_variant_iter_next(it, "&o", &p)) f(p);
            g_variant_iter_free(it);
        };
    };
    call_mm(path, IF_MODEM ".Messaging", "List", nullptr, each(fetch_text));
    call_mm(path, IF_MODEM ".Voice", "ListCalls", nullptr, each(fetch_call));
}

// ModemManager's numbers: 2G 2, 3G 4, 4G 8, 5G 16.
static void set_modes(bool with_5g) {
    guint allowed = with_5g ? 30 : 8, preferred = with_5g ? 16 : 0;
    call_mm(A.modem, IF_MODEM, "SetCurrentModes", g_variant_new("((uu))", allowed, preferred), [](GVariant *v, const string &wrong) {
        if (!v) say("That did not work: " + wrong);
        poll(nullptr);
    }, 60);
}

// Which Wi-Fi network is in use, and how strong: the network device, then its access point.
static void read_wifi() {
    static const string nm = "org.freedesktop.NetworkManager", root = "/org/freedesktop/NetworkManager";
    static auto set = [](int strength) {
        if (strength == A.wifi) return;
        A.wifi = strength;
        draw_wifi();
    };
    static auto get = [](const string &path, const string &iface, const char *what, std::function<void(GVariant *)> then) {
        call_bus(nm.c_str(), path, IF_PROPS, "Get", g_variant_new("(ss)", iface.c_str(), what), [then](GVariant *v, const string &) {
            if (!v) return set(-1);
            GVariant *inside;
            g_variant_get(v, "(v)", &inside);
            then(inside);
            g_variant_unref(inside);
        }, 4);
    };
    call_bus(nm.c_str(), root, nm.c_str(), "GetDeviceByIpIface", g_variant_new("(s)", "wlan0"), [](GVariant *v, const string &) {
        if (!v) return set(-1);
        const char *p;
        g_variant_get(v, "(&o)", &p);
        string device = p;
        get(device, nm + ".Device", "State", [device](GVariant *v) {
            if (g_variant_get_uint32(v) != 100) return set(-1);   // 100: connected
            get(device, nm + ".Device.Wireless", "ActiveAccessPoint", [](GVariant *v) {
                string point = g_variant_get_string(v, nullptr);
                if (point == "/") return set(-1);
                get(point, nm + ".AccessPoint", "Strength", [](GVariant *v) { set(std::min(100, int(g_variant_get_byte(v)))); });
            });
        });
    }, 4);
}

static gboolean poll(gpointer) {
    if (!A.dark) read_wifi();
    call_mm(ROOT, "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", nullptr,
            [](GVariant *v, const string &) { read_modem(v); }, 4);
    return G_SOURCE_CONTINUE;
}

static void on_signal(GDBusConnection *, const char *, const char *path, const char *iface, const char *name, GVariant *v, gpointer) {
    string i = iface, n = name;
    const char *p;
    if (i == IF_MODEM ".Messaging" && n == "Added") {
        gboolean received;
        g_variant_get(v, "(&ob)", &p, &received);
        if (received) fetch_text(p);
    } else if (i == IF_PROPS && string(path).find("/SMS/") != string::npos) {
        fetch_text(path);
    } else if (i == IF_MODEM ".Voice" && n == "CallAdded") {
        g_variant_get(v, "(&o)", &p);
        if (!A.calls.count(p)) fetch_call(p);
    } else if (i == "org.freedesktop.ModemManager1.Call" && n == "StateChanged") {
        gint32 before, now;
        guint32 why;
        g_variant_get(v, "(iiu)", &before, &now, &why);
        call_state(path, now);
    } else if (i == IF_MODEM && n == "StateChanged") {
        poll(nullptr);
    }
}

static void draw_wifi() {   // only there while Wi-Fi is connected
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    gtk_status_icon_set_visible(A.wifi_icon, A.wifi >= 0);
    if (A.wifi < 0) return;
    int s = std::max(16, A.wifi_size), arcs = A.wifi >= 67 ? 3 : A.wifi >= 34 ? 2 : 1;
    cairo_surface_t *f = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, s, s);
    cairo_t *c = cairo_create(f);
    cairo_scale(c, s / 100., s / 100.);
    cairo_set_source_rgb(c, 1, 1, 1);
    cairo_arc(c, 50, 82, 8, 0, 7);
    cairo_fill(c);
    cairo_set_line_width(c, 10);
    for (int i = 1; i <= 3; i++) {
        cairo_set_source_rgba(c, 1, 1, 1, i <= arcs ? 1 : .25);
        cairo_arc(c, 50, 82, 4 + 20 * i, -.75 * G_PI, -.25 * G_PI);
        cairo_stroke(c);
    }
    cairo_destroy(c);
    GdkPixbuf *pix = gdk_pixbuf_get_from_surface(f, 0, 0, s, s);
    cairo_surface_destroy(f);
    gtk_status_icon_set_from_pixbuf(A.wifi_icon, pix);
    g_object_unref(pix);
    G_GNUC_END_IGNORE_DEPRECATIONS
}

static void draw_icon() {
    int s = std::max(16, A.icon_size);
    cairo_surface_t *f = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, s, s);
    cairo_t *c = cairo_create(f);
    cairo_scale(c, s / 100., s / 100.);
    for (int i = 0; i < 4; i++) {
        cairo_set_source_rgba(c, 1, 1, 1, i < A.bars ? 1 : .25);
        double h = 22 + 20 * i;
        cairo_rectangle(c, 8 + 22 * i, 92 - h, 17, h);
        cairo_fill(c);
    }
    cairo_select_font_face(c, "DejaVu Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(c, 30);
    cairo_set_source_rgb(c, 1, 1, 1);
    cairo_move_to(c, 4, 32);
    cairo_show_text(c, A.kind.c_str());
    if (A.bars < 0) {
        cairo_set_source_rgb(c, 1, .3, .25);
        cairo_set_line_width(c, 9);
        cairo_move_to(c, 8, 10); cairo_line_to(c, 38, 40);
        cairo_move_to(c, 38, 10); cairo_line_to(c, 8, 40);
        cairo_stroke(c);
    }
    int texts = unseen_texts(), missed = unseen_calls();
    string news = std::to_string(texts + missed);
    if (texts + missed) {    // a red dot with the number of new texts and missed calls
        cairo_set_source_rgb(c, .85, .1, .15);
        cairo_arc(c, 76, 76, 23, 0, 7);
        cairo_fill(c);
        cairo_set_source_rgb(c, 1, 1, 1);
        cairo_move_to(c, news.size() > 1 ? 56 : 66, 87);
        cairo_show_text(c, news.size() > 2 ? "!" : news.c_str());
    }
    cairo_destroy(c);
    GdkPixbuf *pix = gdk_pixbuf_get_from_surface(f, 0, 0, s, s);
    cairo_surface_destroy(f);
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    gtk_status_icon_set_from_pixbuf(A.icon, pix);
    G_GNUC_END_IGNORE_DEPRECATIONS
    g_object_unref(pix);
    show_badges();
}

// ---------------------------------------------------------------- the pages

static GtkWidget *row(GtkWidget *list, const string &big, const string &small, std::function<void()> f, bool bold = false,
                      GtkWidget *icon = nullptr) {
    GtkWidget *b = gtk_button_new(), *h = box(false, 24), *v = box(true, 2);
    gtk_style_context_add_class(gtk_widget_get_style_context(b), "row");
    if (icon) add(h, icon);
    GtkWidget *l = label(big, 0, bold ? "new" : "big");
    gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
    gtk_label_set_lines(GTK_LABEL(l), 1);
    add(v, l);
    l = label(small, 0, "small");
    gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
    gtk_label_set_lines(GTK_LABEL(l), 1);
    add(v, l);
    gtk_widget_set_valign(v, GTK_ALIGN_CENTER);
    add(h, v, true);
    gtk_container_add(GTK_CONTAINER(b), h);
    atk_object_set_description(gtk_widget_get_accessible(b), small.c_str());
    on_click(b, std::move(f));
    add(list, b, GTK_IS_BOX(list) && gtk_orientable_get_orientation(GTK_ORIENTABLE(list)) == GTK_ORIENTATION_HORIZONTAL);
    return b;
}

static void open_talk(const string &number);
static void edit_person(const string &id, const string &name, const string &number);

static bool is_number(const string &n) {   // not the name of a sender, like a bank
    return !clean(n).empty() && std::none_of(n.begin(), n.end(), [](char c) { return g_ascii_isalpha(c); });
}

// What can be done with somebody from the list of calls.
static void about(const string &number) {
    if (!is_number(number)) return say("The number is hidden.");
    string id, name;
    sql("SELECT id, name, number FROM contacts", {}, [&](const Row &r) { if (key(r[2]) == key(number)) id = r[0], name = r[1]; });
    GtkWidget *d = gtk_dialog_new_with_buttons("Call", GTK_WINDOW(A.window), GTK_DIALOG_MODAL, "Close", GTK_RESPONSE_CANCEL, nullptr);
    roomy(d);
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(d));
    add(area, label(id.empty() ? number : name + "\n" + number, .5, "big"));
    const char *names[] = {"Call", "Send a text", id.empty() ? "Save as a contact" : "Change the contact"};
    for (int i = 0; i < 3; i++) {
        GtkWidget *b = gtk_button_new_with_label(names[i]);
        gtk_style_context_add_class(gtk_widget_get_style_context(b), i ? "plain" : "good");
        g_object_set_data(G_OBJECT(b), "answer", GINT_TO_POINTER(i + 1));
        g_signal_connect(b, "clicked", G_CALLBACK(+[](GtkWidget *b, gpointer d) {
            gtk_dialog_response(GTK_DIALOG(d), GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "answer")));
        }), d);
        add(area, b);
    }
    gtk_widget_show_all(d);
    int r = run(d);
    gtk_widget_destroy(d);
    if (r == 1) start_call(number);
    else if (r == 2) open_talk(number);
    else if (r == 3) edit_person(id, name, number);
}

static void show_recent() {
    empty(A.recent);
    struct Line { string number, kind, time, seconds; int count; bool fresh; };
    std::vector<Line> all;
    // One after the other of the same kind with the same person: one line.
    sql(A.only_missed ? "SELECT number, incoming, answered, time, seconds, seen FROM calls WHERE " MISSED " ORDER BY id DESC LIMIT 200"
                      : "SELECT number, incoming, answered, time, seconds, seen FROM calls ORDER BY id DESC LIMIT 200", {}, [&](const Row &r) {
        string kind = r[1] == "1" ? r[2] == "1" ? "Incoming" : r[2] == "2" ? "Refused" : "Missed" : r[2] == "1" ? "Outgoing" : "No answer";
        if (!all.empty() && all.back().kind == kind && key(all.back().number) == key(r[0])) all.back().count++;
        else all.push_back({r[0], kind, r[3], r[4], 1, r[5] == "0"});
    });
    for (auto &c : all) {
        bool missed = c.kind == "Missed";
        string words = c.kind + (c.count > 1 ? " (" + std::to_string(c.count) + ")" : "") + ", " + when(c.time);
        if (c.count == 1 && c.seconds != "0") {
            int s = atoi(c.seconds.c_str());
            char t[32];
            g_snprintf(t, sizeof t, ", %d:%02d", s / 60, s % 60);
            words += t;
        }
        GtkWidget *line = box(false, 6);
        row(line, name_of(c.number), words, [n = c.number] { about(n); }, c.fresh,
            image(missed ? "call-missed-symbolic" : c.kind == "Outgoing" || c.kind == "No answer" ? "call-outgoing-symbolic" : "call-incoming-symbolic",
                  48, missed ? "missed" : "quiet"));
        if (is_number(c.number)) add(line, picture_button("call-start-symbolic", "Call back", [n = c.number] { start_call(n); }, "good"));
        add(A.recent, line);
    }
    if (all.empty()) add(A.recent, label(A.only_missed ? "No missed calls." : "No calls yet.", .5, "nothing"));
    gtk_widget_show_all(A.recent);
}

static bool on_screen() { return gtk_window_is_active(GTK_WINDOW(A.window)) && !A.dark && !A.locked; }

// Somebody has the page in front of them: what is new on it is new no more.
static void looked() {
    if (!on_screen()) return;
    if (!A.talk.empty()) show_lines();
    if (string(gtk_stack_get_visible_child_name(GTK_STACK(A.pages))) == "calls" && unseen_calls()) {
        show_recent();
        sql("UPDATE calls SET seen = 1 WHERE seen = 0");
        draw_icon();
    }
}

static void show_badges() {   // the red numbers in the bar at the bottom
    auto show = [](GtkWidget *w, int n) {
        gtk_label_set_text(GTK_LABEL(w), n > 99 ? "99+" : std::to_string(n).c_str());
        gtk_widget_set_visible(w, n > 0);
        // For the test and for programs that read the screen aloud, which do not see what is inside a button.
        atk_object_set_description(gtk_widget_get_accessible(gtk_widget_get_ancestor(w, GTK_TYPE_BUTTON)), n ? (std::to_string(n) + " new").c_str() : "");
    };
    show(A.badges["calls"], unseen_calls());
    show(A.badges["messages"], unseen_texts());
}

static void open_talk(const string &number) {
    A.talk = key(number);
    gtk_label_set_text(GTK_LABEL(A.title), name_of(number).c_str());
    g_object_set_data_full(G_OBJECT(A.title), "number", g_strdup(number.c_str()), g_free);
    // A sender that is a name, like a bank, cannot be answered.
    bool can = is_number(number);
    gtk_widget_set_sensitive(A.send, can);
    gtk_widget_set_sensitive(A.body, can);
    show_lines();
    go("messages");
    gtk_stack_set_visible_child_name(GTK_STACK(A.lines_box), "talk");
}

static void show_lines() {
    empty(A.lines);
    if (A.talk.empty()) return;
    sql("SELECT incoming, time, body, state FROM (SELECT * FROM texts WHERE key = ? ORDER BY id DESC LIMIT 200) ORDER BY id",
        {A.talk}, [](const Row &r) {
        bool in = r[0] == "1";
        GtkWidget *l = label(r[2] + "\n", 0, in ? "in" : "out");
        gtk_label_set_text(GTK_LABEL(l), r[2].c_str());
        gtk_label_set_selectable(GTK_LABEL(l), TRUE);
        gtk_widget_set_can_focus(l, FALSE);   // no typing cursor in it, and no keyboard for it
        gtk_widget_set_halign(l, in ? GTK_ALIGN_START : GTK_ALIGN_END);
        add(A.lines, l);
        GtkWidget *t = label(when(r[1]) + (in ? "" : ", " + r[3]), in ? 0 : 1, "small");
        add(A.lines, t);
    });
    gtk_widget_show_all(A.lines);
    // Read, if it is really on the screen.
    if (on_screen() || !gtk_widget_get_visible(A.window)) {
        sql("UPDATE texts SET seen = 1 WHERE key = ? AND seen = 0", {A.talk});
        draw_icon();
    }
    g_timeout_add(80, [](gpointer) -> gboolean {
        GtkAdjustment *a = gtk_scrolled_window_get_vadjustment(
            GTK_SCROLLED_WINDOW(gtk_widget_get_ancestor(A.lines, GTK_TYPE_SCROLLED_WINDOW)));
        gtk_adjustment_set_value(a, gtk_adjustment_get_upper(a));
        return G_SOURCE_REMOVE;
    }, nullptr);
}

static void show_threads() {
    empty(A.threads);
    int n = 0;
    sql("SELECT number, body, time, (SELECT count(*) FROM texts u WHERE u.key = t.key AND u.seen = 0) FROM texts t "
        "WHERE id IN (SELECT max(id) FROM texts GROUP BY key) ORDER BY id DESC", {}, [&](const Row &r) {
        string first = r[1].substr(0, r[1].find('\n'));
        row(A.threads, name_of(r[0]) + (r[3] == "0" ? "" : "  (" + r[3] + " new)"), when(r[2]) + "  " + first,
            [n = r[0]] { open_talk(n); show_threads(); }, r[3] != "0", image("avatar-default-symbolic", 56, "quiet"));
        n++;
    });
    if (!n) add(A.threads, label("No texts yet.", .5, "nothing"));
    gtk_widget_show_all(A.threads);
}

static void edit_person(const string &id, const string &name, const string &number) {
    GtkWidget *d = gtk_dialog_new_with_buttons(id.empty() ? "New contact" : "Contact", GTK_WINDOW(A.window), GTK_DIALOG_MODAL,
                                               "Cancel", GTK_RESPONSE_CANCEL, nullptr);
    if (!id.empty()) gtk_dialog_add_button(GTK_DIALOG(d), "Delete", GTK_RESPONSE_REJECT);
    gtk_dialog_add_button(GTK_DIALOG(d), "Save", GTK_RESPONSE_OK);
    roomy(d);
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(d)), *a = gtk_entry_new(), *b = gtk_entry_new();
    gtk_entry_set_input_purpose(GTK_ENTRY(b), GTK_INPUT_PURPOSE_PHONE);
    gtk_entry_set_text(GTK_ENTRY(a), name.c_str());
    gtk_entry_set_text(GTK_ENTRY(b), number.c_str());
    for (GtkWidget *w : {label("Name"), a, label("Number"), b}) add(area, w);
    gtk_widget_show_all(d);
    int r;
    while ((r = run(d)) == GTK_RESPONSE_OK && (text_of(a).empty() || clean(text_of(b)).empty())) {}
    string new_name = text_of(a), new_number = clean(text_of(b));
    gtk_widget_destroy(d);
    if (r == GTK_RESPONSE_OK && id.empty()) sql("INSERT INTO contacts(name, number) VALUES(?, ?)", {new_name, new_number});
    else if (r == GTK_RESPONSE_OK) sql("UPDATE contacts SET name = ?, number = ? WHERE id = ?", {new_name, new_number, id});
    else if (r == GTK_RESPONSE_REJECT && ask("Delete " + name + "?", "Delete")) sql("DELETE FROM contacts WHERE id = ?", {id});
    show_people();
    show_threads();
    show_recent();
}

static void show_people() {
    empty(A.people);
    int n = 0;
    sql("SELECT id, name, number FROM contacts ORDER BY name COLLATE NOCASE", {}, [&](const Row &r) {
        GtkWidget *line = box(false, 12);
        row(line, r[1], r[2], [r] { edit_person(r[0], r[1], r[2]); }, false, image("avatar-default-symbolic", 56, "quiet"));
        add(line, picture_button("mail-unread-symbolic", "Text", [r] { open_talk(r[2]); }, "plain"));
        add(line, picture_button("call-start-symbolic", "Call", [r] { start_call(r[2]); }, "good"));
        add(A.people, line);
        n++;
    });
    if (!n) add(A.people, label("No contacts yet.", .5, "nothing"));
    gtk_widget_show_all(A.people);
}

static void show_status() {
    GError *e = nullptr;
    GSubprocess *p = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE, &e, "phone-status", nullptr);
    if (!p) {
        g_error_free(e);
        return;
    }
    g_subprocess_communicate_utf8_async(p, nullptr, nullptr, [](GObject *o, GAsyncResult *r, gpointer) {
        char *out = nullptr;
        if (g_subprocess_communicate_utf8_finish(G_SUBPROCESS(o), r, &out, nullptr, nullptr) && out)
            gtk_label_set_text(GTK_LABEL(A.status), out);
        g_free(out);
        g_object_unref(o);
    }, nullptr);
}

static GtkWidget *phone_page() {
    GtkWidget *v = box(true, 16), *h = box(false);
    A.dial = gtk_entry_new();
    gtk_entry_set_alignment(GTK_ENTRY(A.dial), .5);
    gtk_entry_set_input_purpose(GTK_ENTRY(A.dial), GTK_INPUT_PURPOSE_PHONE);
    gtk_entry_set_width_chars(GTK_ENTRY(A.dial), 8);
    gtk_entry_set_placeholder_text(GTK_ENTRY(A.dial), "Number");
    gtk_style_context_add_class(gtk_widget_get_style_context(A.dial), "number");
    on_click(A.dial, [] { start_call(text_of(A.dial)); }, "activate");
    A.dial_name = label("", .5, "small");
    g_signal_connect(A.dial, "changed", G_CALLBACK(+[](GtkEntry *, gpointer) {   // who that is
        string typed = clean(text_of(A.dial));
        string name = name_of(typed);
        gtk_label_set_text(GTK_LABEL(A.dial_name), typed.empty() || name == typed ? "" : name.c_str());
    }), nullptr);
    GtkWidget *number = box(true);
    gtk_widget_set_valign(number, GTK_ALIGN_CENTER);
    add(h, A.dial, true);
    add(h, button("Del", [] {
        string t = text_of(A.dial);
        if (!t.empty()) t.pop_back();
        gtk_entry_set_text(GTK_ENTRY(A.dial), t.c_str());
    }));
    add(number, h);
    add(number, A.dial_name);
    add(v, number, true);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 16);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 16);
    const char *keys[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "*", "0", "#"};
    for (int i = 0; i < 12; i++) {
        const char *k = keys[i];
        gtk_grid_attach(GTK_GRID(grid), button(k, [k] { gtk_entry_set_text(GTK_ENTRY(A.dial), (text_of(A.dial) + k).c_str()); },
                                               "key"), i % 3, i / 3, 1, 1);
    }
    gtk_grid_attach(GTK_GRID(grid), button("+", [] { if (text_of(A.dial).empty()) gtk_entry_set_text(GTK_ENTRY(A.dial), "+"); }, "key"), 0, 4, 1, 1);
    GtkWidget *call = picture_button("call-start-symbolic", "Call", [] { start_call(text_of(A.dial)); }, "good");
    gtk_widget_set_valign(call, GTK_ALIGN_FILL);
    gtk_grid_attach(GTK_GRID(grid), call, 1, 4, 1, 1);
    GtkWidget *text = picture_button("mail-unread-symbolic", "Text", [] { if (!clean(text_of(A.dial)).empty()) open_talk(clean(text_of(A.dial))); }, "key");
    gtk_widget_set_valign(text, GTK_ALIGN_FILL);
    gtk_grid_attach(GTK_GRID(grid), text, 2, 4, 1, 1);
    add(v, grid);
    return v;
}

static GtkWidget *calls_page() {
    GtkWidget *v = box(true, 12), *h = box(false, 0), *first = nullptr;
    gtk_style_context_add_class(gtk_widget_get_style_context(h), "choice");
    gtk_box_set_homogeneous(GTK_BOX(h), TRUE);
    for (const char *name : {"All", "Missed"}) {
        GtkWidget *b = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(first), name);
        if (!first) first = b;
        gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(b), FALSE);
        add(h, b, true);
        g_signal_connect(b, "toggled", G_CALLBACK(+[](GtkToggleButton *b, gpointer missed) {
            if (!gtk_toggle_button_get_active(b)) return;
            A.only_missed = missed;
            show_recent();
        }), first == b ? nullptr : b);
    }
    add(v, h);
    A.recent = box(true, 4);
    add(v, scrolled(A.recent), true);
    return v;
}

static GtkWidget *messages_page() {
    A.lines_box = gtk_stack_new();
    GtkWidget *v = box(true, 12);
    add(v, button("New text", [] {
        GtkWidget *d = gtk_dialog_new_with_buttons("New text", GTK_WINDOW(A.window), GTK_DIALOG_MODAL, "Cancel",
                                                   GTK_RESPONSE_CANCEL, "Next", GTK_RESPONSE_OK, nullptr);
        roomy(d);
        GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(d)), *e = gtk_entry_new();
        gtk_entry_set_input_purpose(GTK_ENTRY(e), GTK_INPUT_PURPOSE_PHONE);
        gtk_entry_set_activates_default(GTK_ENTRY(e), TRUE);
        gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
        add(area, label("Number (or use Text next to a contact)"));
        add(area, e);
        gtk_widget_show_all(d);
        string number = run(d) == GTK_RESPONSE_OK ? clean(text_of(e)) : "";
        gtk_widget_destroy(d);
        if (!number.empty()) open_talk(number);
    }, "plain"));
    A.threads = box(true, 4);
    add(v, scrolled(A.threads), true);
    gtk_stack_add_named(GTK_STACK(A.lines_box), v, "list");

    v = box(true);
    GtkWidget *h = box(false);
    add(h, picture_button("go-previous-symbolic", "Back", [] {
        A.talk.clear();
        show_threads();
        gtk_stack_set_visible_child_name(GTK_STACK(A.lines_box), "list");
    }));
    A.title = label("", .5, "big");
    add(h, A.title, true);
    add(h, picture_button("call-start-symbolic", "Call", [] { start_call(static_cast<const char *>(g_object_get_data(G_OBJECT(A.title), "number"))); }, "good"));
    add(v, h);
    A.lines = box(true, 4);
    add(v, scrolled(A.lines), true);
    h = box(false);
    A.body = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(A.body), GTK_WRAP_WORD_CHAR);
    GtkWidget *s = scrolled(A.body);
    gtk_style_context_add_class(gtk_widget_get_style_context(s), "writing");
    gtk_widget_set_size_request(s, -1, 170);
    // Says what the box is for while it is empty.
    GtkWidget *o = gtk_overlay_new(), *hint = label("Write a text here", 0);
    gtk_container_add(GTK_CONTAINER(o), s);
    gtk_widget_set_valign(hint, GTK_ALIGN_START);
    gtk_widget_set_margin_start(hint, 24);
    gtk_widget_set_margin_top(hint, 14);
    gtk_widget_set_opacity(hint, .55);
    gtk_overlay_add_overlay(GTK_OVERLAY(o), hint);
    gtk_overlay_set_overlay_pass_through(GTK_OVERLAY(o), hint, TRUE);
    g_signal_connect(gtk_text_view_get_buffer(GTK_TEXT_VIEW(A.body)), "changed", G_CALLBACK(+[](GtkTextBuffer *b, gpointer hint) {
        gtk_widget_set_opacity(GTK_WIDGET(hint), gtk_text_buffer_get_char_count(b) ? 0 : .55);
    }), hint);
    add(h, o, true);
    A.send = button("Send", [] {
        GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(A.body));
        GtkTextIter from, to;
        gtk_text_buffer_get_bounds(b, &from, &to);
        char *t = gtk_text_buffer_get_text(b, &from, &to, FALSE);
        string body = t, number = static_cast<const char *>(g_object_get_data(G_OBJECT(A.title), "number"));
        g_free(t);
        if (body.find_first_not_of(" \n\t") == string::npos) return;
        if (A.modem.empty() || A.bars < 1) return say("No network. The text stays here until you send it again.");
        gtk_text_buffer_set_text(b, "", 0);
        send_text(number, body);
    }, "good");
    add(h, A.send);
    add(v, h);
    gtk_stack_add_named(GTK_STACK(A.lines_box), v, "talk");
    return A.lines_box;
}

static GtkWidget *contacts_page() {
    GtkWidget *v = box(true, 12);
    add(v, button("New contact", [] { edit_person("", "", ""); }, "plain"));
    A.people = box(true, 4);
    add(v, scrolled(A.people), true);
    return v;
}

// Runs a program; then: whether it worked, and what it wrote.
static void run_later(std::vector<const char *> args, std::function<void(bool, const string &)> then) {
    using F = std::function<void(bool, const string &)>;
    args.push_back(nullptr);
    GError *e = nullptr;
    GSubprocess *p = g_subprocess_newv(args.data(), GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_MERGE), &e);
    if (!p) {
        then(false, e->message);
        g_error_free(e);
        return;
    }
    g_subprocess_communicate_utf8_async(p, nullptr, nullptr, [](GObject *o, GAsyncResult *r, gpointer q) {
        std::unique_ptr<F> then(static_cast<F *>(q));
        char *out = nullptr;
        bool ok = g_subprocess_communicate_utf8_finish(G_SUBPROCESS(o), r, &out, nullptr, nullptr) &&
                  g_subprocess_get_if_exited(G_SUBPROCESS(o)) && g_subprocess_get_exit_status(G_SUBPROCESS(o)) == 0;
        (*then)(ok, out ? g_strchomp(out) : "");
        g_free(out);
        g_object_unref(o);
    }, new F(std::move(then)));
}

// ---- What settings are made of. A new one is one line in settings_page(): a toggle, a line that opens something, or a slider.

static GtkWidget *card(GtkWidget *page, const char *title) {   // a group of lines
    GtkWidget *c = box(true, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(c), "card");
    if (title) add(page, label(title, 0, "section"));
    add(page, c);
    return c;
}

// A line with a switch. moved is only called when the user moves it, and after that: it may ask something.
static GtkWidget *toggle(GtkWidget *card, const char *name, void (*moved)(bool)) {
    GtkWidget *h = box(false, 24), *s = gtk_switch_new(), *l = label(name, 0, "big");
    gtk_style_context_add_class(gtk_widget_get_style_context(h), "line");
    gtk_widget_set_valign(s, GTK_ALIGN_CENTER);
    atk_object_set_name(gtk_widget_get_accessible(s), name);
    g_object_set_data(G_OBJECT(s), "moved", reinterpret_cast<gpointer>(moved));
    g_signal_connect(s, "notify::active", G_CALLBACK(+[](GtkSwitch *, GParamSpec *, gpointer s) {
        if (!A.updating) g_idle_add([](gpointer s) -> gboolean {
            reinterpret_cast<void (*)(bool)>(g_object_get_data(G_OBJECT(s), "moved"))(gtk_switch_get_active(GTK_SWITCH(s)));
            return G_SOURCE_REMOVE;
        }, s);
    }), s);
    add(h, l, true);
    add(h, s);
    add(card, h);
    return s;
}

// A line that opens something when it is touched, with what is set now at its right.
static GtkWidget *line(GtkWidget *card, const char *name, std::function<void()> f) {
    GtkWidget *b = gtk_button_new(), *h = box(false, 24), *now = label("", 1, "now");
    gtk_style_context_add_class(gtk_widget_get_style_context(b), "line");
    gtk_label_set_ellipsize(GTK_LABEL(now), PANGO_ELLIPSIZE_END);
    gtk_label_set_lines(GTK_LABEL(now), 1);
    add(h, label(name, 0, "big"));
    add(h, now, true);
    add(h, image("go-next-symbolic", 40, "quiet"));
    gtk_container_add(GTK_CONTAINER(b), h);
    g_object_set_data(G_OBJECT(b), "now", now);
    g_object_set_data(G_OBJECT(b), "name", const_cast<char *>(name));
    atk_object_set_name(gtk_widget_get_accessible(b), name);
    on_click(b, std::move(f));
    add(card, b);
    return b;
}

static void set_line(GtkWidget *line, const string &now) {
    gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(line), "now")), now.c_str());
    atk_object_set_name(gtk_widget_get_accessible(line), (static_cast<const char *>(g_object_get_data(G_OBJECT(line), "name")) + (": " + now)).c_str());
}

static GtkWidget *slider(void (*moved)(GtkRange *, gpointer)) {
    GtkWidget *s = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 100, 5);
    gtk_scale_set_draw_value(GTK_SCALE(s), FALSE);
    g_signal_connect(s, "value-changed", G_CALLBACK(moved), nullptr);
    return s;
}

static GtkWidget *slider_line(GtkWidget *card, const char *name, void (*moved)(GtkRange *, gpointer)) {
    GtkWidget *v = box(true, 0), *s = slider(moved);
    gtk_style_context_add_class(gtk_widget_get_style_context(v), "line");
    atk_object_set_name(gtk_widget_get_accessible(s), name);
    add(v, label(name, 0, "big"));
    add(v, s);
    add(card, v);
    return s;
}

// A page behind a line of the settings, with the way back at its top. What it returns is to be filled.
static GtkWidget *inner_page(const char *id, const char *title, const char *before = "list") {
    GtkWidget *v = box(true, 12), *h = box(false);
    add(h, picture_button("go-previous-symbolic", "Back", [before] { open_page(before); }));
    add(h, label(title, .5, "big"), true);
    add(h, image("go-previous-symbolic", 90, "hidden"));   // so that the title is in the middle
    add(v, h);
    gtk_stack_add_named(GTK_STACK(A.settings), v, id);
    return v;
}

// One of several, in a window: its place in the list, or -1.
static int choose(const char *title, const Row &names, int now) {
    GtkWidget *d = gtk_dialog_new_with_buttons(title, GTK_WINDOW(A.window), GTK_DIALOG_MODAL, "Cancel", GTK_RESPONSE_CANCEL, nullptr);
    roomy(d);
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(d));
    add(area, label(title, .5, "big"));
    for (int i = 0; i < int(names.size()); i++) {
        GtkWidget *b = gtk_button_new_with_label(names[i].c_str());
        gtk_style_context_add_class(gtk_widget_get_style_context(b), i == now ? "chosen" : "plain");
        g_object_set_data(G_OBJECT(b), "answer", GINT_TO_POINTER(i + 1));
        g_signal_connect(b, "clicked", G_CALLBACK(+[](GtkWidget *b, gpointer d) {
            gtk_dialog_response(GTK_DIALOG(d), GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "answer")));
        }), d);
        add(area, b);
    }
    gtk_widget_show_all(d);
    int r = run(d);
    gtk_widget_destroy(d);
    return r > 0 ? r - 1 : -1;
}

static void set_switch(GtkWidget *w, bool on) {
    A.updating = true;
    if (gtk_switch_get_active(GTK_SWITCH(w)) != on) gtk_switch_set_active(GTK_SWITCH(w), on);
    A.updating = false;
}

static Row fields(const string &line), lines_of(const string &text);

static void show_data() {   // mobile data and Wi-Fi: what is connected
    run_later({"nmcli", "-t", "-f", "NAME,TYPE", "connection", "show", "--active"}, [](bool ok, const string &out) {
        if (!ok) return;
        bool data = false;
        string wifi = "not connected";
        for (auto &l : lines_of(out)) {
            Row f = fields(l);
            if (f[0] == "mobile-data") data = true;
            else if (f.size() == 2 && f[1] == "802-11-wireless") wifi = f[0];
        }
        set_switch(A.with_data, data);
        set_line(A.wifi_line, wifi);
    });
}

// ---------------------------------------------------------------- Wi-Fi, through NetworkManager

struct Network { string name; int signal = 0; bool used = false, open = false; };

// nmcli's short form: fields between colons, with \\ before a colon that belongs to a name.
static Row fields(const string &line) {
    Row v(1);
    for (size_t i = 0; i < line.size(); i++)
        if (line[i] == '\\' && i + 1 < line.size()) v.back() += line[++i];
        else if (line[i] == ':') v.emplace_back();
        else v.back() += line[i];
    return v;
}

static Row lines_of(const string &text) {
    Row v(1);
    for (char c : text) if (c == '\n') v.emplace_back(); else v.back() += c;
    return v;
}

static void show_networks(bool look);

static void wifi_done(bool ok, const string &words) {
    read_wifi();
    say(ok ? "Connected." : "Not connected: " + words);
    show_networks(false);
}

static string ask_password(const string &name) {
    GtkWidget *d = gtk_dialog_new_with_buttons("Wi-Fi", GTK_WINDOW(A.window), GTK_DIALOG_MODAL, "Cancel", GTK_RESPONSE_CANCEL,
                                               "Connect", GTK_RESPONSE_YES, nullptr);
    roomy(d);
    GtkWidget *b = gtk_dialog_get_content_area(GTK_DIALOG(d)), *e = gtk_entry_new();
    add(b, label("Password for " + name, 0, "big"));
    gtk_entry_set_input_purpose(GTK_ENTRY(e), GTK_INPUT_PURPOSE_PASSWORD);   // shown while typing: it is a small keyboard
    gtk_entry_set_activates_default(GTK_ENTRY(e), TRUE);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_YES);
    add(b, e);
    gtk_widget_show_all(d);
    string typed = run(d) == GTK_RESPONSE_YES ? text_of(e) : "";
    gtk_widget_destroy(d);
    return typed;
}

static void pick_network(const Network &n) {
    if (n.used) {
        if (ask("Connected to " + n.name + ".\n\nForget this network and its password?", "Forget"))
            run_later({"nmcli", "connection", "delete", "id", n.name.c_str()}, [](bool, const string &) { show_networks(false); });
        return;
    }
    run_later({"nmcli", "-t", "-f", "NAME,TYPE", "connection", "show"}, [n](bool, const string &out) {
        bool known = false;
        for (auto &l : lines_of(out)) {
            Row f = fields(l);
            known = known || (f.size() == 2 && f[0] == n.name && f[1] == "802-11-wireless");
        }
        if (known) {
            say("Connecting to " + n.name + "...");
            return run_later({"nmcli", "connection", "up", "id", n.name.c_str()}, wifi_done);
        }
        string password = n.open ? "" : ask_password(n.name);
        if (!n.open && password.empty()) return;
        say("Connecting to " + n.name + "...");
        if (n.open) run_later({"nmcli", "device", "wifi", "connect", n.name.c_str()}, wifi_done);
        else run_later({"nmcli", "device", "wifi", "connect", n.name.c_str(), "password", password.c_str()}, wifi_done);
    });
}

static void show_networks(bool look) {
    run_later({"nmcli", "-t", "-f", "WIFI-HW,WIFI", "radio"}, [look](bool ok, const string &out) {
        Row f = fields(out);
        bool there = ok && f.size() == 2 && f[0] == "enabled", on = there && f[1] == "enabled";
        set_switch(A.with_wifi, on);
        gtk_widget_set_sensitive(A.with_wifi, there);
        if (!on) {
            empty(A.networks);
            add(A.networks, label(there ? "Wi-Fi is off." : "No Wi-Fi.", .5, "big"));
            gtk_widget_show_all(A.networks);
            return;
        }
        if (look) say("Looking for networks...");
        run_later({"nmcli", "-t", "-f", "IN-USE,SIGNAL,SECURITY,SSID", "device", "wifi", "list", "--rescan", look ? "yes" : "no"},
                  [look](bool, const string &out) {
            if (look) say("");
            std::vector<Network> all;
            for (auto &l : lines_of(out)) {
                Row f = fields(l);
                if (f.size() != 4 || f[3].empty()) continue;   // no name: hidden
                Network n{f[3], atoi(f[1].c_str()), f[0] == "*", f[2].empty()};
                auto old = std::find_if(all.begin(), all.end(), [&](const Network &o) { return o.name == n.name; });
                if (old == all.end()) all.push_back(n);
                else old->used = old->used || n.used, old->signal = std::max(old->signal, n.signal);
            }
            std::stable_sort(all.begin(), all.end(), [](const Network &a, const Network &b) {
                return a.used != b.used ? a.used : a.signal > b.signal;
            });
            empty(A.networks);
            if (all.empty()) add(A.networks, label("No networks found.", .5, "big"));
            for (auto &n : all)
                add(A.networks, button((n.name + "\n" + (n.used ? "connected, " : "") + "signal " + std::to_string(n.signal) + " %" +
                                        (n.open ? ", no password" : "")).c_str(), [n] { pick_network(n); }));
            gtk_widget_show_all(A.networks);
        });
    });
}

static void wifi_page() {
    GtkWidget *v = inner_page("wifi", "Wi-Fi");
    A.with_wifi = toggle(card(v, nullptr), "Wi-Fi", [](bool on) {
        run_later({"nmcli", "radio", "wifi", on ? "on" : "off"}, [on](bool ok, const string &words) {
            if (!ok) say("That did not work: " + words);
            // The networks are there a few seconds after it is on.
            g_timeout_add_seconds(on ? 4 : 0, [](gpointer) -> gboolean { show_networks(true); return G_SOURCE_REMOVE; }, nullptr);
        });
    });
    add(v, button("Look for networks", [] { show_networks(true); }, "plain"));
    A.networks = box(true);
    add(v, scrolled(A.networks), true);
}

// ---------------------------------------------------------------- the light of the screen

static std::vector<string> lights() {
    std::vector<string> v;
    string dir = g_getenv("BACKLIGHT") ? g_getenv("BACKLIGHT") : "/sys/class/backlight";   // the other one is for the test
    if (GDir *d = g_dir_open(dir.c_str(), 0, nullptr)) {
        while (const char *n = g_dir_read_name(d)) v.push_back(dir + "/" + n);
        g_dir_close(d);
    }
    return v;
}

static int number_in(const string &file) {
    char *t = nullptr;
    int n = g_file_get_contents(file.c_str(), &t, nullptr, nullptr) ? atoi(t) : -1;
    g_free(t);
    return n;
}

// The eye sees small steps better in the dark: so the light goes with the square of the slider. Never quite off.
static void put_light() {
    for (auto &l : lights()) {
        int most = number_in(l + "/max_brightness"), least = std::max(1, most / 100);
        FILE *f = most > 0 ? fopen((l + "/brightness").c_str(), "w") : nullptr;
        if (!f) continue;
        fprintf(f, "%d\n", least + (most - least) * A.brightness * A.brightness / 10000);
        fclose(f);
    }
}

static void read_light() {
    for (auto &l : lights()) {
        int most = number_in(l + "/max_brightness"), least = std::max(1, most / 100), now = number_in(l + "/brightness");
        if (most <= least || now < 0 || access((l + "/brightness").c_str(), W_OK)) continue;
        A.brightness = 0;
        while (A.brightness < 100 && least + (most - least) * A.brightness * A.brightness / 10000 < now) A.brightness++;
        string kept = setting("brightness");
        if (!kept.empty()) A.brightness = std::max(0, std::min(100, atoi(kept.c_str()))), put_light();
    }
}

// ---------------------------------------------------------------- ringtones

static bool is_sound(const string &file) { return ends_with(file, ".wav") || ends_with(file, ".mp3"); }

// The names of what is in a folder, without the hidden things, in the order of the alphabet.
static Row names_in(const string &folder) {
    Row v;
    if (GDir *d = g_dir_open(folder.c_str(), 0, nullptr)) {
        while (const char *n = g_dir_read_name(d)) if (*n != '.') v.push_back(n);
        g_dir_close(d);
    }
    std::sort(v.begin(), v.end(), [](const string &a, const string &b) { return g_ascii_strcasecmp(a.c_str(), b.c_str()) < 0; });
    return v;
}

static string readable(const string &file_name) {
    char *t = g_filename_display_name(file_name.c_str());
    string v = t;
    g_free(t);
    return v;
}

static string tone_title(const string &name) { return name.empty() ? "Old bell" : readable(name.substr(0, name.size() - 4)); }

static void show_tones() {
    empty(A.tones);
    string now = tone();
    auto one_tone = [now](const string &name) {
        GtkWidget *line = box(false, 12);
        GtkWidget *mark = image("object-select-symbolic", 56, name == now ? "mark" : "hidden");
        row(line, tone_title(name), name == now ? "chosen" : name.empty() ? "always there" : "added", [name] {
            keep("ringtone", name);
            show_tones();
            if (A.sound == "off") stop_hearing(), start_ring(false);
        }, name == now, mark);
        if (!name.empty()) add(line, picture_button("user-trash-symbolic", "Remove", [name] {
            if (!ask("Remove the ringtone " + tone_title(name) + "?", "Remove it")) return;
            stop_hearing();
            unlink(tone_file(name).c_str());
            show_tones();
        }, "plain"));
        add(A.tones, line);
    };
    one_tone("");
    for (auto &n : names_in(tone_folder())) if (is_sound(n)) one_tone(n);
    gtk_widget_show_all(A.tones);
    set_line(A.tone_line, tone_title(now));
}

// Makes it a ringtone: a copy as it is, once its first seconds have been read without trouble.
static void add_tone(const string &file) {
    string name = file.substr(file.rfind('/') + 1);
    run_later({"sox", "-V1", "-t", ends_with(name, ".mp3") ? "mp3" : "wav", file.c_str(), "-n", "trim", "0", "5"}, [file, name](bool ok, const string &words) {
        string kept = name;
        for (int i = 2; !access(tone_file(kept).c_str(), F_OK); i++)
            kept = name.substr(0, name.size() - 4) + " " + std::to_string(i) + name.substr(name.size() - 4);
        if (!ok) {
            g_warning("ringtone: %s", words.c_str());
            return say(readable(name) + " could not be read as a sound.");
        }
        g_mkdir_with_parents(tone_folder().c_str(), 0700);
        GFile *from = g_file_new_for_path(file.c_str()), *to = g_file_new_for_path(tone_file(kept).c_str());
        GError *e = nullptr;
        if (g_file_copy(from, to, G_FILE_COPY_NONE, nullptr, nullptr, nullptr, &e)) {
            keep("ringtone", kept);
            open_page("tones");
            say(tone_title(kept) + " is the ringtone now.");
            if (A.sound == "off") start_ring(false);
        } else {
            say("Not added: " + string(e->message));
            g_error_free(e);
        }
        g_object_unref(from);
        g_object_unref(to);
    });
}

static void show_files() {   // the folders, and what can become a ringtone
    empty(A.files);
    string here = A.folder == "/" ? "" : A.folder;
    add(A.files, label(readable(A.folder), 0, "section"));
    if (!here.empty()) row(A.files, "..", "the folder above", [here] {
        A.folder = here.rfind('/') ? here.substr(0, here.rfind('/')) : "/";
        show_files();
    }, false, image("go-up-symbolic", 56, "quiet"));
    int n = 0;
    Row all = names_in(A.folder);
    for (auto &f : all) if (g_file_test((here + "/" + f).c_str(), G_FILE_TEST_IS_DIR)) {
        row(A.files, readable(f), "folder", [path = here + "/" + f] { A.folder = path; show_files(); }, false, image("folder-symbolic", 56, "quiet"));
        n++;
    }
    for (auto &f : all) if (is_sound(f) && g_file_test((here + "/" + f).c_str(), G_FILE_TEST_IS_REGULAR)) {
        row(A.files, readable(f), "touch it to add it", [path = here + "/" + f] { add_tone(path); }, false, image("audio-x-generic-symbolic", 56, "quiet"));
        n++;
    }
    if (!n) add(A.files, label("No folders and no .wav or .mp3 files here.", .5, "nothing"));
    gtk_widget_show_all(A.files);
}

// ---------------------------------------------------------------- settings

static int &call_volume();
static void set_volume(int &which, int to), dress();
static const char *const volume_names[] = {"Ringing and playback", "Calls, earpiece", "Calls, loudspeaker"};
static int *const volume_of[] = {&A.system, &A.earpiece, &A.speaker};

static const std::vector<std::pair<int, const char *>> times = {{30, "30 seconds"}, {60, "1 minute"}, {120, "2 minutes"}, {300, "5 minutes"},
                                                                {600, "10 minutes"}, {1800, "30 minutes"}, {0, "never"}};
static string dark_words() {
    for (auto &t : times) if (t.first == A.dark_after) return (A.dark_after ? "after " : "") + string(t.second);
    return "after " + std::to_string(A.dark_after) + " seconds";
}

static void open_page(const string &id) {
    stop_hearing();
    gtk_stack_set_visible_child_name(GTK_STACK(A.settings), id.c_str());
    if (id == "wifi") show_networks(true);
    else if (id == "status") show_status();
    else if (id == "tones") show_tones();
    else if (id == "files") A.folder = g_get_home_dir(), show_files();
    else if (id == "sound") for (int i = 0; i < 3; i++) gtk_range_set_value(GTK_RANGE(A.sound_sliders[i]), *volume_of[i]);
    else show_data();
}

static GtkWidget *settings_page() {
    A.settings = gtk_stack_new();
    gtk_stack_set_vhomogeneous(GTK_STACK(A.settings), FALSE);
    GtkWidget *v = box(true, 12), *c = card(v, "Screen");
    if (A.brightness < 0) add(c, label("The brightness cannot be set with this kernel.", 0, "line"));
    else gtk_range_set_value(GTK_RANGE(slider_line(c, "Brightness", [](GtkRange *r, gpointer) {
        if (int(gtk_range_get_value(r)) == A.brightness) return;
        A.brightness = int(gtk_range_get_value(r));
        // A finger on the slider gives many changes: they are set together.
        if (!A.light) A.light = g_timeout_add(50, [](gpointer) -> gboolean {
            A.light = 0;
            put_light();
            keep("brightness", std::to_string(A.brightness));
            return G_SOURCE_REMOVE;
        }, nullptr);
    })), A.brightness);
    A.dark_line = line(c, "Screen turns off", [] {
        Row names;
        int now = -1;
        for (auto &t : times) {
            if (t.first == A.dark_after) now = int(names.size());
            names.push_back(t.second);
        }
        int i = choose("Screen turns off after", names, now);
        if (i < 0) return;
        A.dark_after = times[i].first;
        keep("dark after", std::to_string(A.dark_after));
        set_line(A.dark_line, dark_words());
    });
    A.dark_after = atoi(setting("dark after", std::to_string(A.dark_after)).c_str());
    set_line(A.dark_line, dark_words());
    set_switch(toggle(c, "Dark Theme", [](bool on) {
        A.looks_dark = on;
        keep("dark colours", on ? "on" : "off");
        dress();
    }), A.looks_dark);

    c = card(v, "Network");
    A.wifi_line = line(c, "Wi-Fi", [] { open_page("wifi"); });
    A.with_data = toggle(c, "Mobile data", [](bool on) {
        say(on ? "Connecting..." : "");
        run_later({"nmcli", "connection", "modify", "mobile-data", "connection.autoconnect", on ? "yes" : "no"}, [on](bool, const string &) {
            run_later({"nmcli", "connection", on ? "up" : "down", "mobile-data"}, [on](bool ok, const string &words) {
                say(ok ? on ? "Mobile data is on." : "Mobile data is off." : "That did not work: " + words);
                show_data();
            });
        });
    });
    A.with_5g = toggle(c, "5G (off: 4G only)", [](bool on) {
        if (A.modem.empty() || !A.calls.empty()) {
            say(A.modem.empty() ? "No modem." : "Not during a call.");
            return set_switch(A.with_5g, !on);
        }
        keep("5g", on ? "on" : "off");
        set_modes(on);
        say("The phone looks for the network again. That can take some minutes.");
    });
    A.with_radio = toggle(c, "Mobile radio", [](bool on) {
        if (!on && !ask("Without the radio there are no calls and no texts.", "Switch off")) return set_switch(A.with_radio, true);
        call_mm(A.modem, IF_MODEM, "Enable", g_variant_new("(b)", on), [](GVariant *v, const string &wrong) {
            if (!v) say("That did not work: " + wrong);
            poll(nullptr);
        }, 60);
    });

    c = card(v, "Sound");
    line(c, "Volumes", [] { open_page("sound"); });
    A.tone_line = line(c, "Ringtones", [] { open_page("tones"); });

    c = card(v, "Phone");
    line(c, "Status", [] { open_page("status"); });
    gtk_stack_add_named(GTK_STACK(A.settings), scrolled(v), "list");

    wifi_page();

    v = inner_page("sound", "Volumes");
    c = card(v, nullptr);
    static void (*const moved[])(GtkRange *, gpointer) = {
        [](GtkRange *r, gpointer) { set_volume(A.system, int(gtk_range_get_value(r))); },
        [](GtkRange *r, gpointer) { set_volume(A.earpiece, int(gtk_range_get_value(r))); },
        [](GtkRange *r, gpointer) { set_volume(A.speaker, int(gtk_range_get_value(r))); }};
    for (int i = 0; i < 3; i++) {
        A.sound_sliders[i] = slider_line(c, volume_names[i], moved[i]);
    }
    add(v, button("Hear the ring", [] { if (A.sound == "off") start_ring(false); }, "plain"));

    v = inner_page("tones", "Ringtones");
    add(v, label("Touch one to choose it and to hear it.", .5, "small"));
    A.tones = box(true, 4);
    add(v, scrolled(A.tones), true);
    add(v, button("Add a .wav or .mp3 file", [] { open_page("files"); }, "plain"));
    show_tones();
    v = inner_page("files", "Add a ringtone", "tones");
    A.files = box(true, 4);
    add(v, scrolled(A.files), true);

    v = inner_page("status", "Status");
    A.status = label("", 0, "mono");
    c = card(v, nullptr);
    add(c, A.status);
    add(v, button("Look again", [] { show_status(); }, "plain"));
    add(v, label("Do not rely on this phone for emergency calls.", .5, "small"));
    return A.settings;
}

static GtkWidget *call_page() {
    GtkWidget *v = box(true, 30), *people = box(true, 30), *h = box(false, 40);
    gtk_container_set_border_width(GTK_CONTAINER(v), 50);
    gtk_widget_set_valign(people, GTK_ALIGN_CENTER);
    A.who = label("", .5, "who");
    A.what = label("", .5, "big");
    gtk_label_set_justify(GTK_LABEL(A.who), GTK_JUSTIFY_CENTER);
    A.answer = button("Answer", [] {
        stop_ring();
        set_sound("earpiece");
        call_mm(A.shown, "org.freedesktop.ModemManager1.Call", "Accept", nullptr,
                [](GVariant *v, const string &wrong) { if (!v) gtk_label_set_text(GTK_LABEL(A.what), wrong.c_str()); });
    }, "good");
    gtk_style_context_add_class(gtk_widget_get_style_context(A.answer), "wide");
    A.hangup = button("Hang up", [] {
        string path = A.shown;
        auto it = A.calls.find(path);
        if (it != A.calls.end() && it->second.incoming && !it->second.answered) it->second.refused = true;
        call_mm(path, "org.freedesktop.ModemManager1.Call", "Hangup", nullptr, [path](GVariant *v, const string &) {
            if (!v) end_call(path);
        });
    }, "bad");
    gtk_style_context_add_class(gtk_widget_get_style_context(A.hangup), "wide");
    A.loud = button("Loudspeaker", [] {
        set_sound(A.sound == "speaker" ? "earpiece" : "speaker");
        show_call();
    }, "loud");
    gtk_button_set_image(GTK_BUTTON(A.loud), gtk_image_new_from_icon_name("audio-volume-high-symbolic", GTK_ICON_SIZE_DIALOG));
    gtk_button_set_image_position(GTK_BUTTON(A.loud), GTK_POS_TOP);
    gtk_button_set_always_show_image(GTK_BUTTON(A.loud), TRUE);
    gtk_widget_set_halign(A.loud, GTK_ALIGN_CENTER);
    // The buttons are at the bottom, for a thumb: refuse left, answer right.
    gtk_box_set_homogeneous(GTK_BOX(h), TRUE);
    add(h, A.hangup, true);
    add(h, A.answer, true);
    add(people, image("avatar-default-symbolic", 220, "quiet"));
    add(people, A.who);
    add(people, A.what);
    add(v, people, true);
    add(v, A.loud);
    add(v, h);
    gtk_widget_set_no_show_all(A.answer, TRUE);
    gtk_widget_set_no_show_all(A.loud, TRUE);
    return v;
}

// ---------------------------------------------------------------- screen lock

static void run_screen(const char *what) {
    const char *args[] = {"/usr/lib/old-phone/screen", what, nullptr};
    if (const char *other = g_getenv("SCREEN")) args[0] = other;   // for the test
    GError *e = nullptr;
    if (!g_spawn_sync(nullptr, const_cast<char **>(args), nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, nullptr, nullptr, &e)) {
        g_warning("screen: %s", e->message);
        g_clear_error(&e);
    }
}

static void fill_shade() {
    char t[64];
    time_t now = time(nullptr);
    strftime(t, sizeof t, "%H:%M", localtime(&now));
    gtk_label_set_text(GTK_LABEL(A.shade_clock), t);
    strftime(t, sizeof t, "%A %e %B", localtime(&now));
    gtk_label_set_text(GTK_LABEL(A.shade_date), t);
    int texts = unseen_texts(), missed = unseen_calls();
    string news = missed ? std::to_string(missed) + (missed == 1 ? " missed call" : " missed calls") : "";
    if (texts) news += (missed ? "\n" : "") + std::to_string(texts) + (texts == 1 ? " new text" : " new texts");
    gtk_label_set_text(GTK_LABEL(A.shade_news), news.c_str());
}

// An open menu, of whichever program, takes all keys and touches for itself. Then neither the lock nor a call can be used, so it is
// closed: with Escape, as a menu in a menu needs one for each. A program that then still holds on may wait for the end of a touch that it
// missed (JWM's panel did): it gets a whole one.
static void close_menus() {
    Window root = DefaultRootWindow(A.keys), w;
    for (int i = 0; i < 9; i++) {
        int n;
        unsigned buttons;
        if (XGrabPointer(A.keys, root, False, 0, GrabModeAsync, GrabModeAsync, None, None, CurrentTime) != AlreadyGrabbed) break;
        XQueryPointer(A.keys, root, &w, &w, &n, &n, &n, &n, &buttons);
        if (buttons & (Button1Mask | Button2Mask | Button3Mask)) break;   // no menu, only a finger that is still down
        if (i == 8) g_warning("a program does not give up the screen");
        KeyCode escape = XKeysymToKeycode(A.keys, XK_Escape);
        for (Bool down : {True, False})
            if (i == 5) XTestFakeButtonEvent(A.keys, 1, down, 0);
            else XTestFakeKeyEvent(A.keys, escape, down, 0);
        XSync(A.keys, False);
        g_usleep(80000);
    }
    XUngrabPointer(A.keys, CurrentTime);
    XSync(A.keys, False);
}

// Dark: black, no light, no touch. Lit: the call if there is one, else the lock, else the desktop.
static void set_dark(bool dark) {
    bool change = dark != A.dark;
    A.dark = dark;
    A.slide = 0;
    if (!dark) A.lit = g_get_monotonic_time();
    bool shade = dark || (A.locked && A.shown.empty());
    if (shade) set_turned(false);
    if (dark) stop_hearing();
    if (shade || !A.shown.empty()) close_menus();
    if (shade) {
        gtk_widget_hide(A.volumes);
        fill_shade();
        gtk_widget_set_visible(A.shade_box, !dark);
        gtk_widget_show(A.shade);
        gdk_window_raise(gtk_widget_get_window(A.shade));
    } else gtk_widget_hide(A.shade);
    gtk_widget_queue_draw(A.slider);
    if (change) run_screen(dark ? "off" : "on");
}

static void power_key() {
    if (!A.dark && A.shown.empty()) A.locked = true;
    set_dark(!A.dark);
}

static gint64 idle_ms() {   // since the last touch or key
    static XSyncCounter counter = None;
    Display *d = gdk_x11_get_default_xdisplay();
    if (!counter) {
        int event, error, major, minor, n = 0;
        if (!XSyncQueryExtension(d, &event, &error) || !XSyncInitialize(d, &major, &minor)) return 0;
        XSyncSystemCounter *list = XSyncListSystemCounters(d, &n);
        for (int i = 0; i < n; i++) if (string(list[i].name) == "IDLETIME") counter = list[i].counter;
        XSyncFreeSystemCounterList(list);
    }
    XSyncValue v;
    if (!counter || !XSyncQueryCounter(d, counter, &v)) return 0;
    gint64 idle = (gint64(XSyncValueHigh32(v)) << 32 | XSyncValueLow32(v));
    return std::min(idle, (g_get_monotonic_time() - A.lit) / 1000);
}

static int idle_seconds() { return int(idle_ms() / 1000); }

// Programs that show a video ask that the screen stays on (org.freedesktop.ScreenSaver, as on other desktops). The wish ends
// when they take it back, or end. It counts only while they can be seen: not for a locked screen, and not during a call.
static struct { std::map<guint, guint> wishes; guint next = 1; } awake;   // the number we gave out -> the watch on the program

static void end_wish(guint cookie) {
    auto it = awake.wishes.find(cookie);
    if (it == awake.wishes.end()) return;
    g_bus_unwatch_name(it->second);
    awake.wishes.erase(it);
    A.lit = g_get_monotonic_time();   // the time until dark begins now
}

static void answer_wishes() {
    static const char XML[] =
        "<node><interface name='org.freedesktop.ScreenSaver'>"
        "<method name='Inhibit'><arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='u' direction='out'/></method>"
        "<method name='UnInhibit'><arg type='u' direction='in'/></method>"
        "<method name='GetActive'><arg type='b' direction='out'/></method>"
        "<method name='SimulateUserActivity'/>"
        "</interface></node>";
    GDBusConnection *bus = g_application_get_dbus_connection(G_APPLICATION(A.app));
    if (!bus) return;
    GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(XML, nullptr);
    static const GDBusInterfaceVTable calls = {[](GDBusConnection *bus, const gchar *sender, const gchar *, const gchar *, const gchar *method,
                                                  GVariant *with, GDBusMethodInvocation *call, gpointer) {
        string m = method;
        if (m == "Inhibit") {
            guint cookie = awake.next++;
            awake.wishes[cookie] = g_bus_watch_name_on_connection(bus, sender, G_BUS_NAME_WATCHER_FLAGS_NONE, nullptr,
                [](GDBusConnection *, const gchar *, gpointer cookie) {
                    // Not from inside the watch that this ends.
                    g_idle_add([](gpointer cookie) -> gboolean { end_wish(GPOINTER_TO_UINT(cookie)); return G_SOURCE_REMOVE; }, cookie);
                }, GUINT_TO_POINTER(cookie), nullptr);
            g_dbus_method_invocation_return_value(call, g_variant_new("(u)", cookie));
        } else if (m == "UnInhibit") {
            guint cookie;
            g_variant_get(with, "(u)", &cookie);
            end_wish(cookie);
            g_dbus_method_invocation_return_value(call, nullptr);
        } else if (m == "GetActive") g_dbus_method_invocation_return_value(call, g_variant_new("(b)", gboolean(A.dark)));
        else g_dbus_method_invocation_return_value(call, nullptr);
    }, nullptr, nullptr, {}};
    for (const char *path : {"/org/freedesktop/ScreenSaver", "/ScreenSaver"})
        g_dbus_connection_register_object(bus, path, node->interfaces[0], &calls, nullptr, nullptr, nullptr);
    g_dbus_node_info_unref(node);
    g_bus_own_name_on_connection(bus, "org.freedesktop.ScreenSaver", G_BUS_NAME_OWNER_FLAGS_NONE, nullptr, nullptr, nullptr, nullptr);
}

// Once a second: the screen goes dark by itself.
static gboolean watch_idle(gpointer) {
    who_gets_fingers();
    if (A.dark) return G_SOURCE_CONTINUE;
    int limit = A.dark_after;
    auto it = A.calls.find(A.shown);
    if (it != A.calls.end()) {
        // Ringing or on the loudspeaker: it stays on. At the ear: off at once, before a cheek presses something.
        if ((it->second.incoming && it->second.state == 3) || A.sound == "speaker") return G_SOURCE_CONTINUE;
        limit = 3;
    } else if (A.locked) {
        limit = 10;
        fill_shade();
    } else if (!awake.wishes.empty()) return G_SOURCE_CONTINUE;
    if (const char *other = g_getenv("IDLE")) limit = limit * atoi(other) / 100;   // for the test
    if (limit && idle_seconds() >= limit) {
        if (A.shown.empty()) A.locked = true;
        set_dark(true);
    }
    return G_SOURCE_CONTINUE;
}

static gboolean draw_slider(GtkWidget *w, cairo_t *c, gpointer) {
    double width = gtk_widget_get_allocated_width(w), h = gtk_widget_get_allocated_height(w);
    cairo_set_source_rgb(c, .15, .25, .31);
    cairo_rectangle(c, 0, 0, width, h);
    cairo_fill(c);
    PangoLayout *text = gtk_widget_create_pango_layout(w, "Slide to unlock  >>>");
    int tw, th;
    pango_layout_get_pixel_size(text, &tw, &th);
    cairo_set_source_rgba(c, 1, 1, 1, 1 - A.slide);
    cairo_move_to(c, (width + h - tw) / 2, (h - th) / 2);
    pango_cairo_show_layout(c, text);
    g_object_unref(text);
    cairo_set_source_rgb(c, .23, .49, .65);
    cairo_rectangle(c, A.slide * (width - h), 0, h, h);
    cairo_fill(c);
    return TRUE;
}

static void build_shade() {
    Display *d = gdk_x11_get_default_xdisplay();
    A.shade = gtk_window_new(GTK_WINDOW_POPUP);
    gtk_window_group_add_window(gtk_window_group_new(), GTK_WINDOW(A.shade));   // so that no dialog keeps the slide from working
    gtk_window_set_title(GTK_WINDOW(A.shade), "Lock");
    int scale = gtk_widget_get_scale_factor(A.shade), width = DisplayWidth(d, DefaultScreen(d)) / scale, height = DisplayHeight(d, DefaultScreen(d)) / scale;
    gtk_window_set_default_size(GTK_WINDOW(A.shade), width, height);
    gtk_window_move(GTK_WINDOW(A.shade), 0, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(A.shade), "shade");
    A.shade_box = box(true, 24);
    gtk_container_set_border_width(GTK_CONTAINER(A.shade_box), 60);
    A.shade_clock = label("", .5, "clock");
    A.shade_date = label("", .5, "who");
    A.shade_news = label("", .5, "who");
    gtk_label_set_justify(GTK_LABEL(A.shade_news), GTK_JUSTIFY_CENTER);
    for (GtkWidget *l : {A.shade_clock, A.shade_date, A.shade_news}) gtk_label_set_line_wrap(GTK_LABEL(l), FALSE);
    A.slider = gtk_drawing_area_new();
    gtk_widget_set_size_request(A.slider, -1, 200 / scale);
    gtk_widget_add_events(A.slider, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_BUTTON1_MOTION_MASK);
    g_signal_connect(A.slider, "draw", G_CALLBACK(draw_slider), nullptr);
    // It has to start at the handle: a touch further on does nothing.
    static bool held;
    auto at = [](GtkWidget *w, double x) {
        double h = gtk_widget_get_allocated_height(w);
        A.slide = std::max(0., std::min(1., (x - h / 2) / (gtk_widget_get_allocated_width(w) - h)));
        gtk_widget_queue_draw(w);
    };
    static auto move = at;
    g_signal_connect(A.slider, "button-press-event", G_CALLBACK(+[](GtkWidget *w, GdkEventButton *e, gpointer) -> gboolean {
        held = e->button == 1 && e->x < gtk_widget_get_allocated_height(w) * 1.3;
        return TRUE;
    }), nullptr);
    g_signal_connect(A.slider, "motion-notify-event", G_CALLBACK(+[](GtkWidget *w, GdkEventMotion *e, gpointer) -> gboolean {
        if (held) move(w, e->x);
        return TRUE;
    }), nullptr);
    g_signal_connect(A.slider, "button-release-event", G_CALLBACK(+[](GtkWidget *w, GdkEventButton *e, gpointer) -> gboolean {
        if (held) move(w, e->x);
        bool open = held && A.slide > .8;
        held = false;
        A.slide = 0;
        gtk_widget_queue_draw(w);
        if (open) {
            A.locked = false;
            who_gets_fingers();
            set_dark(false);
            looked();
        }
        return TRUE;
    }), nullptr);
    GtkWidget *space = box(true);
    add(A.shade_box, A.shade_clock);
    add(A.shade_box, A.shade_date);
    add(A.shade_box, A.shade_news);
    add(A.shade_box, space, true);
    add(A.shade_box, A.slider);
    gtk_container_add(GTK_CONTAINER(A.shade), A.shade_box);
    gtk_widget_show_all(A.shade_box);
    gtk_widget_realize(A.shade);
    GdkCursor *none = gdk_cursor_new_for_display(gdk_display_get_default(), GDK_BLANK_CURSOR);
    gdk_window_set_cursor(gtk_widget_get_window(A.shade), none);
    g_object_unref(none);
    // Whatever comes in front of it goes behind it again.
    gtk_widget_add_events(A.shade, GDK_VISIBILITY_NOTIFY_MASK);
    g_signal_connect(A.shade, "visibility-notify-event", G_CALLBACK(+[](GtkWidget *w, GdkEventVisibility *e, gpointer) -> gboolean {
        if (e->state != GDK_VISIBILITY_UNOBSCURED) gdk_window_raise(gtk_widget_get_window(w));
        return FALSE;
    }), nullptr);
    A.lit = g_get_monotonic_time();
    run_screen("on");   // if an earlier one ended in the dark
    g_timeout_add_seconds(1, watch_idle, nullptr);
    g_timeout_add(250, watch_browser, nullptr);
}

// ---------------------------------------------------------------- volume

static int &call_volume() { return A.sound == "speaker" ? A.speaker : A.earpiece; }

static void show_volumes() {   // the small window with the sliders; it goes away by itself
    if (gtk_widget_get_visible(A.shade)) return;
    gtk_label_set_text(GTK_LABEL(A.call_name), A.sound == "speaker" ? "Call volume, loudspeaker" : "Call volume, earpiece");
    gtk_range_set_value(GTK_RANGE(A.call_slider), call_volume());
    gtk_range_set_value(GTK_RANGE(A.system_slider), A.system);
    gtk_widget_show(A.volumes);
    gdk_window_raise(gtk_widget_get_window(A.volumes));
    if (A.louder) g_source_remove(A.louder);
    A.louder = g_timeout_add_seconds(4, [](gpointer) -> gboolean {
        A.louder = 0;
        gtk_widget_hide(A.volumes);
        return G_SOURCE_REMOVE;
    }, nullptr);
}

static void set_volume(int &which, int to) {
    to = std::max(0, std::min(100, to));
    if (to == which) return;
    which = to;
    // A finger on a slider gives many changes: they are set together, ten times a second.
    if (!A.slid) A.slid = g_timeout_add(100, [](gpointer) -> gboolean {
        A.slid = 0;
        for (auto &v : {std::make_pair("earpiece", A.earpiece), std::make_pair("speaker", A.speaker), std::make_pair("system", A.system)})
            keep(string("volume ") + v.first, std::to_string(v.second));
        run_sound("volume");
        return G_SOURCE_REMOVE;
    }, nullptr);
}

static void build_volumes() {
    Display *d = gdk_x11_get_default_xdisplay();
    for (auto &v : {std::make_pair("earpiece", &A.earpiece), std::make_pair("speaker", &A.speaker), std::make_pair("system", &A.system)}) {
        string kept = setting(string("volume ") + v.first);
        if (!kept.empty()) *v.second = std::max(0, std::min(100, atoi(kept.c_str())));
    }
    A.volumes = gtk_window_new(GTK_WINDOW_POPUP);
    gtk_window_group_add_window(gtk_window_group_new(), GTK_WINDOW(A.volumes));
    gtk_window_set_title(GTK_WINDOW(A.volumes), "Volume");
    int scale = gtk_widget_get_scale_factor(A.volumes), width = DisplayWidth(d, DefaultScreen(d)) / scale;
    gtk_window_set_default_size(GTK_WINDOW(A.volumes), width * 9 / 10, -1);
    gtk_window_move(GTK_WINDOW(A.volumes), width / 20, 120 / scale);
    GtkWidget *v = box(true, 16);
    gtk_container_set_border_width(GTK_CONTAINER(v), 36);
    gtk_style_context_add_class(gtk_widget_get_style_context(A.volumes), "dialog");
    A.call_name = label("", 0, "big");
    A.call_slider = slider([](GtkRange *r, gpointer) { set_volume(call_volume(), int(gtk_range_get_value(r))); show_volumes(); });
    A.system_slider = slider([](GtkRange *r, gpointer) { set_volume(A.system, int(gtk_range_get_value(r))); show_volumes(); });
    add(v, A.call_name);
    add(v, A.call_slider);
    GtkWidget *system = label("System volume: ringing and playback", 0, "big");
    for (GtkWidget *l : {A.call_name, system}) gtk_label_set_line_wrap(GTK_LABEL(l), FALSE);   // else the window gets too high
    add(v, system);
    add(v, A.system_slider);
    // Rings once, to hear how loud it is. Not during a call.
    add(v, button("Hear it", [] {
        if (A.sound == "off") start_ring(false);
        show_volumes();
    }));
    gtk_container_add(GTK_CONTAINER(A.volumes), v);
    gtk_widget_show_all(v);
    gtk_widget_realize(A.volumes);

    run_sound("volume");
}

static void change_volume(int by) {   // the one that is in use
    int &which = A.sound == "off" ? A.system : call_volume();
    set_volume(which, which + by);
    show_volumes();
}

// Some words over whatever is on the screen, for a moment.
static void tell(const string &text) {
    static GtkWidget *window, *words;
    static guint timer;
    if (!window) {
        window = gtk_window_new(GTK_WINDOW_POPUP);
        gtk_window_set_title(GTK_WINDOW(window), "Notice");
        gtk_style_context_add_class(gtk_widget_get_style_context(window), "dialog");
        words = label("", .5, "big");
        gtk_label_set_line_wrap(GTK_LABEL(words), FALSE);
        gtk_container_set_border_width(GTK_CONTAINER(window), 36);
        gtk_container_add(GTK_CONTAINER(window), words);
        gtk_widget_show(words);
    }
    gtk_label_set_text(GTK_LABEL(words), text.c_str());
    int wide, scale = gtk_widget_get_scale_factor(window);
    Display *d = gdk_x11_get_default_xdisplay();
    gtk_widget_get_preferred_width(window, nullptr, &wide);
    gtk_window_resize(GTK_WINDOW(window), wide, 1);
    gtk_window_move(GTK_WINDOW(window), (DisplayWidth(d, DefaultScreen(d)) / scale - wide) / 2, 160 / scale);
    gtk_widget_show(window);
    gdk_window_raise(gtk_widget_get_window(window));
    if (timer) g_source_remove(timer);
    timer = g_timeout_add(2500, [](gpointer) -> gboolean { timer = 0; gtk_widget_hide(window); return G_SOURCE_REMOVE; }, nullptr);
}

static void screenshot() {   // Pivuan's program; it saves in ~/Pictures
    run_later({"pivuan-screenshot", "screen"}, [](bool ok, const string &words) {
        if (!ok) g_warning("screenshot: %s", words.c_str());
        tell(ok ? "Screenshot saved in Pictures" : "The screenshot did not work");
    });
}

// The power and volume keys. A raw event comes even while another program's menu has taken the keyboard.
// Power and volume down together take a picture of the screen. So with the screen lit, each of the two waits for a moment for the
// other one: until it is let go, and no longer than 0.2 s.
static void side_key(KeySym k, bool press) {
    static guint repeat, power, quieter;
    static int by;
    static auto forget = [](guint &timer) {
        bool was = timer;
        if (was) g_source_remove(timer);
        timer = 0;
        return was;
    };
    static auto change = [] {
        change_volume(by);
        repeat = g_timeout_add(500, [](gpointer) -> gboolean { change_volume(by); return G_SOURCE_CONTINUE; }, nullptr);   // held down
    };
    if (k == XF86XK_PowerOff) {
        if (!press) {
            if (forget(power)) power_key();
        } else if (forget(quieter)) screenshot();
        else if (A.dark) power_key();
        else power = g_timeout_add(200, [](gpointer) -> gboolean { power = 0; power_key(); return G_SOURCE_REMOVE; }, nullptr);
    } else if (k == XF86XK_AudioRaiseVolume || k == XF86XK_AudioLowerVolume) {
        forget(repeat);
        if (!press) {
            if (forget(quieter)) change_volume(by);
            return;
        }
        by = k == XF86XK_AudioRaiseVolume ? 10 : -10;
        if (by > 0 || A.dark) change();
        else if (forget(power)) screenshot();
        else quieter = g_timeout_add(200, [](gpointer) -> gboolean { quieter = 0; change(); return G_SOURCE_REMOVE; }, nullptr);
    }
}

static gboolean read_keys(gint, GIOCondition, gpointer) {
    static std::set<int> down;
    while (XPending(A.keys)) {
        XEvent x;
        XNextEvent(A.keys, &x);
        if (x.type != GenericEvent || !XGetEventData(A.keys, &x.xcookie)) continue;
        if (x.xcookie.evtype == XI_RawKeyPress || x.xcookie.evtype == XI_RawKeyRelease) {
            int code = static_cast<XIRawEvent *>(x.xcookie.data)->detail;
            bool press = x.xcookie.evtype == XI_RawKeyPress, again = press && down.count(code);
            press ? (void)down.insert(code) : (void)down.erase(code);
            if (!again) side_key(XkbKeycodeToKeysym(A.keys, KeyCode(code), 0, 0), press);
        }
        XFreeEventData(A.keys, &x.xcookie);
    }
    return G_SOURCE_CONTINUE;
}

static void watch_keys() {
    A.keys = XOpenDisplay(nullptr);
    if (!A.keys) g_error("no second connection to the screen");
    int opcode, event, error, major = 2, minor = 2;
    if (!XQueryExtension(A.keys, "XInputExtension", &opcode, &event, &error) || XIQueryVersion(A.keys, &major, &minor) != Success)
        g_error("the X server is too old");
    unsigned char bits[XIMaskLen(XI_RawKeyRelease)] = {};
    XISetMask(bits, XI_RawKeyPress);
    XISetMask(bits, XI_RawKeyRelease);
    XIEventMask mask = {XIAllMasterDevices, sizeof bits, bits};
    XISelectEvents(A.keys, DefaultRootWindow(A.keys), &mask, 1);
    XSync(A.keys, False);
    g_unix_fd_add(ConnectionNumber(A.keys), G_IO_IN, read_keys, nullptr);
    // Other programs do not get these keys as well.
    Display *d = gdk_x11_get_default_xdisplay();
    gdk_x11_display_error_trap_push(gdk_display_get_default());
    for (KeySym k : {XF86XK_AudioRaiseVolume, XF86XK_AudioLowerVolume, XF86XK_PowerOff})
        if (KeyCode c = XKeysymToKeycode(d, k)) XGrabKey(d, c, AnyModifier, DefaultRootWindow(d), False, GrabModeAsync, GrabModeAsync);
    if (gdk_x11_display_error_trap_pop(gdk_display_get_default())) g_warning("another program has the side keys");
}

// The on-screen keyboard keeps its place at the bottom free, but JWM applies that only to windows maximized afterwards.
// So the page itself ends above the keyboard: this looks where Onboard's window is, each time windows come, go or move.
static int keyboard_top() {   // in pixels from the top of the screen; -1: not showing
    Display *d = gdk_x11_get_default_xdisplay();
    Window root = DefaultRootWindow(d), r, up;
    int top = -1;
    std::function<void(Window, int)> look = [&](Window w, int depth) {
        XWindowAttributes a;
        if (depth) {
            if (!XGetWindowAttributes(d, w, &a) || a.map_state != IsViewable) return;
            XClassHint c = {nullptr, nullptr};
            bool is = XGetClassHint(d, w, &c) && c.res_class && !g_ascii_strcasecmp(c.res_class, "onboard");
            if (c.res_name) XFree(c.res_name);
            if (c.res_class) XFree(c.res_class);
            int x, y;
            // The narrow ones are the letters it shows above a pressed key.
            if (is && a.width > DisplayWidth(d, DefaultScreen(d)) / 2 && XTranslateCoordinates(d, w, root, 0, 0, &x, &y, &r)) top = y;
        }
        Window *kids = nullptr;
        unsigned n = 0;
        if (depth < 2 && XQueryTree(d, w, &r, &up, &kids, &n))
            for (unsigned i = 0; i < n; i++) look(kids[i], depth + 1);
        if (kids) XFree(kids);
    };
    gdk_x11_display_error_trap_push(gdk_display_get_default());   // windows may vanish meanwhile
    look(root, 0);
    gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
    return top;
}

static void fit_soon();

// pivuan-long-press makes a finger a mouse, for programs that know only mice. A web browser knows fingers: one scrolls, two zoom.
// While one is in front, long-press stands aside (packages/patches/long-press).
static Window browser_in_front() {   // 0: another program, or nothing that can be touched now
    if (A.dark || A.locked || !A.shown.empty()) return 0;
    Display *d = gdk_x11_get_default_xdisplay();
    Atom type;
    int format;
    unsigned long n = 0, rest;
    unsigned char *data = nullptr;
    Window w = 0;
    bool browser = false;
    gdk_x11_display_error_trap_push(gdk_display_get_default());   // the window may be gone already
    if (XGetWindowProperty(d, DefaultRootWindow(d), gdk_x11_get_xatom_by_name("_NET_ACTIVE_WINDOW"), 0, 1, False, XA_WINDOW, &type,
                           &format, &n, &rest, &data) == Success && data && n && (w = *reinterpret_cast<Window *>(data))) {
        XClassHint c = {};
        if (XGetClassHint(d, w, &c)) {
            for (const char *name : {"brave", "chromium"})
                if (c.res_class && !g_ascii_strncasecmp(c.res_class, name, strlen(name))) browser = true;
            XFree(c.res_name);
            XFree(c.res_class);
        }
    }
    if (data) XFree(data);
    gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
    return browser ? w : 0;
}

static void who_gets_fingers() {
    static int before = -1;
    static pid_t told = 0;
    bool browser = browser_in_front();
    string file = string(g_get_user_runtime_dir()) + "/pivuan-long-press-" + std::to_string(getuid()) + ".pid";
    char *text = nullptr;
    pid_t pid = g_file_get_contents(file.c_str(), &text, nullptr, nullptr) ? atoi(text) : 0;
    g_free(text);
    if (pid <= 1 || (browser == before && pid == told)) return;
    // Only one that knows the signals: any other would end.
    char *state = nullptr;
    bool knows = false;
    if (g_file_get_contents(("/proc/" + std::to_string(pid) + "/status").c_str(), &state, nullptr, nullptr))
        if (const char *caught = strstr(state, "Name:\tpivuan-long-pre\n") ? strstr(state, "SigCgt:") : nullptr)
            knows = g_ascii_strtoull(caught + 7, nullptr, 16) >> (SIGUSR1 - 1) & 1;
    g_free(state);
    if (!knows) return;
    kill(pid, browser ? SIGUSR1 : SIGUSR2);
    before = browser;
    told = pid;
}

// Full screen in a browser is nearly always a video, and those are wide: the whole screen turns, for as long as it lasts. Two buttons
// at the edge, there for some seconds after a touch, turn it back and end the full screen: a page may have no button in reach.
static struct { bool on = false, full = false, kept = false; gint64 since = 0, touched = 0; GtkWidget *keys = nullptr; } turn;

static void set_turned(bool on) {
    if (on == turn.on) return;
    turn.on = on;
    if (turn.keys) gtk_widget_hide(turn.keys);   // it comes again in its new place
    run_screen(on ? "turned" : "upright");
}

static void press_key(KeySym k) {
    Display *d = gdk_x11_get_default_xdisplay();
    KeyCode c = XKeysymToKeycode(d, k);
    XTestFakeKeyEvent(d, c, True, 0);
    XTestFakeKeyEvent(d, c, False, 30);
    XFlush(d);
}

static void show_turn_keys() {
    if (!turn.keys) {
        turn.keys = gtk_window_new(GTK_WINDOW_POPUP);
        gtk_window_set_title(GTK_WINDOW(turn.keys), "Full screen");
        GtkWidget *b = box(true, 0);
        add(b, picture_button("object-rotate-right-symbolic", "Turn", [] { turn.kept = turn.on; set_turned(!turn.on); }, "over"));
        add(b, picture_button("window-close-symbolic", "Leave full screen", [] { press_key(XK_Escape); }, "over"));
        gtk_container_add(GTK_CONTAINER(turn.keys), b);
        gtk_widget_show_all(b);
    }
    // JWM puts a window in full screen before all others, each time it changes.
    if (gtk_widget_get_visible(turn.keys)) return gdk_window_raise(gtk_widget_get_window(turn.keys));
    Display *d = gdk_x11_get_default_xdisplay();
    int height, scale = gtk_widget_get_scale_factor(turn.keys);
    gtk_widget_get_preferred_height(turn.keys, nullptr, &height);
    gtk_window_move(GTK_WINDOW(turn.keys), 0, (DisplayHeight(d, DefaultScreen(d)) / scale - height) / 2);
    gtk_widget_show(turn.keys);
    gdk_window_raise(gtk_widget_get_window(turn.keys));
}

static gboolean watch_browser(gpointer) {
    Window w = browser_in_front();
    bool full = false, large = false;
    XWindowAttributes a = {};
    Display *d = gdk_x11_get_default_xdisplay();
    Atom state = gdk_x11_get_xatom_by_name("_NET_WM_STATE"), wide = gdk_x11_get_xatom_by_name("_NET_WM_STATE_MAXIMIZED_HORZ"),
         high = gdk_x11_get_xatom_by_name("_NET_WM_STATE_MAXIMIZED_VERT");
    if (w) {
        Atom type;
        int format;
        unsigned long n = 0, rest;
        unsigned char *data = nullptr;
        gdk_x11_display_error_trap_push(gdk_display_get_default());
        if (XGetWindowProperty(d, w, state, 0, 32, False, XA_ATOM, &type, &format, &n, &rest, &data) == Success && data)
            for (unsigned long i = 0; i < n; i++) {
                Atom one = reinterpret_cast<Atom *>(data)[i];
                if (one == gdk_x11_get_xatom_by_name("_NET_WM_STATE_FULLSCREEN")) full = true;
                if (one == wide) large = true;
            }
        if (data) XFree(data);
        if (!XGetWindowAttributes(d, w, &a)) a.width = 0;
        gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
    }
    gint64 now = g_get_monotonic_time() / 1000;
    if (full != turn.full) turn.full = full, turn.kept = false, turn.since = turn.touched = now;
    if (full) {
        if (now - turn.since >= 300) set_turned(!turn.kept);
        if (idle_ms() < 400) turn.touched = now;
        if (now - turn.touched < 4000) show_turn_keys();
        else if (turn.keys) gtk_widget_hide(turn.keys);
        return G_SOURCE_CONTINUE;
    }
    set_turned(false);
    if (turn.keys) gtk_widget_hide(turn.keys);
    // Back from full screen, a browser takes its own smallest size, and that is wider than a phone.
    if (w && !large && now - turn.since >= 300 && a.width > DisplayWidth(d, DefaultScreen(d))) {
        XEvent e = {};
        e.xclient.type = ClientMessage;
        e.xclient.window = w, e.xclient.message_type = state, e.xclient.format = 32;
        e.xclient.data.l[0] = 1, e.xclient.data.l[1] = long(wide), e.xclient.data.l[2] = long(high), e.xclient.data.l[3] = 2;
        XSendEvent(d, DefaultRootWindow(d), False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
        XFlush(d);
        turn.since = now + 700;   // time to do it
    }
    return G_SOURCE_CONTINUE;
}

static gboolean fit_keyboard(gpointer) {
    A.fit = 0;
    GdkWindow *w = gtk_widget_get_window(A.window);
    if (!w || !gtk_widget_get_mapped(A.window)) return G_SOURCE_REMOVE;
    int x, y, least, scale = gtk_widget_get_scale_factor(A.window), height = gdk_window_get_height(w), top = keyboard_top();
    gtk_widget_set_visible(A.bar, top < 0);   // while typing its place is needed
    // Opened while the keyboard was up, the window is short. Without the keyboard it is maximized again, once.
    static bool grown;
    GdkRectangle area;
    gdk_monitor_get_workarea(gdk_display_get_monitor_at_window(gdk_display_get_default(), w), &area);
    gdk_window_get_origin(w, &x, &y);
    if (top >= 0) grown = false;
    else if (!grown && gtk_window_is_maximized(GTK_WINDOW(A.window)) && y + height < area.y + area.height - 100 / scale) {
        grown = true;
        gtk_window_unmaximize(GTK_WINDOW(A.window));
        gtk_window_maximize(GTK_WINDOW(A.window));
        fit_soon();
        return G_SOURCE_REMOVE;
    }
    int now = gtk_widget_get_margin_bottom(A.top);
    gtk_widget_get_preferred_height(A.top, &least, nullptr);
    int cover = top < 0 ? 0 : std::max(0, y + height - top / scale);
    cover = std::max(0, std::min(cover, height - (least - now)));   // never so much that the window has to grow
    if (cover == now) return G_SOURCE_REMOVE;
    gtk_widget_set_margin_bottom(A.top, cover);
    if (!A.talk.empty()) show_lines();   // the newest text stays in sight
    return G_SOURCE_REMOVE;
}

static void fit_soon() { if (!A.fit) A.fit = g_timeout_add(120, fit_keyboard, nullptr); }

static void show_window() {
    if (!gtk_widget_get_visible(A.window)) gtk_widget_grab_focus(A.tabs["phone"]);   // not in the number: the keyboard would open
    gtk_widget_show(A.window);
    gtk_window_deiconify(GTK_WINDOW(A.window));
    gtk_window_present(GTK_WINDOW(A.window));
}

// The colours of the desktop, dark or light. The rest of the looks is the same for both.
static void dress() {
    static GtkCssProvider *css;
    if (!css) {
        css = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    g_object_set(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", gboolean(A.looks_dark), nullptr);
    string text = A.looks_dark
        ? "@define-color page #14191c; @define-color card #1f2b32; @define-color press #2f4450; @define-color ink #eef2f4;"
          "@define-color accent #5fb0dd; @define-color mine #1f4a38; @define-color alarm #ff6b63; @define-color rail #4a5f6b;"
        : "@define-color page #eef2f4; @define-color card #ffffff; @define-color press #cfdde5; @define-color ink #14191c;"
          "@define-color accent #22658c; @define-color mine #c4e6d2; @define-color alarm #c02020; @define-color rail #b9c8d0;";
    text +=
        "window, dialog, stack, scrolledwindow, viewport { background-color: @page; color: @ink; }"
        "button { padding: 14px; min-height: 80px; border: none; border-radius: 18px; background: @card; color: @ink; box-shadow: none; text-shadow: none; }"
        "button:active { background: @press; } button:disabled { opacity: .45; }"
        "button.row { background: transparent; padding: 14px 10px; } button.row:active { background: @press; }"
        "entry, textview { border: none; border-radius: 18px; box-shadow: none; }"
        "entry { background: @card; color: @ink; padding: 10px 20px; } textview, textview text { background: transparent; color: @ink; }"
        ".writing { background: @card; border-radius: 18px; padding: 14px 24px; }"
        ".key { font-size: 20pt; min-height: 150px; padding: 6px; border-radius: 30px; } .number { font-size: 24pt; background: transparent; }"
        "button.good { background: #2e7d4f; color: white; font-size: 13pt; padding: 14px 26px; } button.good:active { background: #3fa86b; }"
        "button.bad { background: #b3302f; color: white; font-size: 13pt; } button.bad:active { background: #d8504e; }"
        "button.chosen { background: @accent; color: @page; } button.wide { min-height: 150px; border-radius: 40px; }"
        ".big { font-size: 12pt; } .new { font-size: 12pt; font-weight: bold; color: @accent; } .small { font-size: 8pt; opacity: .75; }"
        ".nothing { font-size: 12pt; opacity: .6; padding: 80px 0; } .quiet { opacity: .6; } .missed { color: @alarm; } .hidden { opacity: 0; } .mark { color: @accent; }"
        ".dialog { border: 3px solid #3a7ca5; } .who { font-size: 20pt; } .mono { font-family: monospace; font-size: 8pt; padding: 24px; }"
        ".card { background: @card; border-radius: 24px; } .section { color: @accent; font-size: 9pt; font-weight: bold; padding: 14px 24px 0 24px; }"
        ".line { padding: 12px 24px; min-height: 100px; } .now { font-size: 10pt; opacity: .7; }"
        ".choice button { border-radius: 0; font-size: 11pt; } .choice button:first-child { border-radius: 18px 0 0 18px; }"
        ".choice button:last-child { border-radius: 0 18px 18px 0; } .choice button:checked { background: @accent; color: @page; }"
        ".bar { background: @card; padding: 8px 6px; } .bar button { background: transparent; padding: 8px 2px; font-size: 8pt; }"
        ".bar button:checked { background: @press; color: @accent; }"
        ".badge { background: #c62828; color: white; font-size: 7pt; font-weight: bold; border-radius: 24px; min-width: 36px; padding: 2px 6px; }"
        ".toast { background: #3a7ca5; color: white; font-size: 10pt; padding: 8px 34px; border-radius: 30px; margin: 6px; }"
        "scale slider { min-width: 60px; min-height: 60px; margin: -28px; } scale trough { min-height: 10px; margin: 28px; }"
        "switch { min-width: 150px; min-height: 76px; border-radius: 38px; } switch slider { min-width: 72px; min-height: 72px; border-radius: 36px; }"
        // The same light knobs in both, and a rail that can be seen on a card.
        "switch slider, scale slider { background: #f6f8f9; border: 1px solid #9fb0b9; box-shadow: none; }"
        "switch, scale trough { background: @rail; border: none; } switch:checked, scale highlight { background: #3a86c8; border: none; }"
        ".shade, .shade box { background: black; color: white; } .clock { font-size: 56pt; }"
        "button.over { background: #14191c; color: white; border-radius: 0; min-width: 130px; min-height: 130px; } button.over:active { background: #3a7ca5; }"
        "button.loud { font-size: 12pt; padding: 24px 50px; border-radius: 40px; } button.loud.on { background: #3a7ca5; color: white; }"
        ".in, .out { padding: 18px 22px; border-radius: 26px; background: @card; color: @ink; } .out { background: @mine; }";
    GError *e = nullptr;
    if (!gtk_css_provider_load_from_data(css, text.c_str(), -1, &e)) {
        g_warning("colours: %s", e->message);
        g_clear_error(&e);
    }
}

// A button of the bar at the bottom, with a place for a red number.
static GtkWidget *tab(const char *page, const char *name, const char *icon) {
    static GtkWidget *first;
    GtkWidget *b = gtk_radio_button_new_from_widget(GTK_RADIO_BUTTON(first)), *v = box(true, 0), *o = gtk_overlay_new(), *n = label("", .5, "badge");
    if (!first) first = b;
    gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(b), FALSE);
    gtk_container_add(GTK_CONTAINER(o), image(icon, 60));
    gtk_widget_set_halign(n, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(n, GTK_ALIGN_START);
    gtk_widget_set_margin_start(n, 80);
    gtk_widget_set_no_show_all(n, TRUE);
    gtk_overlay_add_overlay(GTK_OVERLAY(o), n);
    add(v, o);
    GtkWidget *l = gtk_label_new(name);
    add(v, l);
    gtk_container_add(GTK_CONTAINER(b), v);
    atk_object_set_name(gtk_widget_get_accessible(b), name);
    A.tabs[page] = b;
    A.badges[page] = n;
    g_signal_connect(b, "toggled", G_CALLBACK(+[](GtkToggleButton *b, gpointer page) {
        if (!gtk_toggle_button_get_active(b)) return;
        stop_hearing();
        gtk_widget_grab_focus(GTK_WIDGET(b));   // else the page gives it to its first field, and the keyboard opens
        gtk_stack_set_visible_child_name(GTK_STACK(A.pages), static_cast<const char *>(page));
    }), const_cast<char *>(page));
    // A touch on the page that is open already goes back to its beginning.
    on_click(b, [page = string(page)] {
        if (page == "settings") open_page("list");
        else looked();
    });
    return b;
}

static void build(GApplication *) {
    // One finger scrolls a list. pivuan-long-press makes a finger look like a mouse, and for a mouse GTK scrolls only with a wheel.
    gtk_set_debug_flags(gtk_get_debug_flags() | GTK_DEBUG_TOUCHSCREEN);
    A.looks_dark = setting("dark colours", "on") == "on";
    dress();
    read_light();

    A.window = gtk_application_window_new(A.app);
    gtk_window_set_title(GTK_WINDOW(A.window), "Phone");
    gtk_window_set_icon_name(GTK_WINDOW(A.window), "phone");
    gtk_window_set_default_size(GTK_WINDOW(A.window), 1040, 2000);
    gtk_window_maximize(GTK_WINDOW(A.window));
    // Closing only hides it: calls and texts still have to arrive.
    g_signal_connect(A.window, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), nullptr);
    g_signal_connect(A.window, "notify::is-active", G_CALLBACK(+[](GtkWindow *w, GParamSpec *, gpointer) {
        if (!gtk_window_is_active(w)) return;
        gtk_window_set_urgency_hint(w, FALSE);
        looked();
    }), nullptr);

    A.top = gtk_stack_new();
    A.pages = gtk_stack_new();
    A.signal = label("", .5, "small");
    A.note = label("", .5, "toast");
    A.bar = box(false, 6);
    gtk_style_context_add_class(gtk_widget_get_style_context(A.bar), "bar");
    gtk_box_set_homogeneous(GTK_BOX(A.bar), TRUE);
    for (GtkWidget *s : {A.top, A.pages}) gtk_stack_set_vhomogeneous(GTK_STACK(s), FALSE);
    // The pages. One more is one more line.
    static const struct { const char *id, *name, *icon; GtkWidget *(*make)(); } all[] = {
        {"phone", "Keypad", "input-dialpad-symbolic", phone_page},
        {"calls", "Calls", "document-open-recent-symbolic", calls_page},
        {"messages", "Texts", "mail-unread-symbolic", messages_page},
        {"contacts", "Contacts", "avatar-default-symbolic", contacts_page},
        {"settings", "Settings", "preferences-system-symbolic", settings_page},
    };
    for (auto &p : all) {
        gtk_stack_add_named(GTK_STACK(A.pages), p.make(), p.id);
        add(A.bar, tab(p.id, p.name, p.icon), true);
    }
    g_signal_connect(A.pages, "notify::visible-child", G_CALLBACK(+[](GObject *, GParamSpec *, gpointer) { looked(); }), nullptr);
    GtkWidget *v = box(true, 0), *inside = box(true), *o = gtk_overlay_new();
    gtk_container_set_border_width(GTK_CONTAINER(inside), 16);
    add(inside, A.signal);
    add(inside, A.pages, true);
    // What the program says comes over the top of the page, away from the buttons.
    gtk_container_add(GTK_CONTAINER(o), inside);
    gtk_widget_set_halign(A.note, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(A.note, GTK_ALIGN_START);
    gtk_widget_set_no_show_all(A.note, TRUE);
    gtk_overlay_add_overlay(GTK_OVERLAY(o), A.note);
    gtk_overlay_set_overlay_pass_through(GTK_OVERLAY(o), A.note, TRUE);
    add(v, o, true);
    add(v, A.bar);
    gtk_stack_add_named(GTK_STACK(A.top), v, "main");
    gtk_stack_add_named(GTK_STACK(A.top), call_page(), "call");
    gtk_container_add(GTK_CONTAINER(A.window), A.top);
    gtk_widget_show_all(A.top);

    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    A.icon = gtk_status_icon_new();
    gtk_status_icon_set_title(A.icon, "Phone");
    A.wifi_icon = gtk_status_icon_new();
    gtk_status_icon_set_title(A.wifi_icon, "Wi-Fi");
    gtk_status_icon_set_visible(A.wifi_icon, FALSE);
    G_GNUC_END_IGNORE_DEPRECATIONS
    g_signal_connect(A.wifi_icon, "size-changed", G_CALLBACK(+[](GtkStatusIcon *, gint size, gpointer) -> gboolean {
        A.wifi_size = size;
        draw_wifi();
        return TRUE;
    }), nullptr);
    g_signal_connect(A.wifi_icon, "activate", G_CALLBACK(+[](GtkStatusIcon *, gpointer) {
        show_window();
        if (!A.shown.empty()) return;
        go("settings");
        // After what the tab itself does: it opens the list.
        g_idle_add([](gpointer) -> gboolean { open_page("wifi"); return G_SOURCE_REMOVE; }, nullptr);
    }), nullptr);
    g_signal_connect(A.icon, "size-changed", G_CALLBACK(+[](GtkStatusIcon *, gint size, gpointer) -> gboolean {
        A.icon_size = size;
        draw_icon();
        return TRUE;
    }), nullptr);
    g_signal_connect(A.icon, "activate", G_CALLBACK(+[](GtkStatusIcon *, gpointer) { show_window(); }), nullptr);

    GdkWindow *root = gdk_get_default_root_window();
    gdk_window_set_events(root, GdkEventMask(gdk_window_get_events(root) | GDK_SUBSTRUCTURE_MASK | GDK_PROPERTY_CHANGE_MASK));
    gdk_window_add_filter(nullptr, [](GdkXEvent *x, GdkEvent *, gpointer) -> GdkFilterReturn {
        int t = static_cast<XEvent *>(x)->type;
        if (t == MapNotify || t == UnmapNotify || t == ConfigureNotify) fit_soon();
        if (t == PropertyNotify && static_cast<XEvent *>(x)->xproperty.atom == gdk_x11_get_xatom_by_name("_NET_ACTIVE_WINDOW")) who_gets_fingers();
        return GDK_FILTER_CONTINUE;
    }, nullptr);

    watch_keys();
    build_shade();
    build_volumes();
    draw_icon();
    show_recent();
    show_threads();
    show_people();
    g_dbus_connection_signal_subscribe(A.bus, MM, nullptr, nullptr, nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, on_signal, nullptr, nullptr);
    answer_wishes();
    programs_play_on();   // it may have ended during a call and started again
    poll(nullptr);
    g_timeout_add_seconds(5, poll, nullptr);
}

int main(int argc, char **argv) {
    // phone            show the window (of the one that runs already, if there is one)
    // phone --hidden   at login: only the icon in the tray, until something happens
    static bool hidden = argc > 1 && string(argv[1]) == "--hidden";
    if (hidden) argc = 1;
    A.app = gtk_application_new("org.oldphone.Phone", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(A.app, "startup", G_CALLBACK(+[](GApplication *app, gpointer) {
        GError *e = nullptr;
        A.bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &e);
        if (!A.bus || !open_data()) {
            g_printerr("phone: %s\n", e ? e->message : "cannot open its data");
            exit(1);
        }
        // Texts that were on their way when it stopped: nobody knows.
        sql("UPDATE texts SET state = 'perhaps not sent' WHERE state = 'sending'");
        build(app);
    }), nullptr);
    g_signal_connect(A.app, "activate", G_CALLBACK(+[](GApplication *, gpointer) {
        if (!hidden) show_window();
        hidden = false;
    }), nullptr);
    // Ended from outside: give the screen back first.
    for (int n : {SIGTERM, SIGINT, SIGHUP})
        g_unix_signal_add(n, [](gpointer) -> gboolean { g_application_quit(G_APPLICATION(A.app)); return G_SOURCE_CONTINUE; }, nullptr);
    int result = g_application_run(G_APPLICATION(A.app), argc, argv);
    stop_ring();
    if (A.dark) run_screen("on");
    return result;
}
