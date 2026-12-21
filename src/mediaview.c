// mediaview.c - Quick Look plays videos and songs (included from app.c) through libmpv (loaded at run time: nothing
// to build against; without it Quick Look shows the thumbnail or icon as before). mpv decodes, plays the sound and
// keeps them in step; it draws each frame into memory (its software renderer) on a thread of ours at the size it's
// shown at, and the main thread puts the newest one on screen. Under the picture: play / pause, the time, a bar to
// seek, loop, mute and the volume (remembered). K plays / pauses, J / L and Shift+Left / Right seek, R loops, M mutes.
// Animated pictures (GIF, WebP, APNG with more than one frame) play the same way, looping, silent, without the bar.

#include <locale.h>

enum { MV_NONE, MV_LOADING, MV_PLAYING, MV_FAILED };

typedef struct { int type; void *data; } MvParam; // mpv_render_param

static struct { // libmpv
    int loaded; // 0 not tried, 1 there, -1 missing
    void *(*create)(void);
    int (*initialize)(void *h);
    int (*set_option_string)(void *h, const char *name, const char *v);
    int (*set_property_string)(void *h, const char *name, const char *v);
    int (*get_property)(void *h, const char *name, int format, void *out);
    int (*command)(void *h, const char **args);
    void *(*wait_event)(void *h, double timeout);
    void (*terminate_destroy)(void *h);
    int (*rc_create)(void **ctx, void *h, MvParam *params);
    void (*rc_set_update_callback)(void *ctx, void (*cb)(void *), void *d);
    uint64_t (*rc_update)(void *ctx);
    int (*rc_render)(void *ctx, MvParam *params);
    void (*rc_free)(void *ctx);
    void (*set_wakeup_callback)(void *h, void (*cb)(void *), void *d);
} g_mpl;

static struct {
    int state;
    char path[PATH_MAX];
    void *mpv, *ctx;
    bool loaded;           // the file is open (its tracks are known)
    bool video;            // it has a picture (a video, or a song's cover)
    bool anim;             // an animated picture: loops, no sound, no bar
    // the drawing thread
    pthread_t thr;
    pthread_mutex_t mtx;
    pthread_cond_t cv;
    bool quit, update, resize;
    int want_w, want_h;    // main -> thread: the size it's shown at (pixels)
    u8 *buf[2];
    size_t cap[2], stride[2];
    int bw[2], bh[2], front;
    bool fresh;            // thread -> main: a new frame in buf[front]
    SDL_Texture *tex;
    int tw, th;
    bool has_frame;
    // what mpv says (each frame)
    f64 pos, dur;
    bool paused, eof, muted;
    i64 vw, vh;
    // the controls
    Rect r_video, r_play, r_bar, r_loop, r_mute, r_vol;
    int drag;              // 1 the seek bar, 2 the volume
    f64 drag_pos;
} g_mv = {.mtx = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER};

static bool medv_lib(void) {
    if (g_mpl.loaded) return g_mpl.loaded > 0;
    g_mpl.loaded = -1;
    void *l = dlopen("libmpv.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!l) return false;
    *(void **)&g_mpl.create = dlsym(l, "mpv_create");
    *(void **)&g_mpl.initialize = dlsym(l, "mpv_initialize");
    *(void **)&g_mpl.set_option_string = dlsym(l, "mpv_set_option_string");
    *(void **)&g_mpl.set_property_string = dlsym(l, "mpv_set_property_string");
    *(void **)&g_mpl.get_property = dlsym(l, "mpv_get_property");
    *(void **)&g_mpl.command = dlsym(l, "mpv_command");
    *(void **)&g_mpl.wait_event = dlsym(l, "mpv_wait_event");
    *(void **)&g_mpl.terminate_destroy = dlsym(l, "mpv_terminate_destroy");
    *(void **)&g_mpl.rc_create = dlsym(l, "mpv_render_context_create");
    *(void **)&g_mpl.rc_set_update_callback = dlsym(l, "mpv_render_context_set_update_callback");
    *(void **)&g_mpl.rc_update = dlsym(l, "mpv_render_context_update");
    *(void **)&g_mpl.rc_render = dlsym(l, "mpv_render_context_render");
    *(void **)&g_mpl.rc_free = dlsym(l, "mpv_render_context_free");
    *(void **)&g_mpl.set_wakeup_callback = dlsym(l, "mpv_set_wakeup_callback");
    void **f = (void **)&g_mpl.create;
    for (size_t i = 0; i < (sizeof g_mpl - offsetof(__typeof__(g_mpl), create)) / sizeof(void *); i++)
        if (!f[i]) return false;
    g_mpl.loaded = 1;
    return true;
}

static bool mv_is_media(const char *path);

// An animated GIF / WebP / PNG (more than one frame): read from its header, not guessed from the name.
#define MV_SNIFF_MAX (8L << 20) // (a first frame bigger than this: taken as a still picture, not read further)

static bool mv_gif_skip_blocks(FILE *f) { // data sub-blocks, to the empty one
    for (int n; (n = fgetc(f)) > 0;)
        if (fseek(f, n, SEEK_CUR) || ftell(f) > MV_SNIFF_MAX) return false;
    return !feof(f);
}

static bool mv_is_animated(const char *path, const char *ext) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    u8 h[32] = {0};
    size_t n = fread(h, 1, sizeof h, f);
    bool anim = false;
    if (!strcmp(ext, "gif") && n >= 13 && !memcmp(h, "GIF8", 4)) { // count image descriptors until the second
        fseek(f, 13 + ((h[10] & 0x80) ? 3 * (2 << (h[10] & 7)) : 0), SEEK_SET);
        int frames = 0;
        for (int c; frames < 2 && (c = fgetc(f)) != EOF && c != 0x3B;) {
            if (c == 0x21) { if (fgetc(f) == EOF || !mv_gif_skip_blocks(f)) break; }
            else if (c == 0x2C) {
                u8 d[9];
                if (fread(d, 1, 9, f) != 9) break;
                if (d[8] & 0x80) fseek(f, 3 * (2 << (d[8] & 7)), SEEK_CUR);
                if (fgetc(f) == EOF || !mv_gif_skip_blocks(f)) break;
                frames++;
            } else break;
        }
        anim = frames >= 2;
    } else if (!strcmp(ext, "webp") && n >= 21 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WEBPVP8X", 8)) {
        anim = h[20] & 0x02; // (the extended header's animation flag)
    } else if ((!strcmp(ext, "png") || !strcmp(ext, "apng")) && n >= 8 && !memcmp(h, "\x89PNG", 4)) { // acTL before IDAT
        fseek(f, 8, SEEK_SET);
        for (int i = 0; i < 64; i++) {
            u8 c[8];
            if (fread(c, 1, 8, f) != 8) break;
            u32 len = (u32)c[0] << 24 | (u32)c[1] << 16 | (u32)c[2] << 8 | c[3];
            if (!memcmp(c + 4, "acTL", 4)) { anim = true; break; }
            if (!memcmp(c + 4, "IDAT", 4) || fseek(f, (long)len + 4, SEEK_CUR)) break;
        }
    }
    fclose(f);
    return anim;
}

// 0 not for the player, 1 a video or song, 2 an animated picture. (Remembers the last answer, for this file as it was
// at mtime: asked each frame.) A picture on a network or cloud folder isn't opened to look (that could hang the window
// on a slow mount): it shows as a still one.
static int mv_kind(const char *path, i64 mtime) {
    static char last[PATH_MAX];
    static i64 last_mtime;
    static int last_kind;
    if (!strcmp(path, last) && mtime == last_mtime) return last_kind;
    snprintf(last, sizeof last, "%s", path);
    last_mtime = mtime;
    last_kind = 0;
    const char *dot = strrchr(path, '.');
    if (!dot || strchr(dot, '/')) return 0;
    char ext[16];
    size_t n = 0;
    for (const char *c = dot + 1; *c && n < sizeof ext - 1; c++) ext[n++] = (char)tolower((unsigned char)*c);
    ext[n] = 0;
    if (!strcmp(ext, "gif") || !strcmp(ext, "webp") || !strcmp(ext, "png") || !strcmp(ext, "apng"))
        return last_kind = !path_is_remote(path) && mv_is_animated(path, ext) ? 2 : 0;
    return last_kind = mv_is_media(path) ? 1 : 0;
}

static bool mv_is_media(const char *path) {
    const char *dot = strrchr(path, '.');
    if (!dot || strchr(dot, '/')) return false;
    char ext[16];
    size_t n = 0;
    for (const char *c = dot + 1; *c && n < sizeof ext - 1; c++) ext[n++] = (char)tolower((unsigned char)*c);
    ext[n] = 0;
    static const char *const list[] = {"mp4", "mkv", "webm", "mov", "avi", "m4v", "wmv", "flv", "mpg", "mpeg", "m2ts", "mts", // (not .ts: TypeScript as often)
                                       "3gp", "ogv", "mp3", "flac", "ogg", "oga", "opus", "wav", "m4a", "aac", "wma", "aiff", "aif",
                                       "ape", "wv", "mka", "alac", NULL};
    for (int i = 0; list[i]; i++)
        if (!strcmp(ext, list[i])) return true;
    return false;
}

// --- the drawing thread -----------------------------------------------------------------------------------------

static void mv_update_cb(void *d) { // (mpv's thread: a new frame is due)
    (void)d;
    pthread_mutex_lock(&g_mv.mtx);
    g_mv.update = true;
    pthread_cond_signal(&g_mv.cv);
    pthread_mutex_unlock(&g_mv.mtx);
}

static void mv_redraw(void *arg) { (void)arg; A.redraw = true; }

static void mv_wakeup_cb(void *d) { // (mpv's thread: an event is waiting, e.g. the file opened or failed)
    (void)d;
    main_post(mv_redraw, NULL);
}

static void *mv_thread(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_mv.mtx);
        while (!g_mv.update && !g_mv.resize && !g_mv.quit) pthread_cond_wait(&g_mv.cv, &g_mv.mtx);
        if (g_mv.quit) { pthread_mutex_unlock(&g_mv.mtx); break; }
        bool resize = g_mv.resize;
        g_mv.update = g_mv.resize = false;
        int w = g_mv.want_w, h = g_mv.want_h, back = 1 - g_mv.front;
        pthread_mutex_unlock(&g_mv.mtx);
        uint64_t fl = g_mpl.rc_update(g_mv.ctx);
        if ((!(fl & 1) && !resize) || w <= 0 || h <= 0) continue;
        size_t stride = ((size_t)w * 4 + 63) & ~(size_t)63, need = stride * (size_t)h;
        if (g_mv.cap[back] < need) {
            free(g_mv.buf[back]);
            g_mv.buf[back] = aligned_alloc(64, (need + 63) & ~(size_t)63);
            g_mv.cap[back] = g_mv.buf[back] ? need : 0;
            if (!g_mv.buf[back]) continue;
        }
        int size[2] = {w, h};
        char fmt[] = "bgr0"; // (in memory B G R x: SDL's XRGB8888)
        MvParam p[] = {{17, size}, {18, fmt}, {19, &stride}, {20, g_mv.buf[back]}, {0, NULL}}; // SW_SIZE, _FORMAT, _STRIDE, _POINTER
        if (g_mpl.rc_render(g_mv.ctx, p) < 0) continue;
        pthread_mutex_lock(&g_mv.mtx);
        g_mv.bw[back] = w, g_mv.bh[back] = h, g_mv.stride[back] = stride;
        g_mv.front = back;
        g_mv.fresh = true;
        pthread_mutex_unlock(&g_mv.mtx);
        main_post(mv_redraw, NULL); // (an animation's next frame: nothing else redraws)
    }
    return NULL;
}

// --- open / close -----------------------------------------------------------------------------------------------

static atomic_int g_mv_reapers; // players still shutting down on a thread of their own

static void *mv_reap(void *h) { // (stopping a player can wait on the sound device: not on the main thread)
    g_mpl.terminate_destroy(h);
    atomic_fetch_sub(&g_mv_reapers, 1);
    return NULL;
}

// Lets go of the player, its drawing thread and pictures (keeps the path and state). wait: the player stops before
// this returns (at exit), else on a thread of its own.
static void mv_release(bool wait) {
    if (g_mv.ctx) {
        pthread_mutex_lock(&g_mv.mtx);
        g_mv.quit = true;
        pthread_cond_signal(&g_mv.cv);
        pthread_mutex_unlock(&g_mv.mtx);
        pthread_join(g_mv.thr, NULL);
        g_mpl.rc_free(g_mv.ctx); // (before the player goes)
    }
    if (g_mv.mpv) {
        pthread_t t;
        atomic_fetch_add(&g_mv_reapers, 1);
        if (!wait && !pthread_create(&t, NULL, mv_reap, g_mv.mpv)) pthread_detach(t);
        else mv_reap(g_mv.mpv);
    }
    if (g_mv.tex) SDL_DestroyTexture(g_mv.tex);
    for (int i = 0; i < 2; i++) free(g_mv.buf[i]);
    g_mv.mpv = g_mv.ctx = NULL;
    g_mv.tex = NULL;
    memset(g_mv.buf, 0, sizeof g_mv.buf);
    memset(g_mv.cap, 0, sizeof g_mv.cap);
    g_mv.has_frame = g_mv.fresh = false;
    g_mv.drag = 0;
}

static void medv_close(void) {
    if (g_mv.state == MV_NONE) return;
    mv_release(false);
    g_mv.state = MV_NONE;
    g_mv.path[0] = 0;
}

static void medv_shutdown(void) { // at exit: the player stops now, and the ones still stopping get a moment
    if (g_mv.state != MV_NONE) { mv_release(true); g_mv.state = MV_NONE; g_mv.path[0] = 0; }
    for (int i = 0; i < 400 && atomic_load(&g_mv_reapers) > 0; i++) SDL_Delay(5);
}

static void mv_open(const char *path, bool anim) {
    snprintf(g_mv.path, sizeof g_mv.path, "%s", path);
    g_mv.anim = anim;
    g_mv.state = MV_FAILED;
    g_mv.loaded = g_mv.video = g_mv.has_frame = g_mv.fresh = g_mv.eof = false;
    g_mv.quit = g_mv.update = g_mv.resize = false;
    g_mv.pos = g_mv.dur = 0;
    g_mv.vw = g_mv.vh = 0;
    g_mv.want_w = g_mv.want_h = 0;
    g_mv.front = 0;
    const char *loc = setlocale(LC_NUMERIC, NULL); // (libmpv refuses another number format)
    if (loc && strcmp(loc, "C")) setlocale(LC_NUMERIC, "C");
    if (!(g_mv.mpv = g_mpl.create())) return;
    void *h = g_mv.mpv;
    g_mpl.set_wakeup_callback(h, mv_wakeup_cb, NULL); // (wakes the window for each event: nothing else would)
    const char *shot = A.screenshot ? getenv("FE_SHOT_MEDIA") : NULL; // visual checks: paused at this second
    char vol[16];
    snprintf(vol, sizeof vol, "%d", CLAMP(A.ql_volume, 0, 100));
    g_mpl.set_option_string(h, "config", "no");
    g_mpl.set_option_string(h, "terminal", "no");
    g_mpl.set_option_string(h, "vo", "libmpv");
    g_mpl.set_option_string(h, "hwdec", "auto-copy-safe");
    g_mpl.set_option_string(h, "keep-open", "yes"); // (the end stays on screen, paused)
    g_mpl.set_option_string(h, "input-default-bindings", "no");
    g_mpl.set_option_string(h, "osc", "no");
    g_mpl.set_option_string(h, "ytdl", "no");
    g_mpl.set_option_string(h, "audio-display", "embedded-first"); // a song's cover as its picture
    g_mpl.set_option_string(h, "volume", vol);
    g_mpl.set_option_string(h, "mute", A.ql_mute ? "yes" : "no");
    if (anim) { // loops, silent
        g_mpl.set_option_string(h, "loop-playlist", "inf"); // (opens it again each time: animated WebP can't seek back)
        g_mpl.set_option_string(h, "audio", "no");
        g_mpl.set_option_string(h, "hwdec", "no");
    } else {
        g_mpl.set_option_string(h, "loop-file", A.ql_loop ? "inf" : "no");
    }
    if (shot) { if (!anim) g_mpl.set_option_string(h, "start", shot); // (animated WebP can't seek)
                g_mpl.set_option_string(h, "pause", "yes"); g_mpl.set_option_string(h, "ao", "null"); }
    if (g_mpl.initialize(h) < 0) return;
    char api[] = "sw";
    MvParam cp[] = {{1, api}, {0, NULL}}; // MPV_RENDER_PARAM_API_TYPE
    if (g_mpl.rc_create(&g_mv.ctx, h, cp) < 0) { g_mv.ctx = NULL; return; }
    g_mpl.rc_set_update_callback(g_mv.ctx, mv_update_cb, NULL);
    if (pthread_create(&g_mv.thr, NULL, mv_thread, NULL)) { // (no thread to draw it: the thumbnail, as without mpv)
        g_mpl.rc_free(g_mv.ctx);
        g_mv.ctx = NULL;
        return;
    }
    pthread_setname_np(g_mv.thr, "fe-media");
    const char *cmd[] = {"loadfile", path, NULL};
    g_mpl.command(h, cmd);
    g_mv.state = MV_LOADING;
}

// Each frame Quick Look is up: the player follows its file (after the cursor rests). True when it plays it.
static bool medv_sync(const char *path) {
    int kind = A.ql_on && path[0] ? mv_kind(path, A.pv_mtime) : 0;
    if (!kind || !medv_lib()) { medv_close(); return false; }
    if (strcmp(path, g_mv.path)) { medv_close(); mv_open(path, kind == 2); }
    if (g_mv.state == MV_FAILED && g_mv.mpv) mv_release(false); // (it can't play it: the thumbnail; not tried again)
    return g_mv.state == MV_LOADING || g_mv.state == MV_PLAYING;
}

static bool medv_active(void) { return A.ql_on && (g_mv.state == MV_LOADING || g_mv.state == MV_PLAYING) && !strcmp(g_mv.path, A.pv_path); }
static bool medv_busy(void) { return medv_active() && (!g_mv.loaded || (g_mv.video && !g_mv.has_frame)); }

// The picture's size (once known), for the card; false: none (yet).
static bool medv_dims(int *w, int *h) {
    if (!g_mv.video || g_mv.vw <= 0 || g_mv.vh <= 0) return false;
    *w = (int)g_mv.vw, *h = (int)g_mv.vh;
    return true;
}
static bool medv_audio_only(void) { return g_mv.loaded && !g_mv.video; }
static bool medv_anim(void) { return g_mv.anim; }
static f32 medv_bar_h(void) { return g_mv.anim ? 0.f : roundf(S(48)); }

static void mv_poll(void) { // events and properties: what's playing, where, the picture's size
    for (;;) {
        int *ev = g_mpl.wait_event(g_mv.mpv, 0);
        if (!ev || ev[0] == 0) break;
        if (ev[0] == 8) { // MPV_EVENT_FILE_LOADED
            i64 id = 0;
            g_mv.loaded = true;
            g_mv.video = g_mpl.get_property(g_mv.mpv, "current-tracks/video/id", 4, &id) >= 0;
            g_mv.state = MV_PLAYING;
        } else if (ev[0] == 7) { // MPV_EVENT_END_FILE: an error means it can't play it
            int *ef = *(int **)(ev + 4); // (mpv_event.data, after event_id, error and reply_userdata)
            if (ef && ef[0] == 4) { g_mv.state = MV_FAILED; main_post(mv_redraw, NULL); return; } // (the next frame shows the thumbnail)
        }
    }
    int f = 0;
    if (g_mpl.get_property(g_mv.mpv, "time-pos", 5, &g_mv.pos) < 0) g_mv.pos = 0;
    if (g_mpl.get_property(g_mv.mpv, "duration", 5, &g_mv.dur) < 0) g_mv.dur = 0;
    g_mv.paused = g_mpl.get_property(g_mv.mpv, "pause", 3, &f) >= 0 && f;
    f = 0;
    g_mv.eof = g_mpl.get_property(g_mv.mpv, "eof-reached", 3, &f) >= 0 && f;
    if (g_mv.video) {
        g_mpl.get_property(g_mv.mpv, "dwidth", 4, &g_mv.vw);
        g_mpl.get_property(g_mv.mpv, "dheight", 4, &g_mv.vh);
    }
}

// --- controls ---------------------------------------------------------------------------------------------------

static void mv_cmd(const char *a, const char *b, const char *c) {
    const char *cmd[] = {a, b, c, NULL};
    g_mpl.command(g_mv.mpv, cmd);
    A.redraw = true;
}

static void mv_toggle(void) {
    if (g_mv.eof || (g_mv.dur > 0 && g_mv.pos >= g_mv.dur - 0.05)) { mv_cmd("seek", "0", "absolute"); g_mpl.set_property_string(g_mv.mpv, "pause", "no"); }
    else g_mpl.set_property_string(g_mv.mpv, "pause", g_mv.paused ? "no" : "yes");
    A.redraw = true;
}

static void mv_seek_rel(f64 s) {
    char b[32];
    snprintf(b, sizeof b, "%.1f", s);
    mv_cmd("seek", b, "relative+exact");
}

static void mv_seek_abs(f64 t, bool exact) {
    char b[32];
    snprintf(b, sizeof b, "%.3f", MAX(0.0, t));
    mv_cmd("seek", b, exact ? "absolute+exact" : "absolute+keyframes");
}

static void mv_set_volume(int v) {
    A.ql_volume = CLAMP(v, 0, 100);
    char b[16];
    snprintf(b, sizeof b, "%d", A.ql_volume);
    g_mpl.set_property_string(g_mv.mpv, "volume", b);
    if (A.ql_mute && A.ql_volume > 0) { A.ql_mute = false; g_mpl.set_property_string(g_mv.mpv, "mute", "no"); }
    A.settings_dirty = true;
    A.redraw = true;
}

static void mv_toggle_mute(void) {
    A.ql_mute = !A.ql_mute;
    g_mpl.set_property_string(g_mv.mpv, "mute", A.ql_mute ? "yes" : "no");
    A.settings_dirty = true;
    A.redraw = true;
}

static void mv_toggle_loop(void) {
    A.ql_loop = !A.ql_loop;
    if (g_mv.mpv) {
        g_mpl.set_property_string(g_mv.mpv, "loop-file", A.ql_loop ? "inf" : "no");
        if (A.ql_loop && (g_mv.eof || (g_mv.dur > 0 && g_mv.pos >= g_mv.dur - 0.05))) {
            mv_cmd("seek", "0", "absolute");
            g_mpl.set_property_string(g_mv.mpv, "pause", "no");
        }
    }
    A.settings_dirty = true;
    A.redraw = true;
}

static void mv_fmt_time(f64 t, char *out, size_t cap) {
    int s = (int)MAX(0.0, t), h = s / 3600, m = s / 60 % 60;
    if (h) snprintf(out, cap, "%d:%02d:%02d", h, m, s % 60);
    else snprintf(out, cap, "%d:%02d", m, s % 60);
}

static void mv_icon_pause(f32 x, f32 y, f32 s, Color c) {
    f32 w = roundf(s * 0.28f);
    draw_rrect(roundf(x + s * 0.16f), y + roundf(s * 0.12f), w, roundf(s * 0.76f), S(1.5f), c);
    draw_rrect(roundf(x + s * 0.84f) - w, y + roundf(s * 0.12f), w, roundf(s * 0.76f), S(1.5f), c);
}

static void mv_icon_speaker(f32 x, f32 y, f32 s, bool muted, int level, Color c) {
    f32 t = MAX(1.5f, S(1.6f));
    draw_rect(roundf(x + s * 0.08f), roundf(y + s * 0.36f), roundf(s * 0.2f), roundf(s * 0.28f), c);
    for (int i = 0; i < 5; i++) { // the cone, as widening slices
        f32 ix = x + s * (0.28f + i * 0.04f), hh = s * (0.16f + i * 0.07f);
        draw_rect(roundf(ix), roundf(y + s * 0.5f - hh), roundf(s * 0.05f), roundf(hh * 2), c);
    }
    if (muted) {
        draw_line(x + s * 0.66f, y + s * 0.36f, x + s * 0.92f, y + s * 0.64f, t, c);
        draw_line(x + s * 0.66f, y + s * 0.64f, x + s * 0.92f, y + s * 0.36f, t, c);
        return;
    }
    if (level >= 1) draw_line(x + s * 0.64f, y + s * 0.38f, x + s * 0.64f, y + s * 0.62f, t, c);
    if (level >= 2) draw_line(x + s * 0.78f, y + s * 0.28f, x + s * 0.78f, y + s * 0.72f, t, c);
    if (level >= 3) draw_line(x + s * 0.92f, y + s * 0.18f, x + s * 0.92f, y + s * 0.82f, t, c);
}

static void mv_icon_loop(f32 x, f32 y, f32 s, Color c) {
    f32 t = MAX(1.5f, S(1.6f));
    f32 x1 = x + s * 0.17f, x2 = x + s * 0.83f;
    f32 y1 = y + s * 0.30f, y2 = y + s * 0.70f;
    f32 ah = s * 0.16f;
    // top right-pointing arrow with left up-leg
    draw_line(x1, y + s * 0.45f, x1, y1, t, c);
    draw_line(x1, y1, x2 - ah * 0.25f, y1, t, c);
    draw_line(x2 - ah, y1 - ah, x2, y1, t, c);
    draw_line(x2 - ah, y1 + ah, x2, y1, t, c);
    // bottom left-pointing arrow with right down-leg
    draw_line(x2, y + s * 0.55f, x2, y2, t, c);
    draw_line(x2, y2, x1 + ah * 0.25f, y2, t, c);
    draw_line(x1 + ah, y2 - ah, x1, y2, t, c);
    draw_line(x1 + ah, y2 + ah, x1, y2, t, c);
}

static void mv_slider(Rect r, f32 frac, bool hot, Color fill) { // a thin track, its filled part and a knob
    f32 th = roundf(S(hot ? 6 : 4)), ty = roundf(r.y + (r.h - th) * 0.5f), fx = roundf(r.x + r.w * CLAMP(frac, 0.f, 1.f));
    draw_rrect(r.x, ty, r.w, th, th * 0.5f, C(COL_CONTROL));
    if (fx > r.x) draw_rrect(r.x, ty, fx - r.x, th, th * 0.5f, fill);
    if (hot) { f32 k = roundf(S(12)); draw_rrect(fx - k * 0.5f, roundf(r.y + (r.h - k) * 0.5f), k, k, k * 0.5f, C(COL_TEXT_STRONG)); }
}

// The picture (or the song's icon) and the controls under it, in Quick Look's body b.
static void medv_draw(Rect b, f32 icon_x, f32 icon_y, f32 icon_s, const char *name) {
    if (g_mv.state == MV_NONE || !g_mv.mpv) return;
    mv_poll();
    if (g_mv.state == MV_FAILED) return;
    f32 bar = medv_bar_h();
    Rect v = {b.x, b.y, b.w, b.h - bar};
    g_mv.r_video = v;
    // the newest frame onto the texture
    pthread_mutex_lock(&g_mv.mtx);
    if (g_mv.fresh) {
        int f = g_mv.front, w = g_mv.bw[f], h = g_mv.bh[f];
        if (!g_mv.tex || g_mv.tw != w || g_mv.th != h) {
            if (g_mv.tex) SDL_DestroyTexture(g_mv.tex);
            g_mv.tex = SDL_CreateTexture(A.ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
            if (g_mv.tex) SDL_SetTextureScaleMode(g_mv.tex, SDL_SCALEMODE_LINEAR);
            g_mv.tw = w, g_mv.th = h;
        }
        if (g_mv.tex) { SDL_UpdateTexture(g_mv.tex, NULL, g_mv.buf[f], (int)g_mv.stride[f]); g_mv.has_frame = true; }
        g_mv.fresh = false;
    }
    pthread_mutex_unlock(&g_mv.mtx);
    // the picture, fitted in v; the thread draws it at that size
    if (g_mv.video && g_mv.vw > 0 && g_mv.vh > 0) {
        f32 sc = MIN(v.w / (f32)g_mv.vw, v.h / (f32)g_mv.vh);
        int dw = MAX(1, (int)roundf((f32)g_mv.vw * sc)), dh = MAX(1, (int)roundf((f32)g_mv.vh * sc));
        if (dw != g_mv.want_w || dh != g_mv.want_h) {
            pthread_mutex_lock(&g_mv.mtx);
            g_mv.want_w = dw, g_mv.want_h = dh, g_mv.resize = true;
            pthread_cond_signal(&g_mv.cv);
            pthread_mutex_unlock(&g_mv.mtx);
        }
        SDL_FRect dst = {roundf(v.x + (v.w - (f32)dw) * 0.5f), roundf(v.y + (v.h - (f32)dh) * 0.5f), (f32)dw, (f32)dh};
        draw_rect(dst.x, dst.y, dst.w, dst.h, (Color){0, 0, 0, 1});
        if (g_mv.tex && g_mv.has_frame) { draw_flush(); SDL_RenderTexture(A.ren, g_mv.tex, NULL, &dst); }
    } else { // a song without a cover (or not loaded yet): its icon
        if (!draw_icon_for_name(icon_x, icon_y, icon_s, name, false)) draw_file_icon(icon_x, icon_y, icon_s, 0x8C8F99);
        if (!g_mv.loaded) {
            const char *t = "Loading\xE2\x80\xA6";
            draw_text(&A.font, roundf(v.x + (v.w - text_width(&A.font, t, (int)strlen(t))) * 0.5f), icon_y + icon_s + S(24), t, (int)strlen(t), C(COL_TEXT_DIM));
        }
    }

    if (g_mv.anim) { g_mv.r_play = g_mv.r_bar = g_mv.r_loop = g_mv.r_mute = g_mv.r_vol = (Rect){0}; return; } // (no bar: a click pauses it)

    // the controls: play / pause, time, seek bar, loop, mute, volume
    Font *fs = &A.font_small;
    f32 h = roundf(S(30)), y = roundf(v.y + v.h + (bar - h) * 0.5f + S(4)), x = b.x;
    g_mv.r_play = (Rect){x, y, h, h};
    bool hv = hand_if(A.mouse_in && in_rect(g_mv.r_play, A.mx, A.my));
    draw_rrect(x, y, h, h, h * 0.5f, C(hv ? COL_ACCENT_HOVER : COL_ACCENT));
    f32 is = roundf(S(14));
    if (g_mv.paused || g_mv.eof) draw_ui_icon(UI_PLAY, roundf(x + (h - is) * 0.5f + S(1)), roundf(y + (h - is) * 0.5f), is, C(COL_ON_ACCENT));
    else mv_icon_pause(roundf(x + (h - is) * 0.5f), roundf(y + (h - is) * 0.5f), is, C(COL_ON_ACCENT));
    {
        const char *pt = (g_mv.paused || g_mv.eof) ? "Play (K)" : "Pause (K)";
        fit_tip_offer_box(g_mv.r_play.x, g_mv.r_play.y, h, h, pt, (int)strlen(pt));
    }
    x += h + S(12);
    char t1[32], t2[32], tt[72];
    f64 shown = g_mv.drag == 1 ? g_mv.drag_pos : g_mv.pos;
    mv_fmt_time(shown, t1, sizeof t1);
    mv_fmt_time(g_mv.dur, t2, sizeof t2);
    snprintf(tt, sizeof tt, "%s / %s", t1, t2);
    f32 tw = text_width(fs, "00:00:00 / 00:00:00", 19);
    draw_text(fs, x, text_y(fs, y, h), tt, (int)strlen(tt), C(COL_TEXT));
    x += roundf(tw * (g_mv.dur >= 3600 ? 1.f : 0.72f)) + S(12);
    f32 volw = roundf(S(90)), right = b.x + b.w;
    g_mv.r_vol = (Rect){right - volw, y, volw, h};
    g_mv.r_mute = (Rect){g_mv.r_vol.x - S(8) - h, y, h, h};
    g_mv.r_loop = (Rect){g_mv.r_mute.x - S(6) - h, y, h, h};
    g_mv.r_bar = (Rect){x, y, MAX(S(40), g_mv.r_loop.x - S(16) - x), h};
    bool bh = g_mv.drag == 1 || (A.mouse_in && in_rect(g_mv.r_bar, A.mx, A.my));
    hand_if(bh);
    mv_slider(g_mv.r_bar, g_mv.dur > 0 ? (f32)(shown / g_mv.dur) : 0.f, bh, C(COL_ACCENT));
    bool lh = hand_if(A.mouse_in && in_rect(g_mv.r_loop, A.mx, A.my));
    if (A.ql_loop) {
        draw_rrect(g_mv.r_loop.x, y, h, h, S(6), CA(COL_ACCENT, lh ? 0.30f : 0.20f));
        draw_rrect_outline(g_mv.r_loop.x, y, h, h, S(6), 1, CA(COL_ACCENT, 0.55f));
    } else if (lh) {
        draw_rrect(g_mv.r_loop.x, y, h, h, S(6), C(COL_CONTROL_HOVER));
    }
    f32 ss = roundf(S(18));
    mv_icon_loop(roundf(g_mv.r_loop.x + (h - ss) * 0.5f), roundf(y + (h - ss) * 0.5f), ss, C(A.ql_loop ? COL_ACCENT : COL_TEXT));
    {
        const char *lt = A.ql_loop ? "Loop: On (R)" : "Loop: Off (R)";
        fit_tip_offer_box(g_mv.r_loop.x, g_mv.r_loop.y, h, h, lt, (int)strlen(lt));
    }
    bool mh = hand_if(A.mouse_in && in_rect(g_mv.r_mute, A.mx, A.my));
    if (mh) draw_rrect(g_mv.r_mute.x, y, h, h, S(6), C(COL_CONTROL_HOVER));
    int lvl = A.ql_volume == 0 ? 0 : A.ql_volume < 34 ? 1 : A.ql_volume < 67 ? 2 : 3;
    mv_icon_speaker(roundf(g_mv.r_mute.x + (h - ss) * 0.5f), roundf(y + (h - ss) * 0.5f), ss, A.ql_mute || !A.ql_volume, lvl, C(COL_TEXT));
    {
        const char *mt = A.ql_mute ? "Unmute (M)" : "Mute (M)";
        fit_tip_offer_box(g_mv.r_mute.x, g_mv.r_mute.y, h, h, mt, (int)strlen(mt));
    }
    bool vh = g_mv.drag == 2 || (A.mouse_in && in_rect(g_mv.r_vol, A.mx, A.my));
    hand_if(vh);
    mv_slider(g_mv.r_vol, A.ql_mute ? 0.f : (f32)A.ql_volume / 100.f, vh, C(COL_TEXT2));
}

// While a video or song plays, the window is drawn again ten times a second (the time and the bar move on; a video's
// new frames also wake it, an animation's are all it needs).
static u64 g_mv_tick_at;

static bool mv_ticking(void) { return medv_active() && g_mv.mpv && !g_mv.anim && g_mv.loaded && !g_mv.paused && !g_mv.eof; }

static int medv_wait_ms(void) {
    if (!mv_ticking()) return 0;
    u64 now = now_ns();
    return g_mv_tick_at > now ? (int)((g_mv_tick_at - now) / 1000000) + 1 : 1;
}

static void medv_tick(void) {
    if (!mv_ticking()) { g_mv_tick_at = 0; return; }
    u64 now = now_ns();
    if (now >= g_mv_tick_at) { A.redraw = true; g_mv_tick_at = now + 100000000ull; }
}

// --- input (Quick Look hands these over first; true when the player took it) ------------------------------------

static bool medv_key(SDL_KeyboardEvent *k) {
    if (!medv_active() || !g_mv.mpv) return false;
    bool shift = k->mod & SDL_KMOD_SHIFT;
    if (g_mv.anim) { if (k->key == SDLK_K) { mv_toggle(); return true; } return false; }
    switch (k->key) {
    case SDLK_K: mv_toggle(); return true;
    case SDLK_J: mv_seek_rel(-10); return true;
    case SDLK_L: mv_seek_rel(10); return true;
    case SDLK_M: mv_toggle_mute(); return true;
    case SDLK_R: if (!(k->mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) { mv_toggle_loop(); return true; } return false;
    case SDLK_LEFT: if (shift) { mv_seek_rel(-5); return true; } return false;
    case SDLK_RIGHT: if (shift) { mv_seek_rel(5); return true; } return false;
    default: return false;
    }
}

static f64 mv_bar_time(f32 x) { return g_mv.dur * (f64)CLAMP((x - g_mv.r_bar.x) / MAX(1.f, g_mv.r_bar.w), 0.f, 1.f); }
static int mv_vol_at(f32 x) { return (int)lroundf(CLAMP((x - g_mv.r_vol.x) / MAX(1.f, g_mv.r_vol.w), 0.f, 1.f) * 100.f); }

static bool medv_click(f32 x, f32 y, int button) {
    if (!medv_active() || !g_mv.mpv || button != SDL_BUTTON_LEFT) return false;
    if (in_rect(g_mv.r_play, x, y)) mv_toggle();
    else if (in_rect(g_mv.r_bar, x, y) && g_mv.dur > 0) { g_mv.drag = 1; g_mv.drag_pos = mv_bar_time(x); mv_seek_abs(g_mv.drag_pos, false); }
    else if (in_rect(g_mv.r_loop, x, y)) mv_toggle_loop();
    else if (in_rect(g_mv.r_mute, x, y)) mv_toggle_mute();
    else if (in_rect(g_mv.r_vol, x, y)) { g_mv.drag = 2; mv_set_volume(mv_vol_at(x)); }
    else if (in_rect(g_mv.r_video, x, y) && g_mv.video) mv_toggle();
    else return false;
    A.redraw = true;
    return true;
}

static bool medv_motion(f32 x, f32 y) {
    (void)y;
    if (!g_mv.drag || !g_mv.mpv) return false;
    if (g_mv.drag == 1) {
        f64 t = mv_bar_time(x);
        if (fabs(t - g_mv.drag_pos) > 0.05) { g_mv.drag_pos = t; mv_seek_abs(t, false); }
    } else mv_set_volume(mv_vol_at(x));
    A.redraw = true;
    return true;
}

static bool medv_up(void) {
    if (!g_mv.drag) return false;
    if (g_mv.drag == 1 && g_mv.mpv) mv_seek_abs(g_mv.drag_pos, true); // (where it was let go, exactly)
    g_mv.drag = 0;
    A.redraw = true;
    return true;
}
