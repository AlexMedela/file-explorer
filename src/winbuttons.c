// winbuttons.c - the GNOME look for our own window buttons (included from app.c, before layout()).
// Round buttons placed by the desktop's button-layout (left / right corner, which buttons, in what order), coloured
// from the GTK 4 theme's CSS when it colours them (Catppuccin and other macOS-like themes: the circle is the
// windowcontrols button's image), else libadwaita's look: faint circles with symbolic icons in our text colour.
// Read on a worker when the title bar is set up and when the setting changes (gsettings, then a CSS file or two and
// what they @import); until then the right corner holds Ubuntu's three.

enum { WB_MIN, WB_MAX, WB_CLOSE, WB_COUNT };          // A.wbtn[] (the Windows look uses the same order)
enum { WS_NORMAL, WS_HOVER, WS_ACTIVE, WS_BACKDROP, WS_COUNT };

typedef struct {
    bool set;
    Color c;
} WbColor;

typedef struct {
    int left[WB_COUNT], nleft, right[WB_COUNT], nright; // button kinds, in order
    WbColor fill[WB_COUNT][WS_COUNT];  // the circle: the image's background, else the button's
    WbColor glyph[WB_COUNT][WS_COUNT]; // the symbol: the image's / button's color (transparent: only on hover...)
    bool themed;                       // the theme colours the buttons (else the Adwaita look)
    char css[1024];                    // where the colours came from ("" = none)
    bool loaded;
} WinButtons;
static WinButtons g_wb; // (main thread; the worker fills its own copy)

// --- button-layout ("appmenu:minimize,maximize,close"): before the colon the left corner, after it the right ---

static void wb_parse_layout(WinButtons *wb, const char *s) {
    wb->nleft = wb->nright = 0;
    char buf[256];
    snprintf(buf, sizeof buf, "%s", s);
    bool seen[WB_COUNT] = {0};
    char *right = strchr(buf, ':');
    if (right) *right++ = 0;
    for (int side = 0; side < 2; side++) {
        char *part = side ? right : buf;
        if (!part) continue;
        char *save = NULL;
        for (char *t = strtok_r(part, ", '\"\n", &save); t; t = strtok_r(NULL, ", '\"\n", &save)) {
            int k = !strcmp(t, "minimize") ? WB_MIN : !strcmp(t, "maximize") ? WB_MAX : !strcmp(t, "close") ? WB_CLOSE : -1;
            if (k < 0 || seen[k]) continue; // (appmenu, icon, spacer: not ours)
            seen[k] = true;
            if (side) wb->right[wb->nright++] = k;
            else wb->left[wb->nleft++] = k;
        }
    }
}

// --- colours ---

typedef struct {
    char name[64];
    char *val;
} WbDef;

#define WB_ANY WB_COUNT // a rule for every button (windowcontrols > button: no kind), under the ones for one kind
typedef struct {
    WbColor img_bg[WB_COUNT + 1][WS_COUNT], btn_bg[WB_COUNT + 1][WS_COUNT], img_fg[WB_COUNT + 1][WS_COUNT], btn_fg[WB_COUNT + 1][WS_COUNT];
} WbRules;

typedef struct { // one CSS file being read, with what it @imports (on the worker: nothing shared)
    WbRules R;
    WbDef *defs; // @define-color, in order
    int ndefs;
    int nfiles; // files read, @imports included (a bound against import loops)
} WbParse;

static int wb_hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

// A CSS colour: #rgb(a) / #rrggbb(aa), rgb() / rgba(), transparent / none, white / black, @named, alpha(c, a).
static bool wb_color(WbParse *P, const char *v, int depth, Color *out) {
    while (*v == ' ' || *v == '\t' || *v == '\n') v++;
    char s[256];
    snprintf(s, sizeof s, "%s", v);
    for (size_t l = strlen(s); l && (s[l - 1] == ' ' || s[l - 1] == '\t' || s[l - 1] == '\n'); ) s[--l] = 0;
    if (!strcmp(s, "transparent") || !strcmp(s, "none")) { *out = (Color){0, 0, 0, 0}; return true; }
    if (!strcmp(s, "white")) { *out = (Color){1, 1, 1, 1}; return true; }
    if (!strcmp(s, "black")) { *out = (Color){0, 0, 0, 1}; return true; }
    if (s[0] == '#') {
        int n = 0, d[8];
        while (n < 8 && wb_hexv(s[1 + n]) >= 0) { d[n] = wb_hexv(s[1 + n]); n++; }
        if (s[1 + n]) return false;
        if (n == 3 || n == 4) {
            *out = (Color){d[0] * 17 / 255.f, d[1] * 17 / 255.f, d[2] * 17 / 255.f, n == 4 ? d[3] * 17 / 255.f : 1};
            return true;
        }
        if (n == 6 || n == 8) {
            *out = (Color){(d[0] * 16 + d[1]) / 255.f, (d[2] * 16 + d[3]) / 255.f, (d[4] * 16 + d[5]) / 255.f,
                           n == 8 ? (d[6] * 16 + d[7]) / 255.f : 1};
            return true;
        }
        return false;
    }
    if (!strncmp(s, "rgb(", 4) || !strncmp(s, "rgba(", 5)) {
        const char *p = strchr(s, '(') + 1;
        f32 c[4] = {0, 0, 0, 1};
        for (int i = 0; i < 4; i++) {
            char *e;
            f32 x = strtof(p, &e);
            if (e == p) { if (i < 3) return false; break; }
            if (*e == '%') { x = i < 3 ? x * 2.55f : x / 100.f; e++; }
            c[i] = i < 3 ? x / 255.f : x;
            p = e;
            while (*p == ' ' || *p == ',' || *p == '/') p++;
            if (*p == ')') break;
        }
        *out = (Color){CLAMP(c[0], 0.f, 1.f), CLAMP(c[1], 0.f, 1.f), CLAMP(c[2], 0.f, 1.f), CLAMP(c[3], 0.f, 1.f)};
        return true;
    }
    if (s[0] == '@' && depth < 8) {
        for (int i = P->ndefs - 1; i >= 0; i--) // (the last definition wins)
            if (!strcmp(P->defs[i].name, s + 1)) return wb_color(P, P->defs[i].val, depth + 1, out);
        return false;
    }
    if (!strncmp(s, "alpha(", 6) && depth < 8) { // alpha(colour, factor): the colour's last top-level comma
        char *in = s + 6, *comma = NULL;
        int pd = 0;
        for (char *q = in; *q; q++) {
            if (*q == '(') pd++;
            else if (*q == ')') { if (!pd) { *q = 0; break; } pd--; }
            else if (*q == ',' && !pd) comma = q;
        }
        if (!comma) return false;
        *comma = 0;
        if (!wb_color(P, in, depth + 1, out)) return false;
        out->a *= CLAMP(strtof(comma + 1, NULL), 0.f, 1.f);
        return true;
    }
    if (!strncmp(s, "mix(", 4) && depth < 8) { // mix(c1, c2, f): c1 * (1 - f) + c2 * f, split at top-level commas
        char *in = s + 4, *c1 = NULL, *c2 = NULL;
        int pd = 0;
        for (char *q = in; *q; q++) {
            if (*q == '(') pd++;
            else if (*q == ')') { if (!pd) { *q = 0; break; } pd--; }
            else if (*q == ',' && !pd) { if (!c1) c1 = q; else if (!c2) c2 = q; }
        }
        if (!c1 || !c2) return false;
        *c1 = *c2 = 0;
        Color a, b;
        if (!wb_color(P, in, depth + 1, &a) || !wb_color(P, c1 + 1, depth + 1, &b)) return false;
        f32 f = CLAMP(strtof(c2 + 1, NULL), 0.f, 1.f);
        *out = (Color){a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f, a.a + (b.a - a.a) * f};
        return true;
    }
    return false; // (currentColor, shade(), gradients...: not a plain colour)
}

// --- the CSS: windowcontrols > button[.<kind>][:state] [> image] { background(-color): ...; color: ... } ---

static bool wb_class(const char *s, const char *cls) { // ".close" as a whole class name
    size_t n = strlen(cls);
    for (const char *p = s; (p = strstr(p, cls)); p += n) {
        char c = p[n];
        if (!(isalnum((unsigned char)c) || c == '-' || c == '_')) return true;
    }
    return false;
}

static void wb_selector(WbParse *P, const char *sel, size_t len, const char *body) {
    WbRules *R = &P->R;
    char b[1024];
    size_t o = 0;
    for (size_t i = 0; i < len && o + 1 < sizeof b; i++) { // without :not(...)
        if (!strncmp(sel + i, ":not(", 5)) {
            int pd = 0;
            for (; i < len; i++) {
                if (sel[i] == '(') pd++;
                else if (sel[i] == ')' && --pd == 0) break;
            }
            continue;
        }
        b[o++] = sel[i];
    }
    b[o] = 0;
    if (!strstr(b, "windowcontrols") || strstr(b, "menubutton") || strstr(b, "selection-mode") || strstr(b, ":disabled") ||
        strstr(b, ":checked") || strstr(b, ":focus") || strstr(b, ":dir(rtl)"))
        return;
    int kind = -1, nk = 0;
    if (wb_class(b, ".minimize")) { kind = WB_MIN; nk++; }
    if (wb_class(b, ".maximize")) { kind = WB_MAX; nk++; }
    if (wb_class(b, ".close")) { kind = WB_CLOSE; nk++; }
    if (nk > 1) return;
    if (!nk) kind = WB_ANY;
    size_t l = strlen(b);
    while (l && (b[l - 1] == ' ' || b[l - 1] == '\n' || b[l - 1] == '\t')) b[--l] = 0;
    const char *last = b;
    for (size_t i = 0; i < l; i++)
        if (b[i] == ' ' || b[i] == '>' || b[i] == '\n') last = b + i + 1;
    bool img = !strncmp(last, "image", 5);
    if (!img && !strstr(last, "button")) return; // (a label, a box...)
    bool hov = strstr(b, ":hover"), act = strstr(b, ":active"), bd = strstr(b, ":backdrop");
    if (bd && (hov || act)) return;
    int st = bd ? WS_BACKDROP : act ? WS_ACTIVE : hov ? WS_HOVER : WS_NORMAL;
    char decls[2048];
    snprintf(decls, sizeof decls, "%s", body);
    char *save = NULL;
    for (char *d = strtok_r(decls, ";", &save); d; d = strtok_r(NULL, ";", &save)) {
        char *colon = strchr(d, ':');
        if (!colon) continue;
        *colon = 0;
        char *name = d;
        while (*name == ' ' || *name == '\n' || *name == '\t') name++;
        for (size_t nl = strlen(name); nl && (name[nl - 1] == ' ' || name[nl - 1] == '\t'); ) name[--nl] = 0;
        char *val = colon + 1, *imp = strstr(val, "!important");
        if (imp) *imp = 0;
        Color c;
        bool bg = !strcmp(name, "background-color") || !strcmp(name, "background"), fg = !strcmp(name, "color");
        if ((!bg && !fg) || !wb_color(P, val, 0, &c)) continue;
        WbColor *slot = bg ? (img ? &R->img_bg[kind][st] : &R->btn_bg[kind][st]) : (img ? &R->img_fg[kind][st] : &R->btn_fg[kind][st]);
        *slot = (WbColor){true, c}; // (later rules win: same specificity within a state)
    }
}

static char *wb_read(const char *path);

// "@import url("x.css");" / "@import 'x.css';": the file, relative to the importing one's folder ("" if not a file).
static void wb_import_path(const char *s, const char *dir, char *out, size_t cap) {
    out[0] = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (!strncmp(s, "url(", 4)) s += 4;
    while (*s == ' ') s++;
    char q = *s == '"' || *s == '\'' ? *s++ : 0, name[512];
    size_t n = 0;
    while (s[n] && n + 1 < sizeof name && (q ? s[n] != q : s[n] != ')' && s[n] != ' ' && s[n] != ';')) { name[n] = s[n]; n++; }
    name[n] = 0;
    if (!n || strstr(name, "://")) return; // (resource:///..., remote: not ours to read)
    if (!strncmp(name, "file:", 5)) memmove(name, name + 5, strlen(name + 5) + 1);
    if (name[0] == '/') snprintf(out, cap, "%s", name);
    else snprintf(out, cap, "%s/%s", dir, name);
}

static void wb_parse_file(WbParse *P, const char *path, int depth);

static void wb_parse_css(WbParse *P, char *css, const char *dir, int depth) {
    for (char *p = css; (p = strstr(p, "/*")); ) { // comments out
        char *e = strstr(p + 2, "*/");
        if (!e) { *p = 0; break; }
        memset(p, ' ', (size_t)(e + 2 - p));
    }
    char *p = css;
    while (*p) {
        while (*p == ' ' || *p == '\n' || *p == '\t' || *p == '\r') p++;
        if (!*p) break;
        if (*p == '@') {
            if (!strncmp(p, "@define-color", 13)) {
                char *q = p + 13, *semi = strchr(q, ';');
                if (!semi) break;
                while (*q == ' ' || *q == '\t') q++;
                char *ne = q;
                while (ne < semi && *ne != ' ' && *ne != '\t') ne++;
                if (ne - q > 0 && ne - q < 64) {
                    P->defs = xrealloc(P->defs, (size_t)(P->ndefs + 1) * sizeof *P->defs);
                    WbDef *d = &P->defs[P->ndefs++];
                    memcpy(d->name, q, (size_t)(ne - q));
                    d->name[ne - q] = 0;
                    d->val = xmalloc((size_t)(semi - ne) + 1);
                    memcpy(d->val, ne, (size_t)(semi - ne));
                    d->val[semi - ne] = 0;
                }
                p = semi + 1;
                continue;
            }
            if (!strncmp(p, "@import", 7)) { // themes split their CSS into files (gtk.css: @import "gtk-main.css")
                char *semi = strchr(p, ';'), path[1024];
                if (!semi) break;
                *semi = 0;
                wb_import_path(p + 7, dir, path, sizeof path);
                if (path[0]) wb_parse_file(P, path, depth + 1);
                p = semi + 1;
                continue;
            }
            char *semi = strchr(p, ';'), *br = strchr(p, '{');
            if (br && (!semi || br < semi)) { // @keyframes / @media: skip the block
                int depth = 0;
                for (p = br; *p; p++) {
                    if (*p == '{') depth++;
                    else if (*p == '}' && --depth == 0) { p++; break; }
                }
            } else p = semi ? semi + 1 : p + strlen(p);
            continue;
        }
        char *br = strchr(p, '{');
        if (!br) break;
        char *end = strchr(br, '}');
        if (!end) break;
        *end = 0;
        if (memmem(p, (size_t)(br - p), "windowcontrols", 14)) {
            char *s0 = p;
            int pd = 0;
            for (char *q = p; q <= br; q++) { // selectors split at top-level commas
                if (*q == '(') pd++;
                else if (*q == ')') pd--;
                else if ((*q == ',' && !pd) || q == br) {
                    wb_selector(P, s0, (size_t)(q - s0), br + 1);
                    s0 = q + 1;
                }
            }
        }
        p = end + 1;
    }
}

static char *wb_read(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    size_t cap = 65536, n = 0, r;
    char *s = xmalloc(cap);
    while ((r = fread(s + n, 1, cap - n - 1, f)) > 0) {
        n += r;
        if (n > (16u << 20)) break; // (not a stylesheet)
        if (n + 1 >= cap) { cap *= 2; s = xrealloc(s, cap); }
    }
    fclose(f);
    s[n] = 0;
    return s;
}

// One file and (depth-first, in place) what it @imports.
static void wb_parse_file(WbParse *P, const char *path, int depth) {
    if (depth > 4 || P->nfiles >= 32) return;
    char *css = wb_read(path);
    if (!css) return;
    P->nfiles++;
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", path);
    char *sl = strrchr(dir, '/');
    if (sl) *sl = 0;
    else snprintf(dir, sizeof dir, ".");
    wb_parse_css(P, css, dir, depth);
    free(css);
}

static WbColor wb_first(const WbColor *a, const WbColor *b) { // the first one set that isn't fully transparent
    if (a->set && a->c.a > 0.01f) return *a;
    if (b->set && b->c.a > 0.01f) return *b;
    return (WbColor){0};
}

// Load one CSS file (and its imports) into wb; true if it colours the buttons.
static bool wb_load_css(WinButtons *wb, const char *path) {
    WbParse *P = xcalloc(1, sizeof *P);
    wb_parse_file(P, path, 0);
    bool any = P->nfiles > 0;
    WbRules *R = &P->R;
    memset(wb->fill, 0, sizeof wb->fill);
    memset(wb->glyph, 0, sizeof wb->glyph);
    int colored = 0;
    const int G = WB_ANY;
    for (int k = 0; any && k < WB_COUNT; k++) {
        for (int s = 0; s < WS_COUNT; s++) { // this button's rules, else those for every button
            wb->fill[k][s] = wb_first(&R->img_bg[k][s], &R->btn_bg[k][s]);
            if (!wb->fill[k][s].set) wb->fill[k][s] = wb_first(&R->img_bg[G][s], &R->btn_bg[G][s]);
            const WbColor *fg[] = {&R->img_fg[k][s], &R->img_fg[G][s], &R->btn_fg[k][s], &R->btn_fg[G][s]};
            wb->glyph[k][s] = (WbColor){0};
            for (int i = 0; i < 4 && !wb->glyph[k][s].set; i++) wb->glyph[k][s] = *fg[i]; // (transparent counts: hidden)
        }
        // unset states take after the others: hover <- normal, pressed <- hover, unfocused <- normal
        static const int from[WS_COUNT] = {-1, WS_NORMAL, WS_HOVER, WS_NORMAL};
        for (int s = 1; s < WS_COUNT; s++) {
            if (!wb->fill[k][s].set) wb->fill[k][s] = wb->fill[k][from[s]];
            if (!wb->glyph[k][s].set) wb->glyph[k][s] = wb->glyph[k][from[s]];
        }
        if (wb->fill[k][WS_NORMAL].set && wb->fill[k][WS_NORMAL].c.a > 0.5f) colored++;
    }
    // A symbol hidden at rest shows on hover and press: where the theme leaves it hidden there too (Catppuccin's
    // close button), it takes another button's colour for that state, else the dark / light one drawn for unset.
    for (int s = WS_HOVER; s <= WS_ACTIVE; s++)
        for (int k = 0; k < WB_COUNT; k++) {
            WbColor *g = &wb->glyph[k][s];
            if (!g->set || g->c.a > 0.01f) continue;
            *g = (WbColor){0};
            for (int j = 0; j < WB_COUNT && !g->set; j++)
                if (wb->glyph[j][s].set && wb->glyph[j][s].c.a > 0.01f) *g = wb->glyph[j][s];
        }
    for (int i = 0; i < P->ndefs; i++) free(P->defs[i].val);
    free(P->defs);
    free(P);
    if (colored < 2) return false; // (one coloured button is a close button made red, not a coloured set)
    snprintf(wb->css, sizeof wb->css, "%s", path);
    return true;
}

// Which CSS: the user's gtk.css (where libadwaita apps get theirs, as Nautilus here), else the GTK 4 part of the
// theme (gtk-dark.css with a dark preference). FE_GTK_CSS=<file> or "none" (tests).
static void wb_load_theme(WinButtons *wb, const char *theme, bool dark) {
    wb->themed = false;
    wb->css[0] = 0;
    const char *env = getenv("FE_GTK_CSS");
    if (env) {
        wb->themed = strcmp(env, "none") && wb_load_css(wb, env);
        return;
    }
    char path[1024], cfg[512];
    const char *x = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME") ? getenv("HOME") : "/";
    if (x && x[0] == '/') snprintf(cfg, sizeof cfg, "%s", x);
    else snprintf(cfg, sizeof cfg, "%s/.config", home);
    snprintf(path, sizeof path, "%s/gtk-4.0/gtk.css", cfg);
    if (wb_load_css(wb, path)) { wb->themed = true; return; }
    if (!theme[0]) return;
    char dirs[2048], data[512];
    const char *xd = getenv("XDG_DATA_HOME"), *dd = getenv("XDG_DATA_DIRS");
    if (xd && xd[0] == '/') snprintf(data, sizeof data, "%s", xd);
    else snprintf(data, sizeof data, "%s/.local/share", home);
    snprintf(dirs, sizeof dirs, "%s/themes:%s/.themes:%s", data, home, dd && dd[0] ? dd : "/usr/local/share:/usr/share");
    char *save = NULL;
    int n = 0;
    for (char *d = strtok_r(dirs, ":", &save); d; d = strtok_r(NULL, ":", &save), n++) {
        const char *sub = n < 2 ? "" : "/themes"; // (XDG_DATA_DIRS entries get /themes)
        for (int pass = dark ? 0 : 1; pass < 2; pass++) {
            snprintf(path, sizeof path, "%s%s/%s/gtk-4.0/%s", d, sub, theme, pass ? "gtk.css" : "gtk-dark.css");
            if (wb_load_css(wb, path)) { wb->themed = true; return; }
        }
    }
}

// One gsettings key, its quotes off; false if gsettings, the schema or the key is missing.
static bool wb_gsetting(const char *schema, const char *key, char *out, size_t cap) {
    char *const argv[] = {"gsettings", "get", (char *)schema, (char *)key, NULL};
    char buf[512];
    if (run_capture(argv, buf, sizeof buf) != 0 || buf[0] != '\'') return false;
    char *q = strchr(buf + 1, '\'');
    if (q) *q = 0;
    snprintf(out, cap, "%s", buf + 1);
    return true;
}

// The desktop's settings (button-layout, GTK theme and dark preference) and the theme's colours, into wb. Runs on a
// worker (selftests: inline, without gsettings). FE_BUTTON_LAYOUT overrides the layout (tests); without gsettings,
// Ubuntu's ":minimize,maximize,close".
static void wb_load(WinButtons *wb, bool ask_desktop) {
    char layout[256] = ":minimize,maximize,close", theme[256] = "", scheme[64] = "";
    if (ask_desktop) {
        wb_gsetting("org.gnome.desktop.wm.preferences", "button-layout", layout, sizeof layout);
        wb_gsetting("org.gnome.desktop.interface", "gtk-theme", theme, sizeof theme);
        wb_gsetting("org.gnome.desktop.interface", "color-scheme", scheme, sizeof scheme);
    }
    bool dark = strstr(scheme, "prefer-dark") != NULL;
    const char *env = getenv("FE_BUTTON_LAYOUT");
    if (env) snprintf(layout, sizeof layout, "%s", env);
    wb_parse_layout(wb, layout);
    wb_load_theme(wb, theme, dark);
    wb->loaded = true;
    if (getenv("FE_WB_DEBUG"))
        fprintf(stderr, "window buttons: layout '%s', theme '%s'%s, colours from %s\n", layout, theme, dark ? " (dark)" : "",
                wb->css[0] ? wb->css : "(none: Adwaita look)");
}

typedef struct {
    int gen;
    WinButtons wb;
} WbJob;
static int g_wb_gen; // the latest load asked for: older results are dropped

static void layout(void);

static void wb_loaded(void *arg) { // main thread
    WbJob *j = arg;
    if (j->gen == g_wb_gen) {
        g_wb = j->wb;
        layout();
        A.redraw = true;
    }
    free(j);
}

static void wb_load_job(void *arg) {
    WbJob *j = arg;
    wb_load(&j->wb, true);
    main_post(wb_loaded, j);
}

static bool wb_gnome_wanted(void) {
    int m = A.wb_style;
    const char *e = getenv("FE_WIN_BUTTONS"); // (tests, screenshots)
    if (e && !strcmp(e, "gnome")) m = WBTN_GNOME;
    else if (e && !strcmp(e, "windows")) m = WBTN_WINDOWS;
    if (m == WBTN_AUTO) return !A.selftest && desktop_listed(";GNOME;Unity;");
    return m == WBTN_GNOME;
}

// Which look, and (the GNOME one) the desktop's layout and colours: reread each time (setting changed, startup).
// The earlier ones stay until the new ones arrive.
static void wb_refresh(void) {
    A.wb_gnome = wb_gnome_wanted();
    if (!A.wb_gnome) return;
    WbJob *j = xcalloc(1, sizeof *j);
    j->gen = ++g_wb_gen;
    if (A.selftest) { // (the caller lays out)
        wb_load(&j->wb, false);
        g_wb = j->wb;
        free(j);
        return;
    }
    pool_submit(wb_load_job, j);
}

static const char *brand_label(void); // render.c

// The sidebar width the name row needs with GNOME buttons in its left corner: them, the logo and the whole name.
static f32 wb_brand_min_width(void) {
    if (!A.csd || !A.window_buttons || !A.wb_gnome || A.brand_name == BRAND_HIDDEN || !g_wb.nleft || !A.font_brand.nfaces) return 0;
    f32 d = roundf(S(g_wb.themed ? 16 : 24)), gap = roundf(S(g_wb.themed ? 6 : 10)), m = roundf(S(12));
    f32 x = m + (d + gap) * (f32)g_wb.nleft - gap + roundf(gap * 0.5f) + roundf(S(8)); // as wb_layout and draw_brand place them
    if (A.brand_logo) {
        f32 lh = roundf(S(17));
        x += roundf(lh * 624.f / 456.f) + roundf(S(8));
    }
    const char *name = brand_label();
    return ceilf(x + text_width(&A.font_brand, name, (int)strlen(name)) + S(8) + 1);
}

// Button positions. Windows: three 46 px cells at the top right. GNOME: circles in the corners the layout names,
// each clickable over its share of the strip (the outer ones out to the window's edge).
// bh: the height of the row the buttons share (the tab strip, or the toolbar with pill tabs).
static void wb_layout(f32 W, f32 bh) {
    A.r_wctl = A.r_wctl_l = (Rect){0, 0, 0, 0};
    memset(A.wbtn, 0, sizeof A.wbtn);
    memset(A.wdot, 0, sizeof A.wdot);
    if (!A.wb_gnome) {
        f32 bw = roundf(S(46));
        A.r_wctl = (Rect){W - 3 * bw, 0, 3 * bw, bh};
        for (int k = 0; k < WB_COUNT; k++) A.wbtn[k] = (Rect){A.r_wctl.x + bw * (f32)k, 0, k == 2 ? A.r_wctl.w - 2 * bw : bw, bh};
        return;
    }
    static const WinButtons ubuntu = {.right = {WB_MIN, WB_MAX, WB_CLOSE}, .nright = 3}; // (until the desktop's arrive)
    const WinButtons *wb = g_wb.loaded ? &g_wb : &ubuntu;
    f32 d = roundf(S(wb->themed ? 16 : 24)), gap = roundf(S(wb->themed ? 6 : 10)), m = roundf(S(12));
    f32 pitch = d + gap, half = roundf(gap * 0.5f);
    // no name row above the sidebar (Name: hidden), or a compact one: no room at the top left, so they all go to the right
    int right[WB_COUNT], nright = 0, nleft = A.r_brand.h > 0 && !A.side_compact ? wb->nleft : 0;
    if (!nleft) for (int i = 0; i < wb->nleft; i++) right[nright++] = wb->left[i];
    for (int i = 0; i < wb->nright && nright < WB_COUNT; i++) right[nright++] = wb->right[i];
    for (int side = 0; side < 2; side++) {
        int n = side ? nright : nleft;
        if (!n) continue;
        const int *ks = side ? right : wb->left;
        f32 cy = roundf((side ? bh : A.r_brand.h) * 0.5f); // centred in the tab bar; on the left, level with the logo
        f32 x0 = side ? W - m - pitch * (f32)n + gap : m; // first circle's left edge
        for (int i = 0; i < n; i++) {
            int k = ks[i];
            f32 x = x0 + pitch * (f32)i;
            A.wdot[k] = (Rect){x, cy - roundf(d * 0.5f), d, d};
            f32 l = (side == 0 && i == 0) ? 0 : x - half, r = (side == 1 && i == n - 1) ? W : x + d + half;
            A.wbtn[k] = (Rect){l, 0, r - l, bh};
        }
        Rect *g = side ? &A.r_wctl : &A.r_wctl_l;
        f32 gl = A.wbtn[ks[0]].x, gr = A.wbtn[ks[n - 1]].x + A.wbtn[ks[n - 1]].w;
        *g = (Rect){gl, 0, gr - gl, bh};
    }
}
