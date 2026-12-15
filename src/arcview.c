// arcview.c - Quick Look lists what an archive holds (included from app.c): its folders and files as a tree, each
// file's size, and under the name the counts and the size it unpacks to. A job on the pool reads the entries' headers
// with libarchive (nothing is extracted; a compressed tar is still read through) and hands the list to the main
// thread. Comic books (.cbz / .cbr) keep their cover picture. The wheel and Page Up / Down scroll.

#define ARV_MAX 50000          // entries listed at most ("+" after the counts beyond)
#define ARV_MAX_ALL 100000     // with the folders a zip leaves implied
#define ARV_MAX_NS 15000000000ull // reading stops after this long (a huge compressed tar: what was read so far, "+")

enum { ARV_NONE, ARV_LOADING, ARV_READY, ARV_FAILED };

typedef struct { char *path; u64 size; bool dir; u16 depth; } ArvItem;

typedef struct {
    int gen;
    char path[PATH_MAX];
    ArvItem *items;
    int n;
    bool truncated, ok;
    u64 files, dirs, total;
} ArvResult;

static atomic_int g_arv_gen; // the request in flight: a job sees it change and stops

static struct {
    int state;
    char path[PATH_MAX];
    ArvResult *res;
} g_arv;

static bool arv_wanted(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *name = slash ? slash + 1 : path;
    if (!is_archive_name(name)) return false;
    size_t n = strlen(name);
    return !(n > 4 && (!strcasecmp(name + n - 4, ".cbz") || !strcasecmp(name + n - 4, ".cbr"))); // (comics: the cover)
}

static void arv_free(ArvResult *r) {
    if (!r) return;
    for (int i = 0; i < r->n; i++) free(r->items[i].path);
    free(r->items);
    free(r);
}

// Paths in tree order: what's inside a folder right after it ('/' sorts before any other character), then by name
// ignoring case.
static int arv_cmp(const void *pa, const void *pb) {
    const unsigned char *a = (const unsigned char *)((const ArvItem *)pa)->path, *b = (const unsigned char *)((const ArvItem *)pb)->path;
    for (;; a++, b++) {
        int ca = *a == '/' ? 1 : tolower(*a), cb = *b == '/' ? 1 : tolower(*b);
        if (ca != cb || !ca) return ca - cb;
    }
}

static void arv_push(ArvResult *r, int *cap, const char *path, u64 size, bool dir) {
    if (r->n == *cap) {
        *cap = *cap ? *cap * 2 : 256;
        r->items = xrealloc(r->items, (size_t)*cap * sizeof *r->items);
    }
    r->items[r->n++] = (ArvItem){strdup(path), size, dir, 0};
}

static void arv_done(void *arg) {
    ArvResult *r = arg;
    if (r->gen != atomic_load(&g_arv_gen) || strcmp(r->path, g_arv.path)) { arv_free(r); return; }
    arv_free(g_arv.res);
    g_arv.res = r;
    g_arv.state = r->ok ? ARV_READY : ARV_FAILED;
    A.redraw = true;
}

// A member's path without empty or "." parts ("a//b", "a/./b": a/b), so no folder shows with no name.
static void arv_clean(char *m) {
    char *w = m;
    for (const char *r = m; *r;) {
        const char *e = strchr(r, '/');
        size_t n = e ? (size_t)(e - r) : strlen(r);
        if (n && !(n == 1 && r[0] == '.')) {
            if (w != m) *w++ = '/';
            memmove(w, r, n);
            w += n;
        }
        r += n + (e ? 1 : 0);
    }
    *w = 0;
}

// The paths already in the list, to add each implied folder once (exact names: "Foo" and "foo" are two folders).
typedef struct { u32 *slot; u32 cap; } ArvSet; // slot: item index + 1, 0 empty

static u32 arv_hash(const char *s, size_t n) {
    u32 h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ (u8)s[i]) * 16777619u;
    return h;
}

static bool arv_set_has(ArvSet *t, const ArvResult *r, const char *s, size_t n, u32 *at) { // at: its slot, or the free one
    u32 i = arv_hash(s, n) & (t->cap - 1);
    for (; t->slot[i]; i = (i + 1) & (t->cap - 1)) {
        const char *p = r->items[t->slot[i] - 1].path;
        if (!strncmp(p, s, n) && p[n] == 0) { *at = i; return true; }
    }
    *at = i;
    return false;
}

static void arv_job(void *arg) {
    ArvResult *r = arg;
    thread_background_priority();
    locale_t old = arc_utf8_begin();
    struct archive *a = arc_open(r->path);
    int cap = 0;
    bool cancelled = false;
    u64 t0 = now_ns();
    if (a) {
        struct archive_entry *ae;
        char m[PATH_MAX];
        int rc;
        while ((rc = arc_next(a, &ae)) == ARCHIVE_OK) {
            if (r->gen != atomic_load(&g_arv_gen)) { cancelled = true; break; } // (Quick Look moved on)
            const char *raw = archive_entry_pathname_utf8(ae);
            if (!raw) raw = archive_entry_pathname(ae);
            if (!raw || !arc_member(raw, m, sizeof m)) continue;
            arv_clean(m);
            if (!m[0]) continue;
            bool dir = archive_entry_filetype(ae) == AE_IFDIR;
            u64 size = dir || !archive_entry_size_is_set(ae) ? 0 : (u64)MAX(0, archive_entry_size(ae));
            if (r->n >= ARV_MAX || now_ns() - t0 > ARV_MAX_NS) { r->truncated = true; break; }
            arv_push(r, &cap, m, size, dir);
            archive_read_data_skip(a);
        }
        r->ok = !cancelled && (rc == ARCHIVE_EOF || r->n > 0 || r->truncated);
        archive_read_free(a);
    }
    arc_utf8_end(old);
    if (r->ok && r->n) { // the folders a zip leaves implied, then tree order with depths
        ArvSet t = {NULL, 1};
        while (t.cap < (u32)ARV_MAX_ALL * 2) t.cap <<= 1;
        t.slot = xcalloc(t.cap, sizeof *t.slot);
        u32 at;
        for (int i = 0; i < r->n; i++)
            if (!arv_set_has(&t, r, r->items[i].path, strlen(r->items[i].path), &at)) t.slot[at] = (u32)i + 1;
        int n0 = r->n;
        for (int i = 0; i < n0 && !r->truncated; i++) {
            const char *p = r->items[i].path;
            for (const char *sl = strchr(p, '/'); sl; sl = strchr(sl + 1, '/')) {
                size_t l = (size_t)(sl - p);
                if (arv_set_has(&t, r, p, l, &at)) continue;
                if (r->n >= ARV_MAX_ALL) { r->truncated = true; break; }
                char pre[PATH_MAX];
                snprintf(pre, sizeof pre, "%.*s", (int)l, p);
                arv_push(r, &cap, pre, 0, true);
                p = r->items[i].path; // (arv_push may move the list, not the strings)
                t.slot[at] = (u32)r->n;
            }
        }
        free(t.slot);
        qsort(r->items, (size_t)r->n, sizeof *r->items, arv_cmp);
        for (int i = 0; i < r->n; i++) {
            ArvItem *it = &r->items[i];
            for (const char *c = it->path; *c; c++) it->depth += *c == '/';
            if (it->dir) r->dirs++;
            else r->files++, r->total += it->size;
        }
    }
    if (cancelled) { arv_free(r); return; } // (nobody waits for it)
    main_post(arv_done, r);
}

static void *arv_thread(void *arg) { arv_job(arg); return NULL; }

static void arv_start(ArvResult *r) { // a thread of its own: a big archive mustn't hold up the pool's folder listings
    pthread_t t;
    if (!pthread_create(&t, NULL, arv_thread, r)) { pthread_setname_np(t, "fe-archive"); pthread_detach(t); }
    else pool_submit(arv_job, r);
}

static void arcv_close(void) {
    atomic_fetch_add(&g_arv_gen, 1);
    arv_free(g_arv.res);
    memset(&g_arv, 0, sizeof g_arv);
}

// Each frame Quick Look is up: follows its file. True when it shows (or is reading) the list.
static bool arcv_sync(const char *path) {
    if (!A.ql_on || !path[0] || !arv_wanted(path)) { if (g_arv.state) arcv_close(); return false; }
    if (strcmp(path, g_arv.path)) {
        arcv_close();
        snprintf(g_arv.path, sizeof g_arv.path, "%s", path);
        g_arv.state = ARV_LOADING;
        ArvResult *r = xcalloc(1, sizeof *r);
        r->gen = atomic_load(&g_arv_gen);
        snprintf(r->path, sizeof r->path, "%s", path);
        arv_start(r);
    }
    return g_arv.state == ARV_LOADING || g_arv.state == ARV_READY;
}

static bool arcv_active(void) { return A.ql_on && g_arv.state == ARV_READY && !strcmp(g_arv.path, A.pv_path); }
static bool arcv_busy(void) { return A.ql_on && g_arv.state == ARV_LOADING; }

// For the line under the name: "12 folders, 340 files, 1.2 GB unpacked".
static void arcv_info(char *out, size_t cap) {
    if (g_arv.state != ARV_READY || !g_arv.res) return;
    ArvResult *r = g_arv.res;
    char a[32], b[32], c[32];
    fmt_count(a, r->dirs);
    fmt_count(b, r->files);
    fmt_size(c, sizeof c, r->total);
    snprintf(out, cap, "  \xC2\xB7  %s folder%s, %s file%s%s  \xC2\xB7  %s unpacked", a, r->dirs == 1 ? "" : "s", b, r->files == 1 ? "" : "s",
             r->truncated ? "+" : "", c);
}

static f32 arv_row_h(void) { return roundf(A.font.line_h * 1.55f); }

static void arcv_draw(Rect b, f32 icon_x, f32 icon_y, f32 icon_s, const char *name) {
    Font *f = &A.font, *fs = &A.font_small;
    if (g_arv.state != ARV_READY || !g_arv.res) { // reading: its icon and a note
        if (!draw_icon_for_name(icon_x, icon_y, icon_s, name, false)) draw_file_icon(icon_x, icon_y, icon_s, 0x8C8F99);
        const char *t = "Reading\xE2\x80\xA6";
        draw_text(f, roundf(b.x + (b.w - text_width(f, t, (int)strlen(t))) * 0.5f), icon_y + icon_s + S(24), t, (int)strlen(t), C(COL_TEXT_DIM));
        return;
    }
    ArvResult *r = g_arv.res;
    f32 rh = arv_row_h(), is = roundf(MIN(S(18), rh * 0.8f)), ind = roundf(S(18)), sizew = roundf(text_width(fs, "000.0 MB", 8) + S(8));
    if (!r->n) {
        const char *t = "This archive is empty";
        draw_text(f, roundf(b.x + (b.w - text_width(f, t, (int)strlen(t))) * 0.5f), roundf(b.y + b.h * 0.4f), t, (int)strlen(t), C(COL_TEXT_DIM));
        return;
    }
    int total = (int)ceilf((f32)r->n * rh);
    A.ql_total = total, A.ql_vis = (int)b.h;
    A.ql_scroll = CLAMP(A.ql_scroll, 0.f, (f32)MAX(0, total - (int)b.h));
    int first = MAX(0, (int)(A.ql_scroll / rh));
    for (int i = first; i < r->n; i++) {
        f32 y = roundf(b.y + (f32)i * rh - A.ql_scroll);
        if (y > b.y + b.h) break;
        ArvItem *it = &r->items[i];
        const char *nm = strrchr(it->path, '/');
        nm = nm ? nm + 1 : it->path;
        if (i & 1) draw_rect(b.x - S(6), y, b.w + S(12), rh, CA(COL_TEXT, 0.025f));
        f32 x = b.x + (f32)it->depth * ind, iy = roundf(y + (rh - is) * 0.5f);
        if (it->dir) draw_dir_icon(x, iy, is, nm, false);
        else if (!draw_icon_for_name(x, iy, is, nm, false)) draw_file_icon(x, iy, is, 0x8C8F99);
        x += is + S(8);
        f32 nw = b.x + b.w - sizew - S(12) - x;
        draw_text_fit(f, x, text_y(f, y, rh), nw, nm, (int)strlen(nm), C(it->dir ? COL_TEXT_STRONG : COL_TEXT), 0);
        if (!it->dir) {
            char sz[32];
            fmt_size(sz, sizeof sz, it->size);
            draw_text(fs, roundf(b.x + b.w - text_width(fs, sz, (int)strlen(sz))), text_y(fs, y, rh), sz, (int)strlen(sz), C(COL_TEXT_DIM));
        }
    }
}

static bool arcv_wheel(f32 wy) {
    if (!arcv_active() || !wy) return false;
    glide_by(&A.ql_scroll, -wy * arv_row_h() * 3, (f32)MAX(0, A.ql_total - A.ql_vis));
    return true;
}

static bool arcv_key(SDL_KeyboardEvent *k) {
    if (!arcv_active()) return false;
    f32 page = (f32)MAX(1, A.ql_vis) * 0.9f, lim = (f32)MAX(0, A.ql_total - A.ql_vis);
    switch (k->key) {
    case SDLK_PAGEUP: glide_by(&A.ql_scroll, -page, lim); return true;
    case SDLK_PAGEDOWN: glide_by(&A.ql_scroll, page, lim); return true;
    default: return false;
    }
}
