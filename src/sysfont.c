// sysfont.c - the desktop's monospace font (GNOME: Settings / Tweaks, org.gnome.desktop.interface) and the fonts of
// GNOME's terminals, which keep them in GSettings instead of a config file (included from app.c, before term.c).
// Code previews wear the first; term.c takes the font of the default terminal. Read on a worker at startup and again
// when dconf's database changes; until then (and on other desktops) the first of g_mono_families that's installed.

static const char *g_mono_families[] = {"JetBrains Mono", "Cascadia Code", "Fira Code", "DejaVu Sans Mono", "Noto Sans Mono", "monospace"};

typedef struct { // Pango font descriptions ("SF Mono Medium 11"), "" = unknown
    char mono[256];     // the desktop's monospace font
    char ptyxis[256];   // Ptyxis' font (its own, else the desktop's)
    char gterm[256];    // GNOME Terminal's default profile's
} SysFonts;
static SysFonts g_sysfont; // (main thread; the worker fills its own copy)

static void tc_reload_all(void); // term.c

// One GSettings value without its quotes; false if there's no such schema / key (or no gsettings).
static bool sysfont_get(const char *schema, const char *key, char *out, size_t cap) {
    char *const argv[] = {"gsettings", "get", (char *)schema, (char *)key, NULL};
    char buf[512], *s = buf;
    if (run_capture(argv, buf, sizeof buf) != 0) return false;
    if (*s == '\'' || *s == '"') { // (GVariant text: in double quotes when it has an apostrophe)
        char *q = strrchr(s + 1, *s);
        if (q) *q = 0;
        s++;
    } else s[strcspn(s, "\r\n")] = 0;
    snprintf(out, cap, "%s", s);
    return true;
}

// A terminal's own font if it's set to use one, else the desktop's.
static void sysfont_terminal(const char *schema, const char *key, const char *mono, char *out, size_t cap) {
    char use_sys[16] = "";
    if (sysfont_get(schema, "use-system-font", use_sys, sizeof use_sys) && !strcmp(use_sys, "false") &&
        sysfont_get(schema, key, out, cap) && out[0]) return;
    snprintf(out, cap, "%s", mono);
}

static void sysfont_read(SysFonts *f) {
    memset(f, 0, sizeof *f);
    sysfont_get("org.gnome.desktop.interface", "monospace-font-name", f->mono, sizeof f->mono);
    sysfont_terminal("org.gnome.Ptyxis", "font-name", f->mono, f->ptyxis, sizeof f->ptyxis);
    char id[64] = "", schema[256];
    if (sysfont_get("org.gnome.Terminal.ProfilesList", "default", id, sizeof id) && id[0]) {
        snprintf(schema, sizeof schema, "org.gnome.Terminal.Legacy.Profile:/org/gnome/terminal/legacy/profiles:/:%s/", id);
        sysfont_terminal(schema, "font", f->mono, f->gterm, sizeof f->gterm);
    } else snprintf(f->gterm, sizeof f->gterm, "%s", f->mono);
}

// The monospace font of the previews: the desktop's, else the first installed of ours.
static char *mono_font_file(void) {
    char *path = g_sysfont.mono[0] ? font_desc_file(g_sysfont.mono, NULL) : NULL;
    return path ? path : find_font_file(g_mono_families, (int)ARRAY_COUNT(g_mono_families));
}

static void sysfont_apply(const SysFonts *f) { // main thread, between frames
    if (!strcmp(f->mono, g_sysfont.mono) && !strcmp(f->ptyxis, g_sysfont.ptyxis) && !strcmp(f->gterm, g_sysfont.gterm)) return;
    g_sysfont = *f;
    char *path = mono_font_file();
    if (path && A.mono_path && strcmp(path, A.mono_path) && font_replace(&A.font_mono, path)) {
        free(A.mono_path);
        A.mono_path = path;
        atlas_reset();
    } else free(path);
    tc_reload_all();
}

typedef struct { int gen; SysFonts f; } SysFontJob;
static int g_sysfont_gen; // the latest read asked for: older results are dropped

static void sysfont_loaded(void *arg) { // main thread
    SysFontJob *j = arg;
    if (j->gen == g_sysfont_gen) sysfont_apply(&j->f);
    free(j);
}

static void sysfont_job(void *arg) {
    SysFontJob *j = arg;
    sysfont_read(&j->f);
    main_post(sysfont_loaded, j);
}

// Every loop (the first call: startup, once the fonts are made): reads the settings when dconf's file is another one
// (it's replaced on every write), looked at every two seconds at most.
static void sysfont_tick(void) {
    static bool started;
    static u64 checked;
    static struct stat seen;
    if (A.selftest || (started && now_ns() - checked < 2000000000ull)) return;
    checked = now_ns();
    if (!desktop_listed(";GNOME;Unity;Budgie;Pantheon;X-Cinnamon;")) return;
    const char *xch = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME") ? getenv("HOME") : "/";
    char p[PATH_MAX];
    if (xch && xch[0]) snprintf(p, sizeof p, "%s/dconf/user", xch);
    else snprintf(p, sizeof p, "%s/.config/dconf/user", home);
    struct stat st;
    if (stat(p, &st)) memset(&st, 0, sizeof st);
    if (started && st.st_ino == seen.st_ino && st.st_mtim.tv_sec == seen.st_mtim.tv_sec && st.st_mtim.tv_nsec == seen.st_mtim.tv_nsec) return;
    started = true;
    seen = st;
    if (A.screenshot) { // (its few frames wouldn't wait for the worker)
        SysFonts f;
        sysfont_read(&f);
        sysfont_apply(&f);
        return;
    }
    SysFontJob *j = xcalloc(1, sizeof *j);
    j->gen = ++g_sysfont_gen;
    pool_submit(sysfont_job, j);
}
