// fontview.c - Quick Look shows a font file (included from app.c): its name and style, then at 16, 32 and 64 pt a
// sentence and the digits and symbols (a CJK / Korean font also a line of its own characters). FreeType (the app's
// own) draws it all once into a picture of its own (white, tinted with the theme's text colour when drawn), so big
// sizes don't crowd the shared glyph atlas; it's drawn again only when the width or the zoom changes. A font without
// Latin letters shows the characters it has instead. The wheel and Page Up / Down scroll.

enum { FV_NONE, FV_READY, FV_FAILED };

static struct {
    int state;
    char path[PATH_MAX];
    FT_Face face;
    char family[128], style[128];
    long glyphs;
    int faces;                     // faces in a collection (.ttc)
    bool latin;                    // has the Latin letters (else: a sample of what it has)
    SDL_Texture *tex;
    int tw, th, built_w;
    f32 built_scale;
    u64 built_at;                  // when (a resize draws it again at most every so often)
    bool timer;                    // a redraw is due once the resize rests
    int nlab;
    struct { f32 y; int pt; } lab[12]; // the size labels in the left column (picture pixels from its top)
} g_fontv;

static bool fv_is_font(const char *path) {
    const char *dot = strrchr(path, '.');
    if (!dot || strchr(dot, '/')) return false;
    static const char *const list[] = {"ttf", "otf", "ttc", "otc", "woff", "woff2", "pfb", "pfa", NULL};
    for (int i = 0; list[i]; i++)
        if (!strcasecmp(dot + 1, list[i])) return true;
    return false;
}

static void fontv_close(void) {
    if (g_fontv.tex) SDL_DestroyTexture(g_fontv.tex);
    if (g_fontv.face) FT_Done_Face(g_fontv.face);
    memset(&g_fontv, 0, sizeof g_fontv);
}

static void fv_open(const char *path) {
    fontv_close();
    snprintf(g_fontv.path, sizeof g_fontv.path, "%s", path);
    g_fontv.state = FV_FAILED;
    if (!g_ft || FT_New_Face(g_ft, path, 0, &g_fontv.face)) { g_fontv.face = NULL; return; }
    if (!FT_IS_SCALABLE(g_fontv.face)) { FT_Done_Face(g_fontv.face); g_fontv.face = NULL; return; } // (bitmap fonts: its icon)
    FT_Face f = g_fontv.face;
    snprintf(g_fontv.family, sizeof g_fontv.family, "%s", f->family_name ? f->family_name : "");
    snprintf(g_fontv.style, sizeof g_fontv.style, "%s", f->style_name ? f->style_name : "");
    g_fontv.glyphs = f->num_glyphs;
    g_fontv.faces = (int)f->num_faces;
    g_fontv.latin = FT_Get_Char_Index(f, 'a') && FT_Get_Char_Index(f, 'A');
    g_fontv.state = FV_READY;
}

// Lays the lines out w pixels wide (wrapping at spaces, or anywhere in a too-long word) and, given a buffer, draws
// them into it (alpha only, 4 bytes a pixel). Returns the height.
typedef struct { const u32 *s; int n; int px; int label; f32 gap; } FvLine;

static f32 fv_advance(FT_Face f, u32 cp) {
    if (FT_Load_Char(f, cp, FT_LOAD_DEFAULT)) return 0;
    return (f32)f->glyph->advance.x / 64.f;
}

static int fv_layout(const FvLine *lines, int nl, int w, u8 *buf, int bh) {
    FT_Face f = g_fontv.face;
    f32 y = 0;
    g_fontv.nlab = 0;
    for (int li = 0; li < nl; li++) {
        const FvLine *L = &lines[li];
        y += L->gap;
        if (FT_Set_Pixel_Sizes(f, 0, (FT_UInt)L->px)) continue;
        f32 asc = (f32)f->size->metrics.ascender / 64.f, lh = MAX((f32)f->size->metrics.height / 64.f, (f32)L->px * 1.1f);
        if (L->label && g_fontv.nlab < (int)ARRAY_COUNT(g_fontv.lab)) g_fontv.lab[g_fontv.nlab++] = (typeof(g_fontv.lab[0])){y + asc, L->label};
        f32 x = 0;
        for (int i = 0; i < L->n;) {
            // the next word (and the spaces before it)
            int j = i;
            f32 ww = 0;
            while (j < L->n && L->s[j] == ' ') ww += fv_advance(f, L->s[j++]);
            while (j < L->n && L->s[j] != ' ') ww += fv_advance(f, L->s[j++]);
            if (x > 0 && x + ww > (f32)w) { // to the next line, without its leading spaces
                y += lh, x = 0;
                while (i < L->n && L->s[i] == ' ') i++;
            }
            for (; i < j; i++) {
                if (!FT_Load_Char(f, L->s[i], buf ? FT_LOAD_RENDER : FT_LOAD_DEFAULT)) { // (measuring: no pixels)
                    FT_GlyphSlot g = f->glyph;
                    f32 adv = (f32)g->advance.x / 64.f;
                    if (x > 0 && x + adv > (f32)w) y += lh, x = 0; // (a word wider than the line)
                    if (buf && g->bitmap.pixel_mode == FT_PIXEL_MODE_GRAY) {
                        int gx = (int)roundf(x) + g->bitmap_left, gy = (int)roundf(y + asc) - g->bitmap_top;
                        for (unsigned r = 0; r < g->bitmap.rows; r++) {
                            int py = gy + (int)r;
                            if (py < 0 || py >= bh) continue;
                            const u8 *src = g->bitmap.buffer + (ptrdiff_t)r * g->bitmap.pitch;
                            for (unsigned c = 0; c < g->bitmap.width; c++) {
                                int px = gx + (int)c;
                                if (px < 0 || px >= w || !src[c]) continue;
                                u8 *d = &buf[((size_t)py * (size_t)w + (size_t)px) * 4 + 3];
                                if (src[c] > *d) *d = src[c];
                            }
                        }
                    }
                    x += adv;
                }
            }
        }
        y += lh;
    }
    return (int)ceilf(y);
}

static void fv_build(int w) {
    if (g_fontv.tex) { SDL_DestroyTexture(g_fontv.tex); g_fontv.tex = NULL; }
    g_fontv.built_w = w, g_fontv.built_scale = A.scale, g_fontv.built_at = now_ns();
    if (w < 16) return;
    static u32 dig[48], pan[64], sample[512];
    static const char *const digits = "0123456789 !?&@#$%*+-=/()[]{}<>.,:;\"'", *const pangram = "The quick brown fox jumps over the lazy dog";
    int nd = (int)strlen(digits), np = (int)strlen(pangram), ns = 0;
    for (int i = 0; i < nd; i++) dig[i] = (u32)digits[i];
    for (int i = 0; i < np; i++) pan[i] = (u32)pangram[i];
    static const char *const scripts[][2] = { // (a CJK / Korean font: a line of its own characters too)
        {"\xE6\xB0\xB8", "\xE6\xB0\xB8\xE5\x92\x8C\xE4\xB9\x9D\xE5\xB9\xB4 \xE6\x9D\xB1\xE4\xBA\xAC \xE3\x81\x93\xE3\x82\x93\xE3\x81\xAB\xE3\x81\xA1\xE3\x81\xAF \xE3\x82\xAB\xE3\x82\xBF\xE3\x82\xAB\xE3\x83\x8A"},
        {"\xED\x95\x9C", "\xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4 \xEB\x8B\xA4\xEB\x9E\x8C\xEC\xA5\x90"},
    };
    static u32 other[2][64];
    int no[2] = {0};
    for (int k = 0; k < (int)ARRAY_COUNT(scripts); k++) { // (only when it has every character of the line)
        for (const char *c = scripts[k][1], *end = c + strlen(c); c < end && no[k] < 64;) other[k][no[k]++] = utf8_decode(&c, end);
        for (int i = 0; i < no[k]; i++)
            if (other[k][i] != ' ' && !FT_Get_Char_Index(g_fontv.face, other[k][i])) { no[k] = 0; break; }
    }
    FvLine lines[24];
    int nl = 0;
    f32 big = roundf(S(34));
    if (g_fontv.latin) { // at three sizes: the sentence, the digits and symbols, a line in each other script it has
        static const int pts[] = {16, 32, 64};
        for (int i = 0; i < (int)ARRAY_COUNT(pts); i++) {
            int px = (int)roundf(S(pts[i]));
            lines[nl++] = (FvLine){pan, np, px, pts[i], i ? roundf(S(28)) : 0};
            lines[nl++] = (FvLine){dig, nd, px, 0, 0};
            for (int k = 0; k < (int)ARRAY_COUNT(scripts); k++)
                if (no[k]) lines[nl++] = (FvLine){other[k], no[k], px, 0, 0};
        }
    } else { // the first characters it has, spaced
        FT_UInt gi;
        for (FT_ULong cp = FT_Get_First_Char(g_fontv.face, &gi); gi && ns < (int)ARRAY_COUNT(sample) - 1; cp = FT_Get_Next_Char(g_fontv.face, cp, &gi))
            if (cp > ' ') sample[ns++] = (u32)cp, sample[ns++] = ' ';
        lines[nl++] = (FvLine){sample, ns, (int)big, 0, 0};
    }
    int h = fv_layout(lines, nl, w, NULL, 0); // (measure, then draw)
    int maxh = 16384;
    SDL_PropertiesID rp = SDL_GetRendererProperties(A.ren);
    if (rp) maxh = (int)SDL_GetNumberProperty(rp, SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 16384);
    h = CLAMP(h, 1, maxh);
    u8 *buf = calloc((size_t)w * (size_t)h, 4);
    if (!buf) return;
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++) buf[i * 4] = buf[i * 4 + 1] = buf[i * 4 + 2] = 255;
    fv_layout(lines, nl, w, buf, h);
    g_fontv.tex = SDL_CreateTexture(A.ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (g_fontv.tex) {
        SDL_UpdateTexture(g_fontv.tex, NULL, buf, w * 4);
        SDL_SetTextureBlendMode(g_fontv.tex, SDL_BLENDMODE_BLEND);
        g_fontv.tw = w, g_fontv.th = h;
    }
    free(buf);
}

// Each frame Quick Look is up: follows its file. True when it shows it.
// A font on a network or cloud folder isn't opened (FreeType reads it as it draws: a slow mount would hang the window).
static bool fontv_sync(const char *path) {
    if (!A.ql_on || !path[0] || !fv_is_font(path)) { if (g_fontv.state) fontv_close(); return false; }
    if (strcmp(path, g_fontv.path)) {
        if (path_is_remote(path)) { fontv_close(); snprintf(g_fontv.path, sizeof g_fontv.path, "%s", path); g_fontv.state = FV_FAILED; }
        else fv_open(path);
    }
    return g_fontv.state == FV_READY;
}

static bool fontv_active(void) { return A.ql_on && g_fontv.state == FV_READY && !strcmp(g_fontv.path, A.pv_path); }

// For the line under the name: "Inter Bold, 2,548 glyphs" (with dots between).
static void fontv_info(char *out, size_t cap) {
    char n[32];
    fmt_count(n, (u64)g_fontv.glyphs);
    snprintf(out, cap, "  \xC2\xB7  %s%s%s  \xC2\xB7  %s glyphs", g_fontv.family, g_fontv.style[0] ? " " : "", g_fontv.style, n);
    if (g_fontv.faces > 1) snprintf(out + strlen(out), cap - strlen(out), "  \xC2\xB7  1 of %d faces", g_fontv.faces);
}

static void fv_timer_fire(void *d) { (void)d; g_fontv.timer = false; A.redraw = true; }

static Uint32 fv_timer_cb(void *d, SDL_TimerID id, Uint32 ms) { // (SDL's timer thread)
    (void)d, (void)id, (void)ms;
    main_post(fv_timer_fire, NULL);
    return 0;
}

static void fontv_draw(Rect b) {
    f32 gut = roundf(S(44)); // the size labels
    int w = (int)(b.w - gut);
    if (!g_fontv.tex || g_fontv.built_w != w || g_fontv.built_scale != A.scale) {
        u64 now = now_ns();
        if (g_fontv.tex && g_fontv.built_scale == A.scale && now - g_fontv.built_at < 150000000ull) { // (resizing: the old picture a moment)
            if (!g_fontv.timer && SDL_AddTimer(160, fv_timer_cb, NULL)) g_fontv.timer = true;
        } else fv_build(w);
    }
    if (!g_fontv.tex) return;
    A.ql_total = g_fontv.th, A.ql_vis = (int)b.h;
    A.ql_scroll = CLAMP(A.ql_scroll, 0.f, (f32)MAX(0, g_fontv.th - (int)b.h));
    f32 y0 = roundf(b.y - A.ql_scroll);
    Color c = C(COL_TEXT_STRONG);
    SDL_SetTextureColorMod(g_fontv.tex, (u8)roundf(c.r * 255), (u8)roundf(c.g * 255), (u8)roundf(c.b * 255));
    draw_flush();
    SDL_RenderTexture(A.ren, g_fontv.tex, NULL, &(SDL_FRect){b.x + gut, y0, (f32)g_fontv.tw, (f32)g_fontv.th});
    Font *fs = &A.font_small;
    for (int i = 0; i < g_fontv.nlab; i++) {
        char t[16];
        snprintf(t, sizeof t, "%d", g_fontv.lab[i].pt);
        draw_text(fs, b.x, roundf(y0 + g_fontv.lab[i].y - fs->ascent), t, (int)strlen(t), C(COL_TEXT_FAINT));
    }
}

static bool fontv_wheel(f32 wy) {
    if (!fontv_active() || !wy) return false;
    glide_by(&A.ql_scroll, -wy * S(120), (f32)MAX(0, A.ql_total - A.ql_vis));
    return true;
}

static bool fontv_key(SDL_KeyboardEvent *k) {
    if (!fontv_active()) return false;
    f32 page = (f32)MAX(1, A.ql_vis) * 0.9f, lim = (f32)MAX(0, A.ql_total - A.ql_vis);
    switch (k->key) {
    case SDLK_PAGEUP: glide_by(&A.ql_scroll, -page, lim); return true;
    case SDLK_PAGEDOWN: glide_by(&A.ql_scroll, page, lim); return true;
    default: return false;
    }
}
