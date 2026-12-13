// pdfview.c - Quick Look's PDF viewer (included from app.c): the pages one under another, drawn by Poppler
// (poppler-glib + cairo, loaded at run time: nothing to build against; without them, or for a PDF Poppler can't open,
// Quick Look shows the thumbnail as before). A thread of ours owns the document (Poppler's aren't thread-safe) and
// draws one page at a time at the pixels it's shown at; the main thread keeps a few of them as textures and shows
// the nearest one scaled while a sharper one is drawn. Page Up / Down scroll, Ctrl+Page Up / Down a page, + / - zoom,
// 0 fits the page; the bar at the bottom does the same, and a click on the page number takes one typed.

enum { PDV_NONE, PDV_OPENING, PDV_READY, PDV_FAILED };
enum { PDV_FIT_PAGE, PDV_FIT_WIDTH, PDV_FIT_NONE };
#define PDV_CACHE 6
#define PDV_NSTEPS ((int)(sizeof g_pdv_steps / sizeof g_pdv_steps[0]))

static struct { // the library (main thread loads it; the worker calls it)
    int loaded; // 0 not tried, 1 there, -1 missing
    void *(*doc_new)(const char *uri, const char *password, void **error);
    int (*n_pages)(void *doc);
    void *(*get_page)(void *doc, int index);
    void (*page_size)(void *page, double *w, double *h);
    void (*page_render)(void *page, void *cr);
    void *(*surf_create)(int format, int w, int h);
    int (*surf_status)(void *surf);
    void (*surf_flush)(void *surf);
    unsigned char *(*surf_data)(void *surf);
    int (*surf_stride)(void *surf);
    void (*surf_destroy)(void *surf);
    void *(*cr_create)(void *surf);
    void (*cr_scale)(void *cr, double sx, double sy);
    void (*cr_rgb)(void *cr, double r, double g, double b);
    void (*cr_paint)(void *cr);
    void (*cr_destroy)(void *cr);
    void (*unref)(void *obj);
    void (*err_free)(void *err);
} g_pdl;

static struct { // main -> worker (under mtx): the file to open, the page to draw
    pthread_mutex_t mtx;
    pthread_cond_t cv;
    bool started, broken;  // broken: its thread couldn't be started (PDFs then show their thumbnail)
    bool quit, gone;       // at exit: the worker lets go of the document and stops (gone: it has)
    bool open_req;
    char path[PATH_MAX]; // "" closes the document
    u32 gen;
    bool job;
    u32 job_gen;
    int job_page;
    f32 job_scale;
} g_pdw = {.mtx = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER};

typedef struct { // worker -> main (main_post)
    bool rendered; // else: the document opened (or didn't)
    u32 gen;
    int n, err;    // pages; err: 0, 1 password-protected, 2 can't open
    f32 *sizes;    // n * (w, h) in points
    int page, w, h;
    f32 scale;
    u8 *px;        // w * h ARGB8888 (cairo's ARGB32), NULL: couldn't draw it
} PdvMsg;

static struct { // the main thread's viewer
    int state;
    u32 gen;
    char path[PATH_MAX];
    i64 mtime;                // the file's, when opened (a change opens it again)
    int n, err;
    f32 *sizes;               // page sizes in points (w, h)
    f32 *failed;              // per page: the scale it couldn't be drawn at (0: none), so it isn't asked for again
    f32 *ys;                  // each page's top at the current zoom, in pixels (n + 1: the end)
    f32 ppt;                  // pixels per point shown
    int fit;                  // PDV_FIT_*
    f32 zoom;                 // 1 = 100% (96 dpi at the app's scale) when not fitted
    f32 sx;                   // horizontal scroll (pixels), when a page is wider than the view
    int anchor_page;          // keep this point of the document in the middle across a zoom (-1: none)
    f32 anchor_frac;
    int jump_page;            // scroll to this page's top on the next frame (-1: none)
    struct { int page; f32 scale; SDL_Texture *tex; int w, h; } cache[PDV_CACHE];
    bool inflight;            // a page is being drawn
    bool missing;             // a page on screen isn't drawn at its size yet (screenshots wait)
    int cur_page;             // the page in view (0-based)
    Rect r_view, r_prev, r_next, r_num, r_out, r_in, r_fitw, r_fitp;
    bool editing;             // typing a page number
    char edit[8];
    bool pan;                 // dragging the page
    f32 pan_x, pan_y, pan_sx, pan_sy;
    bool shot_done;           // FE_SHOT_PDF applied
} g_pdv = {.anchor_page = -1, .jump_page = -1};

static bool pdfv_lib(void) {
    if (g_pdl.loaded) return g_pdl.loaded > 0;
    g_pdl.loaded = -1;
    void *pg = dlopen("libpoppler-glib.so.8", RTLD_NOW | RTLD_LOCAL);
    void *ca = pg ? dlopen("libcairo.so.2", RTLD_NOW | RTLD_LOCAL) : NULL;
    void *go = pg ? dlopen("libgobject-2.0.so.0", RTLD_NOW | RTLD_LOCAL) : NULL;
    void *gl = pg ? dlopen("libglib-2.0.so.0", RTLD_NOW | RTLD_LOCAL) : NULL;
    if (!pg || !ca || !go || !gl) return false;
    *(void **)&g_pdl.doc_new = dlsym(pg, "poppler_document_new_from_file");
    *(void **)&g_pdl.n_pages = dlsym(pg, "poppler_document_get_n_pages");
    *(void **)&g_pdl.get_page = dlsym(pg, "poppler_document_get_page");
    *(void **)&g_pdl.page_size = dlsym(pg, "poppler_page_get_size");
    *(void **)&g_pdl.page_render = dlsym(pg, "poppler_page_render");
    *(void **)&g_pdl.surf_create = dlsym(ca, "cairo_image_surface_create");
    *(void **)&g_pdl.surf_status = dlsym(ca, "cairo_surface_status");
    *(void **)&g_pdl.surf_flush = dlsym(ca, "cairo_surface_flush");
    *(void **)&g_pdl.surf_data = dlsym(ca, "cairo_image_surface_get_data");
    *(void **)&g_pdl.surf_stride = dlsym(ca, "cairo_image_surface_get_stride");
    *(void **)&g_pdl.surf_destroy = dlsym(ca, "cairo_surface_destroy");
    *(void **)&g_pdl.cr_create = dlsym(ca, "cairo_create");
    *(void **)&g_pdl.cr_scale = dlsym(ca, "cairo_scale");
    *(void **)&g_pdl.cr_rgb = dlsym(ca, "cairo_set_source_rgb");
    *(void **)&g_pdl.cr_paint = dlsym(ca, "cairo_paint");
    *(void **)&g_pdl.cr_destroy = dlsym(ca, "cairo_destroy");
    *(void **)&g_pdl.unref = dlsym(go, "g_object_unref");
    *(void **)&g_pdl.err_free = dlsym(gl, "g_error_free");
    void **f = (void **)&g_pdl.doc_new;
    for (size_t i = 0; i < (sizeof g_pdl - offsetof(__typeof__(g_pdl), doc_new)) / sizeof(void *); i++)
        if (!f[i]) return false;
    g_pdl.loaded = 1;
    return true;
}

// --- the worker -------------------------------------------------------------------------------------------------

static void pdv_done(void *arg);

static u8 *pdv_render(void *doc, int index, f32 scale, int *ow, int *oh) {
    void *page = g_pdl.get_page(doc, index);
    if (!page) return NULL;
    double pw = 0, ph = 0;
    g_pdl.page_size(page, &pw, &ph);
    int w = MAX(1, (int)lround(pw * scale)), h = MAX(1, (int)lround(ph * scale));
    u8 *px = NULL;
    void *surf = g_pdl.surf_create(0 /* CAIRO_FORMAT_ARGB32 */, w, h);
    if (surf && g_pdl.surf_status(surf) == 0) {
        void *cr = g_pdl.cr_create(surf);
        g_pdl.cr_rgb(cr, 1, 1, 1); // paper: a page without a background would be dark text on the dark card
        g_pdl.cr_paint(cr);
        g_pdl.cr_scale(cr, scale, scale);
        g_pdl.page_render(page, cr);
        g_pdl.cr_destroy(cr);
        g_pdl.surf_flush(surf);
        const u8 *src = g_pdl.surf_data(surf);
        int stride = g_pdl.surf_stride(surf);
        if (src && (px = malloc((size_t)w * (size_t)h * 4))) {
            for (int y = 0; y < h; y++) memcpy(px + (size_t)y * (size_t)w * 4, src + (size_t)y * (size_t)stride, (size_t)w * 4);
            *ow = w, *oh = h;
        }
    }
    if (surf) g_pdl.surf_destroy(surf);
    g_pdl.unref(page);
    return px;
}

static void *pdv_thread(void *arg) {
    (void)arg;
    thread_background_priority();
    void *doc = NULL;
    u32 doc_gen = 0;
    for (;;) {
        pthread_mutex_lock(&g_pdw.mtx);
        while (!g_pdw.open_req && !g_pdw.job && !g_pdw.quit) pthread_cond_wait(&g_pdw.cv, &g_pdw.mtx);
        if (g_pdw.quit) {
            pthread_mutex_unlock(&g_pdw.mtx);
            if (doc) g_pdl.unref(doc);
            pthread_mutex_lock(&g_pdw.mtx);
            g_pdw.gone = true;
            pthread_cond_broadcast(&g_pdw.cv);
            pthread_mutex_unlock(&g_pdw.mtx);
            return NULL;
        }
        bool open_req = g_pdw.open_req, job = g_pdw.job;
        char path[PATH_MAX];
        snprintf(path, sizeof path, "%s", g_pdw.path);
        u32 gen = g_pdw.gen, job_gen = g_pdw.job_gen;
        int page = g_pdw.job_page;
        f32 scale = g_pdw.job_scale;
        g_pdw.open_req = g_pdw.job = false;
        pthread_mutex_unlock(&g_pdw.mtx);
        if (open_req) {
            if (doc) g_pdl.unref(doc);
            doc = NULL;
            doc_gen = gen;
            if (path[0]) {
                PdvMsg *m = xcalloc(1, sizeof *m);
                m->gen = gen;
                char enc[PATH_MAX * 3], uri[PATH_MAX * 3 + 8];
                url_encode_path(path, enc, sizeof enc);
                snprintf(uri, sizeof uri, "file://%s", enc);
                void *err = NULL;
                doc = g_pdl.doc_new(uri, NULL, &err);
                if (!doc) {
                    m->err = err && ((int *)err)[1] == 1 ? 1 : 2; // GError.code: POPPLER_ERROR_ENCRYPTED
                    if (err) g_pdl.err_free(err);
                } else {
                    m->n = MAX(0, g_pdl.n_pages(doc));
                    m->sizes = xmalloc((size_t)MAX(1, m->n) * 2 * sizeof(f32));
                    for (int i = 0; i < m->n; i++) {
                        double w = 612, h = 792; // (US Letter, for a page that won't load)
                        void *pg = g_pdl.get_page(doc, i);
                        if (pg) { g_pdl.page_size(pg, &w, &h); g_pdl.unref(pg); }
                        m->sizes[i * 2] = (f32)MAX(1.0, w), m->sizes[i * 2 + 1] = (f32)MAX(1.0, h);
                    }
                    if (!m->n) m->err = 2;
                }
                main_post(pdv_done, m);
            }
        }
        if (job) {
            PdvMsg *m = xcalloc(1, sizeof *m);
            m->rendered = true;
            m->gen = job_gen, m->page = page, m->scale = scale;
            if (doc && job_gen == doc_gen) m->px = pdv_render(doc, page, scale, &m->w, &m->h);
            main_post(pdv_done, m);
        }
    }
    return NULL;
}

static void pdv_send(bool open, const char *path, bool job, int page, f32 scale) {
    pthread_mutex_lock(&g_pdw.mtx);
    if (!g_pdw.started && !g_pdw.broken) {
        pthread_t t;
        if (!pthread_create(&t, NULL, pdv_thread, NULL)) {
            g_pdw.started = true;
            pthread_setname_np(t, "fe-pdf");
            pthread_detach(t);
        } else g_pdw.broken = true;
    }
    if (open) {
        g_pdw.open_req = true;
        g_pdw.gen = g_pdv.gen;
        snprintf(g_pdw.path, sizeof g_pdw.path, "%s", path);
    }
    if (job) {
        g_pdw.job = true;
        g_pdw.job_gen = g_pdv.gen, g_pdw.job_page = page, g_pdw.job_scale = scale;
    }
    pthread_cond_signal(&g_pdw.cv);
    pthread_mutex_unlock(&g_pdw.mtx);
}

static void pdfv_shutdown(void) { // at exit: the worker closes the document (it waits for a page being drawn, a moment at most)
    pthread_mutex_lock(&g_pdw.mtx);
    if (g_pdw.started) {
        g_pdw.quit = true;
        pthread_cond_broadcast(&g_pdw.cv);
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += 2;
        while (!g_pdw.gone && pthread_cond_timedwait(&g_pdw.cv, &g_pdw.mtx, &ts) == 0) {}
    }
    pthread_mutex_unlock(&g_pdw.mtx);
}

// --- the main thread --------------------------------------------------------------------------------------------

static void pdv_cache_clear(void) {
    for (int i = 0; i < PDV_CACHE; i++) {
        if (g_pdv.cache[i].tex) SDL_DestroyTexture(g_pdv.cache[i].tex);
        g_pdv.cache[i].tex = NULL;
    }
}

static void pdfv_close(void) {
    if (g_pdv.state == PDV_NONE) return;
    pdv_cache_clear();
    free(g_pdv.sizes);
    free(g_pdv.ys);
    free(g_pdv.failed);
    g_pdv.sizes = NULL, g_pdv.ys = NULL, g_pdv.failed = NULL;
    g_pdv.state = PDV_NONE;
    g_pdv.path[0] = 0;
    g_pdv.gen++;
    g_pdv.inflight = g_pdv.missing = g_pdv.editing = g_pdv.pan = false;
    pdv_send(true, "", false, 0, 0); // (the worker lets go of the file)
}

static void pdv_done(void *arg) {
    PdvMsg *m = arg;
    if (m->gen != g_pdv.gen || g_pdv.state == PDV_NONE) { free(m->sizes); free(m->px); free(m); return; }
    if (!m->rendered) {
        g_pdv.state = m->err ? PDV_FAILED : PDV_READY;
        g_pdv.err = m->err;
        g_pdv.n = m->n;
        g_pdv.sizes = m->sizes;
        g_pdv.ys = xcalloc((size_t)m->n + 1, sizeof(f32));
        g_pdv.failed = xcalloc((size_t)m->n + 1, sizeof(f32));
        m->sizes = NULL;
    } else {
        g_pdv.inflight = false;
        bool ok = false;
        if (m->px) { // into the slot of the page farthest from the one in view
            int slot = 0;
            for (int i = 0, far = -1; i < PDV_CACHE; i++) {
                int d = g_pdv.cache[i].tex ? abs(g_pdv.cache[i].page - g_pdv.cur_page) : INT_MAX;
                if (d > far) far = d, slot = i;
            }
            if (g_pdv.cache[slot].tex) SDL_DestroyTexture(g_pdv.cache[slot].tex);
            SDL_Texture *t = SDL_CreateTexture(A.ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, m->w, m->h);
            if (t) {
                SDL_UpdateTexture(t, NULL, m->px, m->w * 4);
                SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);
                SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
            }
            g_pdv.cache[slot].tex = t;
            g_pdv.cache[slot].page = m->page, g_pdv.cache[slot].scale = m->scale;
            g_pdv.cache[slot].w = m->w, g_pdv.cache[slot].h = m->h;
            ok = t != NULL;
        }
        if (!ok && g_pdv.failed && m->page >= 0 && m->page < g_pdv.n) g_pdv.failed[m->page] = m->scale; // (not asked for again at this size)
    }
    free(m->sizes);
    free(m->px);
    free(m);
    A.redraw = true;
}

static bool pdv_is_pdf(const char *path) {
    const char *dot = strrchr(path, '.');
    return dot && !strchr(dot, '/') && !strcasecmp(dot, ".pdf");
}

// Each frame Quick Look is up: the viewer follows its file. True when the viewer shows it (opening or open).
static bool pdfv_sync(const char *path, i64 mtime) {
    if (!A.ql_on || !path[0] || !pdv_is_pdf(path) || g_pdw.broken || !pdfv_lib()) { pdfv_close(); return false; }
    bool changed = mtime && g_pdv.mtime && mtime != g_pdv.mtime; // (edited while shown: opened again; 0: not known yet)
    if (!strcmp(path, g_pdv.path) && !g_pdv.mtime) g_pdv.mtime = mtime;
    if (strcmp(path, g_pdv.path) || changed) {
        pdfv_close();
        snprintf(g_pdv.path, sizeof g_pdv.path, "%s", path);
        g_pdv.mtime = mtime;
        g_pdv.state = PDV_OPENING;
        g_pdv.fit = PDV_FIT_PAGE, g_pdv.zoom = 1, g_pdv.sx = 0;
        g_pdv.anchor_page = g_pdv.jump_page = -1;
        g_pdv.cur_page = 0;
        g_pdv.shot_done = false;
        A.ql_scroll = 0;
        pdv_send(true, path, false, 0, 0);
    }
    return g_pdv.state == PDV_OPENING || g_pdv.state == PDV_READY;
}

static bool pdfv_active(void) { return A.ql_on && (g_pdv.state == PDV_OPENING || g_pdv.state == PDV_READY) && !strcmp(g_pdv.path, A.pv_want); }
static bool pdfv_busy(void) { return pdfv_active() && (g_pdv.state == PDV_OPENING || g_pdv.inflight || g_pdv.missing); }
static int pdfv_pages(void) { return g_pdv.state == PDV_READY ? g_pdv.n : 0; }

static const f32 g_pdv_steps[] = {0.25f, 0.33f, 0.5f, 0.67f, 0.75f, 0.9f, 1, 1.1f, 1.25f, 1.5f, 1.75f, 2, 2.5f, 3, 4, 5, 6, 8};
#define PDV_PT (96.f / 72.f) // 100%: a point is 1/72 inch, shown at 96 dpi (times the app's scale)

static void pdv_anchor(void) { // remember the point in the middle of the view, to keep it there across a zoom
    if (g_pdv.state != PDV_READY || g_pdv.r_view.h <= 0) return;
    f32 mid = A.ql_scroll + g_pdv.r_view.h * 0.5f;
    int p = 0;
    while (p + 1 < g_pdv.n && g_pdv.ys[p + 1] <= mid) p++;
    f32 h = g_pdv.sizes[p * 2 + 1] * g_pdv.ppt;
    g_pdv.anchor_page = p;
    g_pdv.anchor_frac = h > 0 ? (mid - g_pdv.ys[p]) / h : 0;
}

static void pdv_zoom_to(f32 z, int fit) {
    pdv_anchor();
    g_pdv.fit = fit;
    if (fit == PDV_FIT_NONE) g_pdv.zoom = CLAMP(z, g_pdv_steps[0], g_pdv_steps[PDV_NSTEPS - 1]);
    A.redraw = true;
}

static void pdv_zoom_step(int dir) {
    f32 z = g_pdv.ppt / (S(1) * PDV_PT); // (a fitted zoom steps from what it shows)
    f32 to = z;
    if (dir > 0) { for (int i = 0; i < PDV_NSTEPS; i++) if (g_pdv_steps[i] > z * 1.01f) { to = g_pdv_steps[i]; break; } }
    else for (int i = PDV_NSTEPS; i-- > 0;) if (g_pdv_steps[i] < z * 0.99f) { to = g_pdv_steps[i]; break; }
    pdv_zoom_to(to, PDV_FIT_NONE);
}

static void pdv_go_page(int p) {
    if (g_pdv.state != PDV_READY) return;
    g_pdv.jump_page = CLAMP(p, 0, g_pdv.n - 1);
    g_pdv.editing = false;
    A.redraw = true;
}

// Layout at the view's width: pixels per point, each page's top. The gap between pages and round the document.
static f32 pdv_gap(void) { return roundf(S(14)); }

static void pdv_layout(f32 vw, f32 vh) {
    f32 gap = pdv_gap(), maxw = 1, maxh = 1;
    for (int i = 0; i < g_pdv.n; i++) maxw = MAX(maxw, g_pdv.sizes[i * 2]), maxh = MAX(maxh, g_pdv.sizes[i * 2 + 1]);
    f32 fw = (vw - gap * 2) / maxw, fp = MIN(fw, (vh - gap * 2) / maxh);
    g_pdv.ppt = g_pdv.fit == PDV_FIT_WIDTH ? fw : g_pdv.fit == PDV_FIT_PAGE ? fp : g_pdv.zoom * S(1) * PDV_PT;
    g_pdv.ppt = MAX(g_pdv.ppt, 0.01f);
    f32 y = gap;
    for (int i = 0; i < g_pdv.n; i++) { g_pdv.ys[i] = roundf(y); y += roundf(g_pdv.sizes[i * 2 + 1] * g_pdv.ppt) + gap; }
    g_pdv.ys[g_pdv.n] = y;
}

static int pdv_max_tex(void) {
    static int m;
    if (!m) m = (int)SDL_GetNumberProperty(SDL_GetRendererProperties(A.ren), SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 4096);
    return MAX(1024, m);
}

// The scale a page is drawn at: its pixels on screen, within the largest texture and a pixel budget (beyond that,
// at high zoom, it's shown scaled up).
static f32 pdv_page_scale(int p) {
    f32 w = g_pdv.sizes[p * 2], h = g_pdv.sizes[p * 2 + 1], s = g_pdv.ppt;
    f32 lim = (f32)pdv_max_tex();
    s = MIN(s, MIN(lim / w, lim / h));
    f32 budget = 12e6f; // pixels (48 MB of texture: an A4 page at 300 dpi fits)
    if (w * h * s * s > budget) s = sqrtf(budget / (w * h));
    return s;
}

static int pdv_find(int p, f32 scale, bool exact) { // the cached page (exact: at this scale), -1 if none
    int best = -1;
    f32 bd = 1e9f;
    for (int i = 0; i < PDV_CACHE; i++) {
        if (!g_pdv.cache[i].tex || g_pdv.cache[i].page != p) continue;
        f32 d = fabsf(g_pdv.cache[i].scale - scale) / scale;
        if (exact && d > 0.01f) continue;
        if (d < bd) bd = d, best = i;
    }
    return best;
}

static bool pdv_failed(int p, f32 scale) { // couldn't be drawn at (about) this scale
    f32 f = g_pdv.failed ? g_pdv.failed[p] : 0;
    return f > 0 && fabsf(f - scale) / scale <= 0.01f;
}

static bool pdv_button(Rect r, const char *label, int ui, bool primary, bool enabled) {
    bool hv = hand_if(enabled && A.mouse_in && in_rect(r, A.mx, A.my));
    u32 col = primary ? (hv ? COL_ACCENT_HOVER : COL_ACCENT) : (hv ? COL_CONTROL_HOVER : COL_CONTROL);
    draw_rrect(r.x, r.y, r.w, r.h, S(6), C(col));
    Color tc = C(!enabled ? COL_TEXT_FAINT : primary ? COL_ON_ACCENT : COL_TEXT);
    if (ui >= 0) draw_ui_icon(ui, roundf(r.x + (r.w - S(14)) * 0.5f), roundf(r.y + (r.h - S(14)) * 0.5f), roundf(S(14)), tc);
    else {
        Font *f = &A.font_small;
        draw_text(f, roundf(r.x + (r.w - text_width(f, label, (int)strlen(label))) * 0.5f), text_y(f, r.y, r.h), label, (int)strlen(label), tc);
    }
    return hv;
}

// The pages and the bar under them, in Quick Look's body b (the card's text area).
static void pdfv_draw(Rect b) {
    Font *fs = &A.font_small;
    f32 bh = roundf(S(44)), sbw = roundf(S(10));
    Rect v = {b.x, b.y, b.w, b.h - bh};
    g_pdv.r_view = v;
    A.r_ql_track = A.r_ql_thumb = (Rect){0};
    g_pdv.missing = false;
    if (g_pdv.state != PDV_READY) {
        const char *t = "Loading\xE2\x80\xA6";
        draw_text(&A.font, roundf(v.x + (v.w - text_width(&A.font, t, (int)strlen(t))) * 0.5f), roundf(v.y + v.h * 0.4f), t, (int)strlen(t), C(COL_TEXT_DIM));
        g_pdv.r_prev = g_pdv.r_next = g_pdv.r_num = g_pdv.r_out = g_pdv.r_in = g_pdv.r_fitw = g_pdv.r_fitp = (Rect){0};
        return;
    }
    if (!g_pdv.shot_done) { // visual checks: FE_SHOT_PDF="page,zoom%" (zoom 0 or none: fitted)
        g_pdv.shot_done = true;
        const char *s = A.screenshot ? getenv("FE_SHOT_PDF") : NULL;
        if (s) {
            int pg = atoi(s);
            const char *c = strchr(s, ',');
            if (c && atoi(c + 1) > 0) g_pdv.fit = PDV_FIT_NONE, g_pdv.zoom = (f32)atoi(c + 1) / 100.f;
            if (pg > 1) g_pdv.jump_page = MIN(pg, g_pdv.n) - 1;
        }
    }
    pdv_layout(v.w - sbw - S(8), v.h);
    f32 total = g_pdv.ys[g_pdv.n];
    if (g_pdv.anchor_page >= 0) { // keep the middle where it was (a zoom)
        int p = g_pdv.anchor_page;
        A.ql_scroll = g_pdv.ys[p] + g_pdv.anchor_frac * g_pdv.sizes[p * 2 + 1] * g_pdv.ppt - v.h * 0.5f;
        g_pdv.anchor_page = -1;
    }
    if (g_pdv.jump_page >= 0) { A.ql_scroll = g_pdv.ys[g_pdv.jump_page] - pdv_gap(); g_pdv.jump_page = -1; }
    A.ql_total = (int)total, A.ql_vis = (int)v.h; // (in pixels: the scrollbar and its drag work the same)
    A.ql_scroll = CLAMP(A.ql_scroll, 0.f, MAX(0.f, total - v.h));
    f32 maxw = 0;
    for (int i = 0; i < g_pdv.n; i++) maxw = MAX(maxw, roundf(g_pdv.sizes[i * 2] * g_pdv.ppt));
    f32 cw = v.w - sbw - S(8), wide = maxw + pdv_gap() * 2;
    g_pdv.sx = CLAMP(g_pdv.sx, 0.f, MAX(0.f, wide - cw));

    // the pages on screen: the sharpest drawing there is, the missing one asked for (one at a time)
    f32 top = A.ql_scroll;
    int first = 0;
    while (first + 1 < g_pdv.n && g_pdv.ys[first + 1] <= top) first++;
    int cur = first;
    while (cur + 1 < g_pdv.n && g_pdv.ys[cur + 1] <= top + v.h * 0.3f) cur++;
    g_pdv.cur_page = cur;
    ClipSave cs = draw_clip_push((SDL_Rect){(int)v.x, (int)v.y, (int)(cw + S(4)), (int)v.h});
    int want = -1, last = first;
    for (int p = first; p < g_pdv.n && g_pdv.ys[p] < top + v.h; p++) {
        f32 pw = roundf(g_pdv.sizes[p * 2] * g_pdv.ppt), ph = roundf(g_pdv.sizes[p * 2 + 1] * g_pdv.ppt);
        f32 px = wide <= cw ? roundf(v.x + (cw - pw) * 0.5f) : roundf(v.x + pdv_gap() - g_pdv.sx + (maxw - pw) * 0.5f);
        f32 py = roundf(v.y + g_pdv.ys[p] - top);
        draw_rect(px + S(1), py + S(2), pw, ph, CA(0x000000, 0.25f)); // (a shadow)
        f32 sc = pdv_page_scale(p);
        int k = pdv_find(p, sc, true);
        last = p;
        if (k < 0) {
            if (!pdv_failed(p, sc)) { if (want < 0) want = p; g_pdv.missing = true; } // (one that couldn't be drawn: as it is)
            k = pdv_find(p, sc, false);
        }
        if (k >= 0) {
            draw_flush();
            SDL_RenderTexture(A.ren, g_pdv.cache[k].tex, NULL, &(SDL_FRect){px, py, pw, ph});
        } else draw_rect(px, py, pw, ph, (Color){1, 1, 1, 1});
    }
    if (want < 0) // then the pages just after and before the view, so turning a page shows at once
        for (int p2 = 0; p2 < 2 && want < 0; p2++) {
            int p = p2 ? first - 1 : last + 1;
            if (p >= 0 && p < g_pdv.n && pdv_find(p, pdv_page_scale(p), true) < 0 && !pdv_failed(p, pdv_page_scale(p))) want = p;
        }
    if (want >= 0 && !g_pdv.inflight) {
        g_pdv.inflight = true;
        pdv_send(false, NULL, true, want, pdv_page_scale(want));
    }
    draw_clip_pop(cs);

    if (total > v.h) { // the scrollbar (as for a text: drag the thumb, click beside it to page)
        Rect tr = {v.x + v.w - sbw, v.y, sbw, v.h};
        f32 th = MAX(roundf(S(32)), tr.h * v.h / total), ty0 = tr.y + (tr.h - th) * (A.ql_scroll / (total - v.h));
        A.r_ql_track = tr;
        A.r_ql_thumb = (Rect){tr.x, roundf(ty0), sbw, th};
        bool hot = A.ql_drag || (A.mouse_in && in_rect(tr, A.mx, A.my));
        draw_rrect(tr.x + sbw * 0.25f, tr.y, sbw * 0.5f, tr.h, sbw * 0.25f, CA(COL_TEXT, 0.05f));
        draw_rrect(tr.x + (hot ? 0 : sbw * 0.2f), A.r_ql_thumb.y, hot ? sbw : sbw * 0.6f, th, S(4), C(hot ? COL_SCROLL_HOVER : COL_SCROLL));
    }

    // the bar: < page / n >   - zoom +   Fit width  Fit page
    draw_rect(b.x - S(18), v.y + v.h, b.w + S(36), 1, C(COL_BORDER));
    f32 h = roundf(S(28)), y = roundf(v.y + v.h + (bh - h) * 0.5f + S(4)), g = roundf(S(6));
    char num[32], of[32], zl[16];
    if (g_pdv.editing) snprintf(num, sizeof num, "%s", g_pdv.edit);
    else snprintf(num, sizeof num, "%d", cur + 1);
    snprintf(of, sizeof of, "of %d", g_pdv.n);
    snprintf(zl, sizeof zl, "%d%%", (int)lroundf(g_pdv.ppt / (S(1) * PDV_PT) * 100.f));
    f32 numw = roundf(MAX(text_width(fs, "0000", 4), text_width(fs, num, (int)strlen(num))) + S(16));
    f32 ofw = roundf(text_width(fs, of, (int)strlen(of)));
    f32 zw = roundf(text_width(fs, "8000%", 5));
    const char *fwl = "Fit width", *fpl = "Fit page";
    f32 fww = roundf(text_width(fs, fwl, (int)strlen(fwl)) + S(20)), fpw = roundf(text_width(fs, fpl, (int)strlen(fpl)) + S(20));
    f32 all = h + g + numw + g + ofw + g + h + S(28) + h + g + zw + g + h + S(28) + fww + g + fpw;
    f32 x = roundf(b.x + (b.w - all) * 0.5f);
    g_pdv.r_prev = (Rect){x, y, h, h};
    pdv_button(g_pdv.r_prev, NULL, UI_ARROW_LEFT, false, cur > 0);
    x += h + g;
    g_pdv.r_num = (Rect){x, y, numw, h};
    bool nh = hand_if(A.mouse_in && in_rect(g_pdv.r_num, A.mx, A.my));
    draw_rrect(x, y, numw, h, S(6), C(g_pdv.editing ? COL_FIELD_HOVER : nh ? COL_CONTROL_HOVER : COL_FIELD));
    if (g_pdv.editing) draw_rrect_outline(x, y, numw, h, S(6), 1, C(COL_ACCENT));
    draw_text(fs, roundf(x + (numw - text_width(fs, num, (int)strlen(num))) * 0.5f), text_y(fs, y, h), num, (int)strlen(num), C(COL_TEXT));
    x += numw + g;
    draw_text(fs, x, text_y(fs, y, h), of, (int)strlen(of), C(COL_TEXT_DIM));
    x += ofw + g;
    g_pdv.r_next = (Rect){x, y, h, h};
    pdv_button(g_pdv.r_next, NULL, UI_ARROW_RIGHT, false, cur < g_pdv.n - 1);
    x += h + S(28);
    g_pdv.r_out = (Rect){x, y, h, h};
    pdv_button(g_pdv.r_out, "\xE2\x88\x92", -1, false, true); // (minus sign)
    x += h + g;
    draw_text(fs, roundf(x + (zw - text_width(fs, zl, (int)strlen(zl))) * 0.5f), text_y(fs, y, h), zl, (int)strlen(zl), C(COL_TEXT));
    x += zw + g;
    g_pdv.r_in = (Rect){x, y, h, h};
    pdv_button(g_pdv.r_in, NULL, UI_PLUS, false, true);
    x += h + S(28);
    g_pdv.r_fitw = (Rect){x, y, fww, h};
    pdv_button(g_pdv.r_fitw, fwl, -1, g_pdv.fit == PDV_FIT_WIDTH, true);
    x += fww + g;
    g_pdv.r_fitp = (Rect){x, y, fpw, h};
    pdv_button(g_pdv.r_fitp, fpl, -1, g_pdv.fit == PDV_FIT_PAGE, true);
}

// --- input (Quick Look hands these over first; true when the viewer took it) ------------------------------------

static bool pdfv_key(SDL_KeyboardEvent *k) {
    if (!pdfv_active() || g_pdv.state != PDV_READY) return false;
    bool ctrl = k->mod & SDL_KMOD_CTRL;
    if (g_pdv.editing) {
        size_t n = strlen(g_pdv.edit);
        switch (k->key) {
        case SDLK_RETURN: case SDLK_KP_ENTER: if (n) pdv_go_page(atoi(g_pdv.edit) - 1); g_pdv.editing = false; break;
        case SDLK_ESCAPE: g_pdv.editing = false; break;
        case SDLK_BACKSPACE: if (n) g_pdv.edit[n - 1] = 0; break;
        default: break; // (digits come as text)
        }
        A.redraw = true;
        return true;
    }
    f32 hi = (f32)MAX(0, A.ql_total - A.ql_vis);
    switch (k->key) {
    case SDLK_PAGEUP:
        if (ctrl) pdv_go_page(g_pdv.cur_page - 1);
        else glide_by(&A.ql_scroll, -(f32)A.ql_vis * 0.9f, hi);
        return true;
    case SDLK_PAGEDOWN:
        if (ctrl) pdv_go_page(g_pdv.cur_page + 1);
        else glide_by(&A.ql_scroll, (f32)A.ql_vis * 0.9f, hi);
        return true;
    case SDLK_EQUALS: case SDLK_PLUS: case SDLK_KP_PLUS: pdv_zoom_step(1); return true;
    case SDLK_MINUS: case SDLK_KP_MINUS: pdv_zoom_step(-1); return true;
    case SDLK_0: case SDLK_KP_0: pdv_zoom_to(1, PDV_FIT_PAGE); return true;
    default: return false;
    }
}

static bool pdfv_text(const char *text) { // typed page number digits
    if (!pdfv_active() || !g_pdv.editing) return false;
    for (const char *c = text; *c; c++) {
        size_t n = strlen(g_pdv.edit);
        if (*c >= '0' && *c <= '9' && n < sizeof g_pdv.edit - 1) g_pdv.edit[n] = *c, g_pdv.edit[n + 1] = 0;
    }
    A.redraw = true;
    return true;
}

static bool pdfv_wheel(SDL_MouseWheelEvent *w, f32 wy) {
    if (!pdfv_active() || g_pdv.state != PDV_READY) return false;
    SDL_Keymod mod = SDL_GetModState();
    if (mod & SDL_KMOD_CTRL) { if (w->y) pdv_zoom_step(w->y > 0 ? 1 : -1); return true; }
    f32 dx = w->x * S(40);
    if (mod & SDL_KMOD_SHIFT) dx += -wy * S(40), wy = 0;
    if (dx) { g_pdv.sx += dx; A.redraw = true; }
    if (wy) glide_by(&A.ql_scroll, -wy * S(120), (f32)MAX(0, A.ql_total - A.ql_vis));
    return true;
}

static bool pdfv_click(f32 x, f32 y, int button) {
    if (!pdfv_active() || g_pdv.state != PDV_READY || button != SDL_BUTTON_LEFT) return false;
    bool was_editing = g_pdv.editing;
    g_pdv.editing = false;
    A.redraw = true;
    if (in_rect(g_pdv.r_prev, x, y)) pdv_go_page(g_pdv.cur_page - 1);
    else if (in_rect(g_pdv.r_next, x, y)) pdv_go_page(g_pdv.cur_page + 1);
    else if (in_rect(g_pdv.r_num, x, y)) { g_pdv.editing = !was_editing; g_pdv.edit[0] = 0; }
    else if (in_rect(g_pdv.r_out, x, y)) pdv_zoom_step(-1);
    else if (in_rect(g_pdv.r_in, x, y)) pdv_zoom_step(1);
    else if (in_rect(g_pdv.r_fitw, x, y)) pdv_zoom_to(1, PDV_FIT_WIDTH);
    else if (in_rect(g_pdv.r_fitp, x, y)) pdv_zoom_to(1, PDV_FIT_PAGE);
    else if (in_rect(g_pdv.r_view, x, y) && !in_rect(A.r_ql_track, x, y)) { // grab the page
        g_pdv.pan = true;
        g_pdv.pan_x = x, g_pdv.pan_y = y, g_pdv.pan_sx = g_pdv.sx, g_pdv.pan_sy = A.ql_scroll;
    } else return false;
    return true;
}

static bool pdfv_motion(f32 x, f32 y) {
    if (!g_pdv.pan) return false;
    g_pdv.sx = g_pdv.pan_sx - (x - g_pdv.pan_x);
    A.ql_scroll = g_pdv.pan_sy - (y - g_pdv.pan_y);
    A.redraw = true;
    return true;
}

static bool pdfv_up(void) {
    if (!g_pdv.pan) return false;
    g_pdv.pan = false;
    return true;
}
