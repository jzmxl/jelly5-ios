/*
 * Jelly5 - Jellyfin for PS5; this file: Jelly5 for iPhone
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * nuvio_player.h and nuvio_subs.h on libmpv. The session around it - what is opened,
 * the track picks, a dropped connection, the end of an episode, the reports to the
 * server - follows Jelly5's src/nuvio_player.cpp (Nuvio PS5, Husam Osman). mpv draws
 * the picture and subtitles into a layer of its own under the app's.
 */
#include "nuvio_player.h"
#include "app/i18n.h"
#include "app/settings.h"
#include "evo_audio_out.h"
#include "evo_boot_trace.h"
#include "gfx/gfx.h"
#include "nuvio_bridge.h"
#include "nuvio_control.h"
#include "nuvio_input.h"
#include "nuvio_now_playing.h"
#include "nuvio_osd.h"
#include "nuvio_session.h"
#include "nuvio_subs.h"
#include "platform.h"
#include "platform/ime.h"
#include "touch.h"
#include "ui/player_ui.h"
#include "ui_image.h"

#include <mpv/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <clocale>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <strings.h>
#include <unistd.h>
#include <vector>

namespace {

double now_s()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

mpv_handle *s_mpv;
ui::PlayerUi s_osd;
std::atomic<bool> s_headless{false};
std::atomic<const std::atomic<bool> *> s_stop{nullptr};
std::mutex s_now_lock;
NuvioStatus s_now_status;
NuvioRequest s_now_request;
bool s_now_active = false;
unsigned s_now_track = 0;

/* ---- talking to mpv: never waiting for it ------------------------------------------ */

void set(const char *name, const std::string &v)
{
    if (!s_mpv)
        return;
    const char *p = v.c_str();
    mpv_set_property_async(s_mpv, 0, name, MPV_FORMAT_STRING, &p);
}
void setf(const char *name, double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4f", v);
    set(name, b);
}
void command(std::vector<std::string> a)
{
    std::vector<const char *> p;
    for (const std::string &s : a)
        p.push_back(s.c_str());
    p.push_back(nullptr);
    if (s_mpv)
        mpv_command_async(s_mpv, 0, p.data());
}
std::string get(const char *name)   /* waits: the info panel only */
{
    char *v = s_mpv ? mpv_get_property_string(s_mpv, name) : nullptr;
    const std::string s = v ? v : "";
    mpv_free(v);
    return s;
}

struct Track {
    int id = 0, stream = -1, channels = 0, rate = 0, w = 0, h = 0;
    std::string type, lang, title, codec, profile, url;
    bool external = false, def = false, forced = false, hearing = false, selected = false, picture = false;
    double fps = 0;
};

/* What mpv last said. */
struct Said {
    double pos = 0, dur = 0, cache = 0, aspect = 0;
    bool pause = false, stalled = false, eof = false, loaded = false, shown = false, ended = false, error = false;
    std::string error_text, gamma, primaries;
    std::vector<Track> tracks;
    bool tracks_new = false;
} s_said;

const mpv_node *key(const mpv_node &n, const char *k)
{
    if (n.format == MPV_FORMAT_NODE_MAP)
        for (int i = 0; i < n.u.list->num; i++)
            if (!std::strcmp(n.u.list->keys[i], k))
                return &n.u.list->values[i];
    return nullptr;
}
std::string node_s(const mpv_node &n, const char *k)
{
    const mpv_node *v = key(n, k);
    return v && v->format == MPV_FORMAT_STRING ? v->u.string : "";
}
int node_i(const mpv_node &n, const char *k, int f = 0)
{
    const mpv_node *v = key(n, k);
    return v && v->format == MPV_FORMAT_INT64 ? (int)v->u.int64 : f;
}
bool node_b(const mpv_node &n, const char *k)
{
    const mpv_node *v = key(n, k);
    return v && v->format == MPV_FORMAT_FLAG && v->u.flag;
}

void read_tracks(const mpv_node &list)
{
    std::vector<Track> v;
    for (int i = 0; list.format == MPV_FORMAT_NODE_ARRAY && i < list.u.list->num; i++) {
        const mpv_node &n = list.u.list->values[i];
        Track t;
        t.type = node_s(n, "type"), t.lang = node_s(n, "lang"), t.title = node_s(n, "title");
        t.codec = node_s(n, "codec"), t.profile = node_s(n, "codec-profile"), t.url = node_s(n, "external-filename");
        t.id = node_i(n, "id"), t.stream = node_i(n, "ff-index", -1), t.channels = node_i(n, "demux-channel-count");
        t.rate = node_i(n, "demux-samplerate"), t.w = node_i(n, "demux-w"), t.h = node_i(n, "demux-h");
        t.external = node_b(n, "external"), t.def = node_b(n, "default"), t.forced = node_b(n, "forced");
        t.hearing = node_b(n, "hearing-impaired"), t.selected = node_b(n, "selected");
        t.picture = node_b(n, "image") || node_b(n, "albumart");
        if (const mpv_node *f = key(n, "demux-fps"); f && f->format == MPV_FORMAT_DOUBLE)
            t.fps = f->u.double_;
        v.push_back(t);
    }
    s_said.tracks = std::move(v);
    s_said.tracks_new = true;
}

void pump()
{
    for (;;) {
        const mpv_event *e = s_mpv ? mpv_wait_event(s_mpv, 0) : nullptr;
        if (!e || e->event_id == MPV_EVENT_NONE)
            return;
        switch (e->event_id) {
        case MPV_EVENT_FILE_LOADED: s_said.loaded = true; break;
        case MPV_EVENT_PLAYBACK_RESTART: s_said.shown = true; break;
        case MPV_EVENT_LOG_MESSAGE: {
            const auto *m = (const mpv_event_log_message *)e->data;
            evo_boot_log("mpv[%s] %.*s", m->prefix, (int)std::strcspn(m->text, "\n"), m->text);
            break;
        }
        case MPV_EVENT_END_FILE: {
            const auto *f = (const mpv_event_end_file *)e->data;
            if (f->reason == MPV_END_FILE_REASON_ERROR) {
                s_said.error = true;
                s_said.error_text = mpv_error_string(f->error);
            } else if (f->reason == MPV_END_FILE_REASON_EOF) {
                s_said.ended = true;
            }
            break;
        }
        case MPV_EVENT_PROPERTY_CHANGE: {
            const auto *p = (const mpv_event_property *)e->data;
            const std::string n = p->name;
            if (p->format == MPV_FORMAT_DOUBLE) {
                const double v = *(double *)p->data;
                if (n == "time-pos") s_said.pos = v;
                else if (n == "duration") s_said.dur = v;
                else if (n == "demuxer-cache-time") s_said.cache = v;
            } else if (p->format == MPV_FORMAT_FLAG) {
                const bool v = *(int *)p->data != 0;
                if (n == "pause") s_said.pause = v;
                else if (n == "paused-for-cache") s_said.stalled = v;
                else if (n == "eof-reached") s_said.eof = v;
            } else if (p->format == MPV_FORMAT_NODE) {
                const mpv_node &node = *(mpv_node *)p->data;
                if (n == "track-list")
                    read_tracks(node);
                else {
                    s_said.gamma = node_s(node, "gamma"), s_said.primaries = node_s(node, "primaries");
                    if (const mpv_node *v = key(node, "aspect"); v && v->format == MPV_FORMAT_DOUBLE && s_said.aspect <= 0)
                        s_said.aspect = v->u.double_;
                }
            }
            break;
        }
        default: break;
        }
    }
}

const Track *selected(const char *type)
{
    for (const Track &t : s_said.tracks)
        if (t.type == type && t.selected)
            return &t;
    return nullptr;
}

/* ---- names -------------------------------------------------------------------------- */

std::string codec_name(const std::string &c, const std::string &profile = std::string())
{
    static const std::pair<const char *, const char *> k[] = {
        {"hevc", "HEVC"}, {"h264", "H.264"}, {"av1", "AV1"}, {"vp9", "VP9"}, {"vp8", "VP8"}, {"mpeg2video", "MPEG-2"},
        {"mpeg4", "MPEG-4"}, {"vc1", "VC-1"}, {"truehd", "TrueHD"}, {"mlp", "MLP"}, {"eac3", "Dolby Digital+"},
        {"ac3", "Dolby Digital"}, {"aac", "AAC"}, {"flac", "FLAC"}, {"opus", "Opus"}, {"vorbis", "Vorbis"},
        {"mp3", "MP3"}, {"alac", "ALAC"}};
    if (c == "dts")
        return profile.find("MA") != std::string::npos ? "DTS-HD MA" : "DTS";
    if (c == "eac3" && profile.find("Atmos") != std::string::npos)
        return "Dolby Digital+ Atmos";
    if (c.compare(0, 4, "pcm_") == 0)
        return "PCM";
    for (const auto &e : k)
        if (c == e.first)
            return e.second;
    return c;
}
std::string channel_name(int ch)
{
    switch (ch) {
    case 1: return "Mono";
    case 2: return "Stereo";
    case 3: return "2.1";
    case 6: return "5.1";
    case 7: return "6.1";
    case 8: return "7.1";
    default: return ch > 0 ? std::to_string(ch) + " ch" : std::string();
    }
}
int audio_rank(const Track &t)
{
    int r = 20;
    if (t.codec == "truehd") r = 90;
    else if (t.codec == "dts") r = t.profile.find("MA") != std::string::npos ? 88 : 60;
    else if (t.codec.compare(0, 4, "pcm_") == 0) r = 86;
    else if (t.codec == "flac" || t.codec == "alac") r = 85;
    else if (t.codec == "eac3") r = 55;
    else if (t.codec == "ac3") r = 45;
    else if (t.codec == "opus") r = 40;
    else if (t.codec == "aac") r = 35;
    return r * 10 + std::min(8, t.channels);
}

/* ---- subtitles (nuvio_subs.h) --------------------------------------------------------- */

struct Sub { nuvio_sub_track t{}; std::string url, headers; int mpv = 0; };
std::mutex s_subs_lock;
std::vector<Sub> s_subs;
int s_sub_on = -1, s_sub_delay = 0;
nuvio_sub_style s_style = {100, 0xffffff, 0, 1, 0.0f, 0.0f};
float s_lift = -1;
bool s_tall = false;

void apply_style()
{
    char b[16];
    setf("sub-font-size", (s_tall ? 16.5 : 44.0) * s_style.size_pct / 100.0);   /* of 720 lines: the screen's height */
    std::snprintf(b, sizeof b, "#%06X", s_style.color & 0xffffff);
    set("sub-color", b);
    set("sub-bold", s_style.bold ? "yes" : "no");
    set("sub-border-size", s_style.outline ? (s_tall ? "1" : "2.4") : "0");
    set("sub-shadow-offset", s_style.outline ? (s_tall ? "0.4" : "1") : "0");
    std::snprintf(b, sizeof b, "#%02X000000", (unsigned)std::lround(255 * std::max(0.f, std::min(1.f, s_style.background))));
    set("sub-back-color", b);
    s_lift = -1;
}

/* The file's own tracks join after the external ones. */
void subs_from_file()
{
    std::lock_guard<std::mutex> g(s_subs_lock);
    for (const Track &t : s_said.tracks) {
        if (t.type != "sub")
            continue;
        if (t.external) {
            for (Sub &s : s_subs)
                if (s.t.external && s.url == t.url)
                    s.mpv = t.id;
            continue;
        }
        bool have = false;
        for (const Sub &s : s_subs)
            have = have || (!s.t.external && s.mpv == t.id);
        if (have)
            continue;
        Sub s;
        std::snprintf(s.t.lang, sizeof s.t.lang, "%s", t.lang.c_str());
        std::snprintf(s.t.title, sizeof s.t.title, "%s", t.title.c_str());
        std::snprintf(s.t.codec, sizeof s.t.codec, "%s", t.codec.c_str());
        s.t.bitmap = t.codec.find("pgs") != std::string::npos || t.codec.find("dvd") != std::string::npos ||
                     t.codec.find("dvb") != std::string::npos;
        s.t.forced = t.forced, s.t.is_default = t.def, s.t.hearing_impaired = t.hearing;
        s.t.state = 1, s.t.stream = t.stream;
        s.mpv = t.id;
        s_subs.push_back(s);
    }
}
} // namespace

extern "C" {
int nuvio_subs_init(void) { return 0; }
int nuvio_subs_add_external(const char *url, const char *lang, const char *label, const char *headers)
{
    std::lock_guard<std::mutex> g(s_subs_lock);
    Sub s;
    s.url = url ? url : "", s.headers = headers ? headers : "";
    std::snprintf(s.t.lang, sizeof s.t.lang, "%s", lang ? lang : "");
    std::snprintf(s.t.title, sizeof s.t.title, "%s", label ? label : "");
    std::snprintf(s.t.codec, sizeof s.t.codec, "srt");
    s.t.external = 1, s.t.state = 1, s.t.stream = -1;   /* fetched when it is chosen */
    s_subs.push_back(s);
    return (int)s_subs.size() - 1;
}
void nuvio_subs_close(void)
{
    std::lock_guard<std::mutex> g(s_subs_lock);
    s_subs.clear();
    s_sub_on = -1;
}
int nuvio_subs_count(void) { std::lock_guard<std::mutex> g(s_subs_lock); return (int)s_subs.size(); }
int nuvio_subs_track(int i, nuvio_sub_track *out)
{
    std::lock_guard<std::mutex> g(s_subs_lock);
    if (i < 0 || i >= (int)s_subs.size())
        return -1;
    *out = s_subs[i].t;
    return 0;
}
int nuvio_subs_selected(void) { return s_sub_on; }
void nuvio_subs_select(int id)
{
    std::lock_guard<std::mutex> g(s_subs_lock);
    if (id < 0 || id >= (int)s_subs.size()) {
        s_sub_on = -1;
        set("sid", "no");
        return;
    }
    s_sub_on = id;
    const Sub &s = s_subs[id];
    if (s.mpv > 0)
        set("sid", std::to_string(s.mpv));
    else
        command({"sub-add", s.url, "select", s.t.title, s.t.lang});
}
void nuvio_subs_set_delay_ms(int ms) { s_sub_delay = ms; setf("sub-delay", ms / 1000.0); }
int nuvio_subs_delay_ms(void) { return s_sub_delay; }
void nuvio_subs_set_style(const nuvio_sub_style *s) { s_style = *s; apply_style(); }
void nuvio_subs_get_style(nuvio_sub_style *s) { *s = s_style; }

/* ---- sound --------------------------------------------------------------------------- */
static std::atomic<float> s_speed{1.f};
void evo_audio_set_gain(float g) { setf("volume", 100.0 * std::cbrt((double)g)); }   /* mpv's volume is cubic */
void evo_audio_set_night(int on)
{   /* quiet speech up, loud effects down */
    set("af", on ? "lavfi=[acompressor=threshold=0.063:ratio=5:attack=15:release=250:makeup=3]" : "");
}
void evo_audio_set_speed(float s) { s_speed = s; setf("speed", s); }
float evo_audio_speed(void) { return s_speed; }
}

namespace {
/* ---- one playback -------------------------------------------------------------------- */

struct Session {
    NuvioRequest req;
    NuvioResult res;
    bool opened = false, started = false, failed = false, done = false;
    std::string error;
    bool user_picked_subs = false, keep_subs_pending = false;
    std::string resub_url;        /* the subtitle that was on, found again after a reopen */
    int resub_stream = -1;
    double open_started = 0;
    int keep_audio = -1;
    int drop_retries = 0;
    double retry_at = 0, drop_pos = 0;
    double seek_at = -1e9, seek_to = 0;
    NuvioStatus st;
    std::vector<int> audio_ids;   /* status.audio -> mpv's id */
};

/* The viewer's language, else the file's default language: its best track. 0: mpv's own pick. */
int pick_audio(const Session &s)
{
    const Track *def = nullptr;
    for (const Track &t : s_said.tracks)
        if (t.type == "audio" && (!def || t.def))
            if (!def || !def->def)
                def = &t;
    if (!def)
        return 0;
    for (const Track &t : s_said.tracks)
        if (t.type == "audio" && s.keep_audio >= 0 && t.stream == s.keep_audio)
            return t.id;
    auto best_in = [&](const std::string &lang) {
        int best = 0, rank = -1;
        for (const Track &t : s_said.tracks) {
            if (t.type != "audio" || strcasestr(t.title.c_str(), "commentary") || strcasestr(t.title.c_str(), "description"))
                continue;
            if (nuvio_language_key(t.lang) != lang)
                continue;
            const int r = audio_rank(t) + (t.def ? 1 : 0);
            if (r > rank)
                rank = r, best = t.id;
        }
        return best;
    };
    for (const std::string &l : s.req.prefs.audio_langs)
        if (const int id = best_in(nuvio_language_key(l)))
            return id;
    if (const int id = best_in(nuvio_language_key(def->lang)))
        return id;
    return def->id;
}

std::string quality_line()
{
    const char *dot = "  \xC2\xB7  ";
    std::string q;
    if (const Track *v = selected("video"); v && !v->picture) {
        if (v->w >= 3200 || v->h >= 2000) q = "4K";
        else if (v->w >= 2400 || v->h >= 1400) q = "1440p";
        else if (v->w >= 1800 || v->h >= 1000) q = "1080p";
        else if (v->w >= 1200 || v->h >= 700) q = "720p";
        else if (v->h > 0) q = std::to_string(v->h) + "p";
        if (s_said.gamma == "pq") q += std::string(q.empty() ? "" : dot) + "HDR10";
        else if (s_said.gamma == "hlg") q += std::string(q.empty() ? "" : dot) + "HLG";
        q += std::string(q.empty() ? "" : dot) + codec_name(v->codec, v->profile);
    }
    if (const Track *a = selected("audio")) {
        q += std::string(q.empty() ? "" : dot) + codec_name(a->codec, a->profile);
        const std::string ch = channel_name(a->channels);
        if (!ch.empty())
            q += " " + ch;
    }
    return q;
}

std::vector<std::pair<std::string, std::string>> playback_stats(const Session &s)
{
    std::vector<std::pair<std::string, std::string>> v;
    char b[256];
    v.push_back({std::string("#") + T("Strøm"), ""});
    v.push_back({T("Beholder"), get("file-format")});
    std::snprintf(b, sizeof b, T("%.0f s fremover"), std::max(0.0, s.st.buffered - s.st.position));
    v.push_back({T("Buffer"), b});
    if (const Track *t = selected("video"); t && !t->picture) {
        v.push_back({std::string("#") + T("Video"), ""});
        std::snprintf(b, sizeof b, "%s  \xC2\xB7  %d\xC3\x97%d  \xC2\xB7  %.3g fps", codec_name(t->codec).c_str(), t->w, t->h, t->fps);
        v.push_back({T("Video"), b});
        v.push_back({T("Fargeområde"), (s_said.gamma == "pq" ? "HDR10" : s_said.gamma == "hlg" ? "HLG" : "SDR") +
                                           std::string("  \xC2\xB7  ") + s_said.primaries});
        const std::string hw = get("hwdec-current");
        v.push_back({T("Dekoder"), hw.empty() || hw == "no" ? std::string(T("Programvare (FFmpeg)")) : "VideoToolbox"});
        v.push_back({"Dropped", get("frame-drop-count")});
    }
    if (const Track *t = selected("audio")) {
        v.push_back({std::string("#") + T("Lyd"), ""});
        std::snprintf(b, sizeof b, "%s %s  \xC2\xB7  %d kHz", codec_name(t->codec, t->profile).c_str(),
                      channel_name(t->channels).c_str(), t->rate / 1000);
        v.push_back({T("Lyd"), b});
    }
    return v;
}

void refresh_audio(Session &s)
{
    s.st.audio.clear();
    s.audio_ids.clear();
    s.st.audio_active = -1;
    for (const Track &t : s_said.tracks) {
        if (t.type != "audio")
            continue;
        NuvioAudioTrack a;
        a.stream = t.stream;
        a.lang = t.lang == "und" ? "" : t.lang;
        a.title = t.title;
        a.codec = codec_name(t.codec, t.profile);
        a.channels = channel_name(t.channels);
        a.is_default = t.def;
        if (t.selected)
            s.st.audio_active = (int)s.st.audio.size();
        s.st.audio.push_back(a);
        s.audio_ids.push_back(t.id);
    }
}

void report_progress(const Session &s)
{
    const int audio = s.st.audio_active >= 0 && s.st.audio_active < (int)s.st.audio.size()
                          ? s.st.audio[s.st.audio_active].stream
                          : -1;
    /* Asking "Ser du fortsatt på?" at an episode's end: the server sees a pause. */
    const bool paused = s.st.paused || s_osd.post_play_active();
    nuvio_control_report(s.req.id.c_str(), s.st.position, s.st.duration, paused ? 1 : 0, audio,
                         nuvio_subs_selected());
}

void auto_select_subtitles(Session &s)
{
    if (s.user_picked_subs || nuvio_subs_selected() >= 0)
        return;
    const NuvioPrefs &p = s.req.prefs;
    const int n = nuvio_subs_count();
    /* Jelly5: the subtitle the viewer chose earlier in this series (or off) is their
     * choice here too. A file still loading is waited for; one that failed, or a
     * track that is not there, leaves it to the rules below. */
    if (s.keep_subs_pending) {
        if (p.keep_subtitle == 1) {
            s.keep_subs_pending = false;
            s.user_picked_subs = true;
            return;
        }
        int found = -1, external = 0;
        nuvio_sub_track t{};
        for (int i = 0; i < n && found < 0; i++) {
            if (nuvio_subs_track(i, &t) != 0)
                continue;
            if (p.keep_subtitle == 2 && t.external && external++ == p.keep_subtitle_at)
                found = i;
            else if (p.keep_subtitle == 3 && !t.external && t.stream == p.keep_subtitle_at)
                found = i;
        }
        if (found >= 0 && t.state == 0)
            return;   /* still loading: nothing else meanwhile */
        s.keep_subs_pending = false;
        if (found >= 0 && t.state == 1) {
            s.user_picked_subs = true;
            nuvio_subs_select(found);
            s_osd.note_subtitle_choice();
            return;
        }
    }
    auto find = [&](const std::string &lang, bool forced_only) {
        const std::string key = nuvio_language_key(lang);
        int best = -1, best_score = -1;
        for (int i = 0; i < n; i++) {
            nuvio_sub_track t;
            if (nuvio_subs_track(i, &t) != 0 || t.state != 1)
                continue;
            if (nuvio_language_key(t.lang) != key || forced_only != (t.forced != 0))
                continue;
            const int score = (t.external ? 0 : 20) + (t.hearing_impaired ? 0 : 5) +
                              (t.is_default ? 2 : 0) + (t.bitmap ? 0 : 1);
            if (score > best_score) {
                best_score = score;
                best = i;
            }
        }
        return best;
    };
    int pick = -1;
    if (p.subtitles_enabled) {
        for (const std::string &l : p.subtitle_langs)
            if ((pick = find(l, false)) >= 0)
                break;
    } else if (p.forced_only_when_off && s.st.audio_active >= 0) {
        pick = find(s.st.audio[s.st.audio_active].lang, true);
    }
    /* Jelly5: nothing by the rule - the server's own pick by its user's settings, once
     * every subtitle file is in (one still loading may be the language asked for). */
    if (pick < 0 && p.server_subtitle != 0) {
        int external = 0, found = -1;
        bool loading = false;
        for (int i = 0; i < n; i++) {
            nuvio_sub_track t{};
            if (nuvio_subs_track(i, &t) != 0)
                continue;
            loading = loading || (t.external && t.state == 0);
            if (p.server_subtitle == 2 && t.external && external++ == p.server_subtitle_at && t.state == 1)
                found = i;
            else if (p.server_subtitle == 3 && !t.external && t.stream == p.server_subtitle_at && t.state == 1)
                found = i;
        }
        if (!loading)
            pick = found;
    }
    if (pick >= 0) {
        nuvio_subs_select(pick);
        s_osd.note_subtitle_choice();
    }
}

void add_request_subtitles(const NuvioRequest &req, const std::string &source_id)
{
    for (const NuvioSubtitleRef &r : req.subtitles)
        if (r.source.empty() || r.source == source_id)
            nuvio_subs_add_external(r.url.c_str(), r.lang.c_str(), r.label.c_str(), r.headers.c_str());
}

std::string playing_source(const NuvioRequest &req)
{
    return req.source_index >= 0 && req.source_index < (int)req.sources.size() ? req.sources[req.source_index].id
                                                                                : std::string();
}

/* The request's url (its source now) from `at` seconds. */
void open_at(Session &s, double at, bool reopen)
{
    if (reopen) {
        const int sel = nuvio_subs_selected();
        s.resub_url.clear();
        s.resub_stream = -1;
        {
            std::lock_guard<std::mutex> g(s_subs_lock);
            if (sel >= 0 && sel < (int)s_subs.size()) {
                s.resub_url = s_subs[sel].t.external ? s_subs[sel].url : "";
                s.resub_stream = s_subs[sel].t.external ? -1 : s_subs[sel].t.stream;
            }
        }
        nuvio_subs_close();
        add_request_subtitles(s.req, playing_source(s.req));
    }
    s.req.start_position = at;
    s.opened = s.started = s.failed = false;
    s.error.clear();
    s_said = Said();
    s.open_started = now_s();
    s_osd.begin(&s.req, s.open_started, reopen);
    std::string headers;   /* "A: b\r\n" lines -> mpv's comma list */
    for (size_t i = 0; i < s.req.headers.size();) {
        const size_t e = s.req.headers.find("\r\n", i);
        std::string h = s.req.headers.substr(i, e == std::string::npos ? e : e - i);
        for (size_t k = 0; (k = h.find(',', k)) != std::string::npos; k += 2)
            h.insert(k, "\\");
        if (!h.empty())
            headers += (headers.empty() ? "" : ",") + h;
        i = e == std::string::npos ? s.req.headers.size() : e + 2;
    }
    set("http-header-fields", headers);
    if (!s.req.user_agent.empty())
        set("user-agent", s.req.user_agent);
    set("start", at > 0.5 && !s.req.live ? std::to_string(at) : "none");
    set("vid", s_headless || s.req.item_type == "audio" ? "no" : "auto");
    set("aid", "auto");
    set("sid", "no");
    set("pause", "no");
    command({"loadfile", s.req.url, "replace"});
    evo_bt("player: open at %.1f s", at);
}

void open_source(Session &s, int index, double at)
{
    const NuvioSource src = s.req.sources[index];
    s.req.url = src.url, s.req.headers = src.headers, s.req.user_agent = src.user_agent;
    s.req.source_index = index;
    s.req.stream_title = src.title, s.req.stream_description = src.description, s.req.stream_addon = src.addon;
    s.user_picked_subs = s.keep_subs_pending = false;
    s.keep_audio = -1;
    s.res.audio_picked = false;
    open_at(s, at, true);
    s.resub_stream = -1;   /* another file: its streams are other tracks */
    s.res.subtitle_picked = s.res.subtitle_picked && !s.resub_url.empty();
}

/* The stream broke off well before the end: again from where it stopped, waiting a
 * little longer each time; after six tries, say so. */
void connection_dropped(Session &s, double now, bool keep_pos = false)
{
    if (s.drop_retries >= 6) {
        s.failed = true;
        s.error = s.req.str("connection_gone", "The connection to the server was lost.");
        return;
    }
    s.drop_retries++;
    if (!keep_pos)
        s.drop_pos = s.req.live ? 0.0 : std::max(0.0, s.st.position - 2.0);
    s.retry_at = now + std::min(10.0, 1.5 * s.drop_retries);
    evo_bt("player: broke off at %.1f s - retry %d", s.drop_pos, s.drop_retries);
    s.opened = false;
    s_osd.toast(s.req.str("connection_lost", "Lost the connection - trying again\xE2\x80\xA6"), now);
}

void apply(Session &s, const OsdCommand &c)
{
    switch (c.cmd) {
    case OsdCmd::TogglePause:
        s_said.pause = !s_said.pause;
        set("pause", s_said.pause ? "yes" : "no");
        break;
    case OsdCmd::SeekTo:
        if (!s.req.live) {
            s.seek_to = std::max(0.0, c.value);
            s.seek_at = now_s();
            s_said.pos = s.seek_to, s_said.eof = false;
            char b[32];
            std::snprintf(b, sizeof b, "%.3f", s.seek_to);
            command({"seek", b, "absolute+exact"});
        }
        break;
    case OsdCmd::Stop:
        s.done = true;
        if (s.res.state.empty())
            s.res.state = s.failed ? "error" : "stopped";
        break;
    case OsdCmd::PlayNext:
        s.done = true;
        if (s.res.state != "ended")   /* a skip is not an end: repeat-one replays an ended track only */
            s.res.state = "stopped";
        s.res.action = "next";
        s.res.season = s.req.next.season;
        s.res.episode = s.req.next.episode;
        s.res.video_id = s.req.next.video_id;
        break;
    case OsdCmd::PlayEpisode:
        s.done = true;
        s.res.state = "stopped";
        s.res.action = "episode";
        s.res.season = c.season;
        s.res.episode = c.episode;
        s.res.video_id = c.video_id;
        break;
    case OsdCmd::SelectAudio:
        if (c.index >= 0 && c.index < (int)s.audio_ids.size()) {
            s.res.audio_picked = true;
            s.keep_audio = -1;
            set("aid", std::to_string(s.audio_ids[c.index]));
        }
        break;
    case OsdCmd::SelectSubtitle:
        s.user_picked_subs = true;
        s.keep_subs_pending = false;
        s.res.subtitle_picked = true;
        nuvio_subs_select(c.index);
        break;
    case OsdCmd::SubtitleDelay: nuvio_subs_set_delay_ms((int)c.value); break;
    case OsdCmd::SubtitleStyle: break;
    case OsdCmd::SubtitleAutoSync: break;
    case OsdCmd::SetViewMode:
        s.st.view_mode = c.index;
        set("keepaspect", c.index == 2 ? "no" : "yes");
        set("panscan", c.index == 1 ? "1" : "0");
        break;
    case OsdCmd::SwitchSource:
        if (c.index >= 0 && c.index < (int)s.req.sources.size()) {
            open_source(s, c.index, s.started ? s_said.pos : s.req.start_position);
            nuvio_bridge_source(c.index);
        }
        break;
    }
}
} // namespace

/* ---- public --------------------------------------------------------------------------- */

extern "C" void nuvio_player_set_headless(int headless) { s_headless = headless != 0; }
void nuvio_player_set_stop(const std::atomic<bool> *stop) { s_stop = stop; }
bool nuvio_player_stop_requested(void)
{
    const std::atomic<bool> *stop = s_stop;
    return stop && *stop;
}
static std::atomic<bool> s_resized{false};
extern "C" void port_video_resized(void) { s_resized = true; }
extern "C" void nuvio_player_leave(void) { port_player_active(0, 0); }

bool nuvio_player_now_playing(NuvioStatus *st, NuvioRequest *req, unsigned *track)
{
    std::lock_guard<std::mutex> g(s_now_lock);
    if (!s_now_active)
        return false;
    if (st) *st = s_now_status;
    if (req) *req = s_now_request;
    if (track) *track = s_now_track;
    return true;
}

extern "C" void nuvio_player_init(int)
{
    std::setlocale(LC_NUMERIC, "C");   /* libmpv asks for it */
    s_mpv = mpv_create();
    if (!s_mpv)
        return;
    auto o = [](const char *k, const char *v) {
        if (const int rc = mpv_set_option_string(s_mpv, k, v); rc < 0)
            evo_boot_log("mpv option %s=%s: %s", k, v, mpv_error_string(rc));
    };
    void *layer = port_video_layer();
    if (layer) {
        int64_t wid = (int64_t)(intptr_t)layer;
        mpv_set_option(s_mpv, "wid", MPV_FORMAT_INT64, &wid);
        o("vo", "gpu-next");
        o("gpu-api", "vulkan");
        o("gpu-context", "moltenvk");
        o("hwdec", "videotoolbox");
        o("target-colorspace-hint", "yes");   /* HDR goes to the screen as HDR */
        o("ao", "avfoundation,audiounit");
    } else {
        o("vo", "null");
        o("ao", "null");
    }
    o("config", "no");
    o("idle", "yes");
    o("keep-open", "yes");
    o("terminal", "no");
    o("osd-level", "0");
    o("input-default-bindings", "no");
    o("input-vo-keyboard", "no");
    o("sub-auto", "no");
    o("audio-file-auto", "no");
    o("cover-art-auto", "no");
    o("audio-display", "no");
    o("cache", "yes");
    o("demuxer-max-bytes", "200MiB");
    o("demuxer-max-back-bytes", "40MiB");
    o("network-timeout", "15");
    o("audio-pitch-correction", "yes");
    o("sub-font-provider", layer ? "auto" : "none");   /* the phone's fonts for what Inter lacks */
    o("sub-fonts-dir", (std::string(port_assets_dir()) + "/fonts").c_str());
    o("sub-font", "Inter");
    o("sub-use-margins", "yes");
    if (const int rc = mpv_initialize(s_mpv); rc < 0) {
        evo_boot_log("mpv: %s", mpv_error_string(rc));
        mpv_terminate_destroy(s_mpv);
        s_mpv = nullptr;
        return;
    }
    mpv_request_log_messages(s_mpv, "error");
    for (const char *p : {"time-pos", "duration", "demuxer-cache-time"})
        mpv_observe_property(s_mpv, 0, p, MPV_FORMAT_DOUBLE);
    for (const char *p : {"pause", "paused-for-cache", "eof-reached"})
        mpv_observe_property(s_mpv, 0, p, MPV_FORMAT_FLAG);
    mpv_observe_property(s_mpv, 0, "track-list", MPV_FORMAT_NODE);
    mpv_observe_property(s_mpv, 0, "video-params", MPV_FORMAT_NODE);
}

extern "C" void nuvio_player_run(const char *json)
{
    const std::atomic<bool> *const stop = s_stop;
    if (stop && *stop)
        return;
    Session s;
    if (!nuvio_request_parse(json, s.req))
        return;
    s.keep_audio = s.req.source_index == 0 ? s.req.prefs.keep_audio_stream : -1;
    s.keep_subs_pending = s.req.source_index == 0 && s.req.prefs.keep_subtitle != 0;
    const bool headless = s_headless;
    const bool music = s.req.item_type == "audio";

    if (!headless) {
        nuvio_input_open(0);
        port_player_active(1, music ? 0 : 1);
    }
    nuvio_subs_close();
    nuvio_subs_set_style(&s.req.prefs.style);
    nuvio_subs_set_delay_ms(0);
    add_request_subtitles(s.req, playing_source(s.req));
    setf("audio-delay", settings::get().local.audio_delay_ms / 1000.0);
    set("demuxer-readahead-secs", std::to_string(std::max(10, settings::get().local.buffer_s)));
    set("keepaspect", "yes");
    set("panscan", "0");
    set("video-aspect-override", "no");
    if (headless) {
        std::lock_guard<std::mutex> g(s_now_lock);
        s_now_request = s.req;
        s_now_status = s.st;
        s_now_active = true;
        s_now_track++;
    }
    open_at(s, s.req.start_position, false);
    if (s_mpv == nullptr) {
        s.failed = true;
        s.error = "libmpv";
    }

    double last_report = 0, last_auto = 0, last_pos_change = 0, last_pos = 0, stats_at = 0, told_at = 0;
    bool away = false;
    std::vector<OsdCommand> cmds;
    touch::clear();

    while (!s.done) {
        const double now = now_s();
        s.st.now = now;
        cmds.clear();
        pump();

        /* In the background a film rests, and nothing is drawn; music plays on. */
        if (!headless && !music && !port_is_active()) {
            if (!away) {
                away = true;
                set("pause", "yes");
                set("vid", "no");
                if (s.started)
                    report_progress(s);
            }
            usleep(50000);
            continue;
        }
        if (away) {   /* back: the picture again, waiting for the viewer */
            away = false;
            set("vid", "auto");
            s_said.pause = true;
            s_osd.back(now);
            port_redraw();
        }

        if (s_said.tracks_new) {
            s_said.tracks_new = false;
            subs_from_file();
            refresh_audio(s);
            s.st.quality_line = quality_line();
        }
        if (!s.opened && s_said.loaded && s.retry_at == 0) {
            s.opened = true;
            if (const int id = pick_audio(s))
                set("aid", std::to_string(id));
            if (!s.resub_url.empty() || s.resub_stream >= 0) {
                const int n = nuvio_subs_count();
                for (int i = 0; i < n; i++) {
                    bool same;
                    {
                        std::lock_guard<std::mutex> g(s_subs_lock);
                        const Sub &x = s_subs[i];
                        same = x.t.external ? x.url == s.resub_url : s.resub_stream >= 0 && x.t.stream == s.resub_stream;
                    }
                    if (same) {
                        nuvio_subs_select(i);
                        break;
                    }
                }
                s.resub_url.clear(), s.resub_stream = -1;
            }
            auto_select_subtitles(s);
        }
        if (s_said.error && s.retry_at == 0 && !s.failed) {
            s_said.error = false;
            if (s.started || s.drop_retries > 0) {
                connection_dropped(s, now, !s.started);
            } else {
                evo_boot_log("player: open failed: %s", s_said.error_text.c_str());
                s.failed = true;
                s.error = s.req.str("open_failed", "This stream could not be opened. The link may have expired, or the "
                                                   "source is unavailable.");
            }
        }
        if (s.retry_at > 0 && now >= s.retry_at) {
            s.retry_at = 0;
            open_at(s, s.drop_pos, true);
        }

        nuvio_input_state in;
        if (headless) {
            std::memset(&in, 0, sizeof in);
        } else {
            gfx::sync_size();
            nuvio_input_poll(&in);
        }
        if (stop && *stop) {
            s.done = true;
            s.res.state = "stopped";
            break;
        }

        const bool ready = s.opened && !s.failed;
        if (ready) {
            if (!s.started && s_said.shown) {
                s.started = true;
                evo_bt("player: started after %.2f s", now - s.open_started);
            }
            s.st.paused = s_said.pause;
            s.st.position = now - s.seek_at < 0.6 ? s.seek_to : s_said.pos;   /* no jump back while it seeks */
            s.st.duration = s.req.live ? 0 : s_said.dur;
            s.st.buffered = std::max(s.st.position, s_said.cache);
            s.st.buffering = s.started && !s.st.paused && s_said.stalled;
            if (std::fabs(s.st.position - last_pos) > 0.05)
                last_pos = s.st.position, last_pos_change = now;
            if (s_osd.stats_shown() && now - stats_at >= 1.0) {
                stats_at = now;
                s.st.stats = playback_stats(s);
            }
            if (!s.started)
                s.st.open_stage = s.req.str("buffering", "Buffering\xE2\x80\xA6");
            if (s.started && !s.st.paused && s.st.position > s.drop_pos + 20)
                s.drop_retries = 0;
            const bool over = s_said.eof || s_said.ended;
            const bool early = s.req.live || (s.st.duration > 60 && s.st.position < s.st.duration - 45);
            if (over && s.started && early && s.retry_at == 0 && now - s.seek_at > 1.0) {
                s_said.eof = s_said.ended = false;
                connection_dropped(s, now);
                continue;
            }
            if (over && s.started && !early && !s_osd.post_play_active()) {
                s.res.state = "ended";
                s_osd.playback_ended(s.st, cmds);
            }
        } else if (!s.started) {
            s.st.open_stage = s.req.str("opening", "Opening stream\xE2\x80\xA6");
            s.st.open_progress = 0;
        }
        if (!s.started && !s.failed && s.retry_at == 0 && now - s.open_started > 45.0) {
            s.failed = true;
            s.error = s.req.str("did_not_start", "Playback did not start. The source may be too slow or unavailable.");
        }
        s.st.started = s.started;
        s.st.error = s.error;

        s_osd.input(in, s.st, cmds);
        s_osd.tick(s.st, cmds);
        for (const OsdCommand &c : cmds) {
            apply(s, c);
            if (s.done)
                break;
        }
        if (s.done)
            break;
        if (s.opened && now - last_auto > 1.0) {
            last_auto = now;
            auto_select_subtitles(s);
        }
        if (s.started && now - last_report >= 1.0) {
            last_report = now;
            report_progress(s);
        }
        if (now - told_at >= 1.0) {   /* the lock screen */
            told_at = now;
            port_now_playing(s.req.header_title().c_str(), (music ? s.req.artist : s.req.header_subtitle()).c_str(),
                             (music ? s.req.cover : s.req.poster).c_str(), s.st.position, s.st.duration, s.st.paused);
        }
        if (headless) {
            {
                std::lock_guard<std::mutex> g(s_now_lock);
                s_now_status = s.st;
            }
            usleep(15000);
            continue;
        }
        /* mpv looks at its layer's size only when the picture's shape changes: turned round, the
         * shape changes by a hair. */
        if (s_resized && s.started && s_said.aspect > 0) {
            static bool odd = false;
            s_resized = false, odd = !odd;
            char b[32];
            std::snprintf(b, sizeof b, "%.6f", s_said.aspect * (odd ? 1.0004 : 0.9996));
            set("video-aspect-override", b);
        }
        const float lift = s_osd.subtitle_lift();   /* px of 1080 the controls take */
        float at = 100.f - s_style.offset_pct - lift / gfx::H * 100.f;
        if (gfx::tall() != s_tall) {
            s_tall = gfx::tall();
            apply_style();
        }
        if (s_tall) {   /* upright: written just under the picture, or low on it where it fills the screen */
            const bool own_place = [] {   /* styled subtitles say themselves where they go */
                std::lock_guard<std::mutex> g(s_subs_lock);
                return s_sub_on >= 0 && s_sub_on < (int)s_subs.size() && !std::strncmp(s_subs[s_sub_on].t.codec, "ass", 3);
            }();
            const float half = s_said.aspect > 0 ? (float)(gfx::W / s_said.aspect / 2 / gfx::H * 100) : 13.f;
            at = own_place ? 100.f : s.st.view_mode == 1 ? 84.f : std::min(92.f, 50.f + half + 6.5f);
            at -= own_place ? 0.f : s_style.offset_pct;
        }
        const float pos = std::round(at * 2) / 2;
        if (pos != s_lift) {
            s_lift = pos;
            setf("sub-pos", std::max(0.f, pos));
        }
        if (s_osd.wants_frame(s.st) || in.pressed || touch::busy() || port_take_redraw()) {
            gfx::begin_overlay();
            s_osd.draw(s.st);
            gfx::end_overlay();
            static unsigned frames = 0;
            if ((++frames % 120) == 0)
                gfx::collect();
        } else {
            usleep(8000);
        }
    }

    s.res.position = s.retry_at > 0 ? s.drop_pos : s.started ? s.st.position : s.req.start_position;
    s.res.duration = s_said.dur;
    if (s.failed && s.res.error.empty())
        s.res.error = s.error;
    if (s.res.state.empty())
        s.res.state = s.failed ? "error" : "stopped";
    s.res.group_end = s_osd.group_end();
    s_osd.still_watching(&s.res.autoplay_count, &s.res.autoplay_idle);
    if (!s.st.audio.empty() && s.st.audio_active >= 0)
        s.res.audio_lang = s.st.audio[s.st.audio_active].lang;
    {
        nuvio_sub_track t;
        const int sel = nuvio_subs_selected();
        s.res.subtitles_on = sel >= 0;
        if (sel >= 0 && nuvio_subs_track(sel, &t) == 0)
            s.res.subtitle_lang = t.lang;
        s.res.subtitle_delay_ms = nuvio_subs_delay_ms();
    }
    command({"stop"});
    nuvio_subs_close();
    if (!headless)
        ui_image_clear();
    s_osd.end();
    touch::clear();
    if (headless) {
        std::lock_guard<std::mutex> g(s_now_lock);
        s_now_active = false;
    } else if (!music) {
        port_player_active(0, 0);
    }
    port_now_playing("", "", "", -1, 0, 0);
    port_redraw();
    nuvio_bridge_state_json(nuvio_result_json(s.req, s.res).c_str());
}
