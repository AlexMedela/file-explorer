// mdview.c - Quick Look shows a Markdown file formatted (included from app.c): headings, bold, italic, strikethrough,
// inline and fenced code, links (a click opens a web link), lists with nesting and task boxes, quotes, tables, rules
// and local images (including animated GIFs). HTML tags are dropped (except <img>, whose local image is shown); remote
// or missing images show as their description. The file (up to 1 MB) and its local images are read on the pool; it's
// laid out again only when the width, the zoom, the text size or a loaded image changes. The wheel and Page Up / Down
// scroll.

#define MD_MAX_BYTES (1 << 20)
#define MD_SCAN 4096 // how far ahead a closing *, `, ] or ) is looked for (a paragraph of unclosed ones stays quick)
#define MD_DEPTH 24   // styles inside styles at most (deeper: the text as written)
#define MD_MAX_IMAGES 64
#define MD_IMG_MAX_INFLIGHT 2
#define MD_GIF_MAX_FILE (32ll << 20)
#define MD_GIF_MAX_FRAMES 512
#define MD_GIF_DECODE_BUDGET (128ll << 20) // peak raw RGBA decode cap before downscaling
#define MD_GIF_MAX_BYTES (24ll << 20)      // kept frames cap per animated GIF
#define MD_DOC_GIF_BUDGET (64ll << 20)     // kept frames cap across the whole document

enum { MD_NONE, MD_LOADING, MD_READY, MD_FAILED };
enum { MDI_QUEUED, MDI_LOADING, MDI_READY, MDI_FAILED };
enum { MDS_BOLD = 1, MDS_ITALIC = 2, MDS_CODE = 4, MDS_LINK = 8, MDS_STRIKE = 16, MDS_DIM = 32 };
enum { MDF_BODY, MDF_BOLD, MDF_ITALIC, MDF_MONO, MDF_H1, MDF_H2, MDF_H3, MDF_N };
enum { MDB_CODE, MDB_QUOTE, MDB_RULE, MDB_BULLET, MDB_BOX, MDB_BOX_ON, MDB_CELL_HEAD, MDB_GRID };

typedef struct { int font; u32 col; u8 style; f32 x, y, w; int off, len, url; } MdRun;
typedef struct { u8 kind; f32 x, y, w, h; } MdBox;
typedef struct { int img, url; f32 x, y, w, h; } MdImgBox;
typedef struct { char *id, *url; int id_len; } MdRef;
typedef struct {
    char *path;
    int state;
    int w, h, src_w, src_h;
    SDL_Texture *tex;
    u8 *frames;      // animated GIF only: nframes * w * h * 4 RGBA bytes
    int *delays;     // animated GIF only: nframes frame delays in ms
    int nframes, cur_frame;
    u64 next_ns;
    bool visible;
} MdImg;

static struct {
    int state, gen;
    char path[PATH_MAX];
    char *src;              // the file's text
    // local images referenced by this document (kept across relayouts, freed in mdv_close)
    MdImg *imgs;
    int nimgs, cap_imgs, imgs_pending, imgs_inflight;
    size_t gif_bytes;       // total RGBA frame memory kept by animated GIFs in this document
    // reference definitions [id]: url (parsed from src during layout)
    MdRef *refs;
    int nrefs, cap_refs;
    // layout (for built_w / built_px)
    MdRun *runs;
    int nruns, cap_runs;
    MdBox *boxes;
    int nboxes, cap_boxes;
    MdImgBox *iboxes;
    int niboxes, cap_iboxes;
    char *txt;              // the runs' text
    int ntxt, cap_txt;
    char **urls;
    int nurls;
    f32 total_h, built_w;
    int built_px;
    f32 ox, oy;             // where it was last drawn (for clicks)
    Rect body;              // and the area it shows in (a link scrolled under the header isn't clicked)
    // text selection across laid-out runs
    int sel_a_r, sel_a_o, sel_b_r, sel_b_o;
    bool sel_drag;
    f32 down_x, down_y;
    int down_url;
    // the fonts it adds (made on first use, made again when the UI font changes)
    Font fonts[MDF_N];
    bool font_ok[MDF_N], fonts_made;
    char *fonts_ui, *fonts_mono; // the UI and code fonts they were made for
} g_md;

static atomic_int g_md_gen;

static bool md_wanted(const char *path) {
    const char *dot = strrchr(path, '.');
    if (!dot || strchr(dot, '/')) return false;
    return !strcasecmp(dot, ".md") || !strcasecmp(dot, ".markdown") || !strcasecmp(dot, ".mdown") || !strcasecmp(dot, ".mkd");
}

// --- fonts ------------------------------------------------------------------------------------------------------

// The UI font's family, italic; NULL if it has none.
static char *md_italic_file(const char *path) {
    int count = 0;
    FcPattern *q = FcFreeTypeQuery((const FcChar8 *)path, 0, NULL, &count);
    FcChar8 *fam = NULL;
    if (!q || FcPatternGetString(q, FC_FAMILY, 0, &fam) != FcResultMatch) {
        if (q) FcPatternDestroy(q);
        return NULL;
    }
    FcPattern *pat = FcPatternCreate();
    FcPatternAddString(pat, FC_FAMILY, fam);
    FcPatternAddInteger(pat, FC_SLANT, FC_SLANT_ITALIC);
    FcConfigSubstitute(NULL, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res;
    FcPattern *m = FcFontMatch(NULL, pat, &res);
    char *out = NULL;
    if (m) {
        FcChar8 *got = NULL, *file = NULL;
        int sl = 0;
        if (FcPatternGetString(m, FC_FILE, 0, &file) == FcResultMatch && FcPatternGetString(m, FC_FAMILY, 0, &got) == FcResultMatch &&
            str_ieq((const char *)got, (const char *)fam) && FcPatternGetInteger(m, FC_SLANT, 0, &sl) == FcResultMatch && sl != FC_SLANT_ROMAN)
            out = strdup((const char *)file);
        FcPatternDestroy(m);
    }
    FcPatternDestroy(pat);
    FcPatternDestroy(q);
    return out;
}

static int md_px(int which) {
    static const f32 k[MDF_N] = {1.f, 1.f, 1.f, 0.93f, 1.85f, 1.45f, 1.2f};
    return (int)roundf((f32)A.font_size * k[which] * A.scale);
}

static bool md_same(const char *a, const char *b) { return a == b || (a && b && !strcmp(a, b)); }

static Font *md_font(int which) {
    if (!g_md.fonts_made || !md_same(g_md.fonts_ui, A.font_path) || !md_same(g_md.fonts_mono, A.mono_path)) {
        char *bold = font_weight_file(A.font_path, FC_WEIGHT_BOLD), *ital = md_italic_file(A.font_path);
        const char *files[MDF_N] = {NULL, bold, ital, A.mono_path, bold ? bold : A.font_path, bold ? bold : A.font_path, bold ? bold : A.font_path};
        for (int i = 1; i < MDF_N; i++) {
            if (!files[i]) g_md.font_ok[i] = false; // (kept made, unused: the UI's own font instead)
            else if (g_md.font_ok[i] || (g_md.fonts_made && g_md.fonts[i].nfaces)) g_md.font_ok[i] = font_replace(&g_md.fonts[i], files[i]);
            else g_md.font_ok[i] = font_init(&g_md.fonts[i], files[i], md_px(i));
        }
        free(bold);
        free(ital);
        free(g_md.fonts_ui), free(g_md.fonts_mono);
        g_md.fonts_ui = A.font_path ? strdup(A.font_path) : NULL;
        g_md.fonts_mono = A.mono_path ? strdup(A.mono_path) : NULL;
        if (g_md.fonts_made) g_md.built_w = 0; // (the widths change: laid out again)
        g_md.fonts_made = true;
    }
    if (which == MDF_BODY || !g_md.font_ok[which]) return which == MDF_MONO && A.mono_path ? &A.font_mono : &A.font;
    Font *f = &g_md.fonts[which];
    if (f->px != md_px(which)) font_set_px(f, md_px(which));
    return f;
}

// --- reading ----------------------------------------------------------------------------------------------------

typedef struct { int gen; char path[PATH_MAX]; char *src; } MdLoad;

static void md_free_images(void) {
    for (int i = 0; i < g_md.nimgs; i++) {
        free(g_md.imgs[i].path);
        if (g_md.imgs[i].tex) SDL_DestroyTexture(g_md.imgs[i].tex);
        free(g_md.imgs[i].frames);
        free(g_md.imgs[i].delays);
    }
    free(g_md.imgs);
    g_md.imgs = NULL;
    g_md.nimgs = g_md.cap_imgs = g_md.imgs_pending = g_md.imgs_inflight = 0;
    g_md.gif_bytes = 0;
}

static void md_free_layout(void) {
    for (int i = 0; i < g_md.nurls; i++) free(g_md.urls[i]);
    free(g_md.urls);
    for (int i = 0; i < g_md.nrefs; i++) { free(g_md.refs[i].id); free(g_md.refs[i].url); }
    free(g_md.refs);
    free(g_md.runs);
    free(g_md.boxes);
    free(g_md.iboxes);
    free(g_md.txt);
    g_md.urls = NULL, g_md.refs = NULL, g_md.runs = NULL, g_md.boxes = NULL, g_md.iboxes = NULL, g_md.txt = NULL;
    g_md.nurls = g_md.nrefs = g_md.cap_refs = g_md.nruns = g_md.cap_runs = g_md.nboxes = g_md.cap_boxes = 0;
    g_md.niboxes = g_md.cap_iboxes = g_md.ntxt = g_md.cap_txt = 0;
    g_md.built_w = 0;
    g_md.sel_a_r = g_md.sel_b_r = -1;
    g_md.sel_a_o = g_md.sel_b_o = 0;
    g_md.sel_drag = false;
    g_md.down_url = -1;
}

static void md_loaded(void *arg) {
    MdLoad *l = arg;
    if (l->gen == atomic_load(&g_md_gen) && !strcmp(l->path, g_md.path)) {
        g_md.src = l->src, l->src = NULL;
        g_md.state = g_md.src ? MD_READY : MD_FAILED;
        A.redraw = true;
    }
    free(l->src);
    free(l);
}

static void md_load_job(void *arg) {
    MdLoad *l = arg;
    int fd = open(l->path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        char *buf = xmalloc(MD_MAX_BYTES + 1);
        ssize_t n = 0, k = 0;
        while (n < MD_MAX_BYTES && ((k = read(fd, buf + n, (size_t)(MD_MAX_BYTES - n))) > 0 || (k < 0 && errno == EINTR))) n += MAX(k, 0);
        close(fd);
        if (k >= 0 && !memchr(buf, 0, (size_t)n)) { buf[n] = 0; l->src = buf; } // (a read error: failed, the plain preview)
        else free(buf);
    }
    main_post(md_loaded, l);
}

static void mdv_close(void) {
    atomic_fetch_add(&g_md_gen, 1);
    md_free_layout();
    md_free_images();
    free(g_md.src);
    g_md.src = NULL;
    g_md.state = MD_NONE;
    g_md.path[0] = 0;
}

static bool mdv_sync(const char *path) {
    if (!A.ql_on || !path[0] || !md_wanted(path)) { if (g_md.state) mdv_close(); return false; }
    if (strcmp(path, g_md.path)) {
        mdv_close();
        snprintf(g_md.path, sizeof g_md.path, "%s", path);
        g_md.state = MD_LOADING;
        MdLoad *l = xcalloc(1, sizeof *l);
        l->gen = atomic_load(&g_md_gen);
        snprintf(l->path, sizeof l->path, "%s", path);
        pool_submit(md_load_job, l);
    }
    return g_md.state == MD_LOADING || g_md.state == MD_READY;
}

static bool mdv_active(void) { return A.ql_on && g_md.state == MD_READY && !strcmp(g_md.path, A.pv_path); }
static bool mdv_busy(void) { return A.ql_on && (g_md.state == MD_LOADING || (g_md.state == MD_READY && (g_md.built_w == 0 || g_md.imgs_pending > 0))); }

// --- local images (including animated GIFs) ---------------------------------------------------------------------

typedef struct {
    int gen, idx, max_px;
    char path[PATH_MAX];
    u8 *rgba;
    int *delays;
    int w, h, src_w, src_h, nframes;
    bool ok;
} MdImgJob;

// Box-filter downscale a single RGBA frame without freeing src.
static void md_scale_frame(const u8 *src, int w, int h, u8 *dst, int dw, int dh) {
    for (int y = 0; y < dh; y++) {
        int y0 = (int)((i64)y * h / dh), y1 = MAX(y0 + 1, (int)((i64)(y + 1) * h / dh));
        if (y1 > h) y1 = h;
        for (int x = 0; x < dw; x++) {
            int x0 = (int)((i64)x * w / dw), x1 = MAX(x0 + 1, (int)((i64)(x + 1) * w / dw));
            if (x1 > w) x1 = w;
            u32 r = 0, g = 0, b = 0, a = 0, n = (u32)((y1 - y0) * (x1 - x0));
            for (int sy = y0; sy < y1; sy++) {
                const u8 *row = src + ((size_t)sy * (size_t)w + (size_t)x0) * 4;
                for (int sx = x0; sx < x1; sx++, row += 4) r += row[0], g += row[1], b += row[2], a += row[3];
            }
            u8 *o = dst + ((size_t)y * (size_t)dw + (size_t)x) * 4;
            o[0] = (u8)(r / n), o[1] = (u8)(g / n), o[2] = (u8)(b / n), o[3] = (u8)(a / n);
        }
    }
}

static void md_img_pump(void);

// Count frames in a GIF buffer without decoding pixels (stops once cap is exceeded).
static int md_gif_count_frames(const u8 *b, size_t n, int cap) {
    if (n < 14 || (memcmp(b, "GIF87a", 6) && memcmp(b, "GIF89a", 6))) return 0;
    size_t i = 13;
    if (b[10] & 0x80) i += (size_t)3u << ((b[10] & 7) + 1);
    int frames = 0;
    while (i < n) {
        u8 tag = b[i++];
        if (tag == 0x3B) break; // trailer
        if (tag == 0x2C) {      // image descriptor
            if (i + 9 > n) break;
            u8 fl = b[i + 8];
            i += 9;
            if (fl & 0x80) i += (size_t)3u << ((fl & 7) + 1);
            if (i >= n) break;
            i++; // LZW min code size
            while (i < n && b[i]) i += (size_t)b[i] + 1;
            if (i < n) i++;
            if (++frames > cap) return frames;
        } else if (tag == 0x21) { // extension
            if (i >= n) break;
            i++; // label
            while (i < n && b[i]) i += (size_t)b[i] + 1;
            if (i < n) i++;
        } else {
            break;
        }
    }
    return frames;
}

// Read natural dimensions of a WebP file header (VP8 / VP8L / VP8X) so thumbnail-backed display keeps true size.
static bool md_webp_dims(const char *path, int *sw, int *sh) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    u8 b[32];
    ssize_t n = read(fd, b, sizeof b);
    close(fd);
    if (n < 30 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WEBP", 4)) return false;
    if (!memcmp(b + 12, "VP8X", 4)) {
        int w = 1 + (b[24] | (b[25] << 8) | (b[26] << 16));
        int h = 1 + (b[27] | (b[28] << 8) | (b[29] << 16));
        if (w > 0 && h > 0) { *sw = w, *sh = h; return true; }
    } else if (!memcmp(b + 12, "VP8 ", 4) && b[23] == 0x9D && b[24] == 0x01 && b[25] == 0x2A) {
        int w = (b[26] | (b[27] << 8)) & 0x3FFF, h = (b[28] | (b[29] << 8)) & 0x3FFF;
        if (w > 0 && h > 0) { *sw = w, *sh = h; return true; }
    } else if (!memcmp(b + 12, "VP8L", 4) && b[20] == 0x2F) {
        u32 bits = (u32)b[21] | ((u32)b[22] << 8) | ((u32)b[23] << 16) | ((u32)b[24] << 24);
        int w = 1 + (int)(bits & 0x3FFF), h = 1 + (int)((bits >> 14) & 0x3FFF);
        if (w > 0 && h > 0) { *sw = w, *sh = h; return true; }
    }
    return false;
}

static void md_img_loaded(void *arg) {
    MdImgJob *j = arg;
    if (j->gen == atomic_load(&g_md_gen) && g_md.state == MD_READY && j->idx >= 0 && j->idx < g_md.nimgs) {
        if (g_md.imgs_pending > 0) g_md.imgs_pending--;
        if (g_md.imgs_inflight > 0) g_md.imgs_inflight--;
        MdImg *im = &g_md.imgs[j->idx];
        if (j->ok && j->rgba && j->w > 0 && j->h > 0) {
            size_t anim_bytes = j->nframes > 1 ? (size_t)j->nframes * (size_t)j->w * (size_t)j->h * 4 : 0;
            bool keep_anim = j->nframes > 1 && j->delays && anim_bytes <= MD_GIF_MAX_BYTES &&
                             g_md.gif_bytes + anim_bytes <= MD_DOC_GIF_BUDGET;
            int acc = keep_anim ? SDL_TEXTUREACCESS_STREAMING : SDL_TEXTUREACCESS_STATIC;
            SDL_Texture *tex = SDL_CreateTexture(A.ren, SDL_PIXELFORMAT_RGBA32, acc, j->w, j->h);
            if (tex) {
                SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
                SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
                SDL_UpdateTexture(tex, NULL, j->rgba, j->w * 4);
                im->tex = tex;
                im->w = j->w, im->h = j->h;
                im->src_w = j->src_w > 0 ? j->src_w : j->w;
                im->src_h = j->src_h > 0 ? j->src_h : j->h;
                im->state = MDI_READY;
                if (keep_anim) {
                    im->frames = j->rgba, j->rgba = NULL;
                    im->delays = j->delays, j->delays = NULL;
                    im->nframes = j->nframes;
                    im->cur_frame = 0;
                    im->next_ns = now_ns() + (u64)im->delays[0] * 1000000ull;
                    g_md.gif_bytes += anim_bytes;
                } else {
                    im->nframes = 1;
                }
                g_md.built_w = 0; // reflow to fit the loaded image
                A.redraw = true;
            } else {
                im->state = MDI_FAILED;
            }
        } else {
            im->state = MDI_FAILED;
        }
        md_img_pump();
    }
    free(j->rgba);
    free(j->delays);
    free(j);
}

static void md_img_job(void *arg) {
    MdImgJob *j = arg;
    if (j->gen != atomic_load(&g_md_gen)) { main_post(md_img_loaded, j); return; }
    struct stat st;
    if (stat(j->path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) { main_post(md_img_loaded, j); return; }
    char ext[24];
    path_ext_lower(j->path, ext, sizeof ext);
    // Animated GIF: pre-count frames and enforce peak decode budget before calling stb_image
    if (!strcmp(ext, "gif") && st.st_size <= MD_GIF_MAX_FILE) {
        int iw = 0, ih = 0, ic = 0;
        if (stbi_info(j->path, &iw, &ih, &ic) && iw > 0 && ih > 0 && (i64)iw * ih <= 16000000) {
            int fd = open(j->path, O_RDONLY | O_CLOEXEC);
            if (fd >= 0) {
                size_t sz = (size_t)st.st_size, got = 0;
                u8 *fbuf = malloc(sz);
                if (fbuf) {
                    ssize_t k = 0;
                    while (got < sz && ((k = read(fd, fbuf + got, sz - got)) > 0 || (k < 0 && errno == EINTR))) got += (size_t)MAX(k, 0);
                }
                close(fd);
                int nf = (fbuf && got == sz) ? md_gif_count_frames(fbuf, sz, MD_GIF_MAX_FRAMES) : 0;
                i64 fbytes = (i64)iw * (i64)ih * 4;
                bool anim_ok = nf > 1 && nf <= MD_GIF_MAX_FRAMES && fbytes > 0 && nf <= INT_MAX / fbytes &&
                               fbytes * nf <= MD_GIF_DECODE_BUDGET && j->gen == atomic_load(&g_md_gen);
                if (anim_ok) {
                    int *delays = NULL, w = 0, h = 0, z = 0, comp = 0;
                    u8 *px = stbi_load_gif_from_memory(fbuf, (int)sz, &delays, &w, &h, &z, &comp, 4);
                    free(fbuf);
                    if (px && w > 0 && h > 0 && z > 0) {
                        j->src_w = w, j->src_h = h;
                        if (z == 1) {
                            free(delays);
                            j->rgba = downscale(px, w, h, j->max_px, &j->w, &j->h);
                            j->nframes = 1;
                            j->ok = j->rgba != NULL;
                        } else {
                            int mside = MIN(j->max_px, 960);
                            int tw = w, th = h;
                            if (MAX(tw, th) > mside) {
                                f64 sc = (f64)mside / (f64)MAX(tw, th);
                                tw = MAX(1, (int)round(tw * sc)), th = MAX(1, (int)round(th * sc));
                            }
                            if ((i64)tw * th * 4 * z > MD_GIF_MAX_BYTES) {
                                f64 sc = sqrt((f64)MD_GIF_MAX_BYTES / ((f64)tw * (f64)th * 4.0 * (f64)z));
                                tw = MAX(1, (int)floor(tw * sc)), th = MAX(1, (int)floor(th * sc));
                            }
                            if (tw == w && th == h) {
                                j->rgba = px;
                            } else {
                                size_t fsz = (size_t)w * (size_t)h * 4, dsz = (size_t)tw * (size_t)th * 4;
                                u8 *out = malloc((size_t)z * dsz);
                                if (out) {
                                    for (int fi = 0; fi < z; fi++) md_scale_frame(px + (size_t)fi * fsz, w, h, out + (size_t)fi * dsz, tw, th);
                                    free(px);
                                    j->rgba = out;
                                } else {
                                    free(px);
                                    free(delays);
                                    delays = NULL;
                                }
                            }
                            if (j->rgba) {
                                for (int fi = 0; fi < z; fi++) if (delays && delays[fi] < 20) delays[fi] = 100;
                                j->w = tw, j->h = th;
                                j->delays = delays;
                                j->nframes = z;
                                j->ok = true;
                            }
                        }
                        main_post(md_img_loaded, j);
                        return;
                    }
                    // Note: stb_image frees and nulls delays on failure, so only free if non-NULL
                    free(delays);
                    free(px);
                } else {
                    free(fbuf);
                }
            }
        }
    }
    PreviewResult pr = {0};
    pr.max_px = j->max_px;
    bool ok = false;
    if (ext_in(ext, STB_EXTS) && st.st_size < (200ll << 20)) {
        int sw = 0, sh = 0, sn = 0;
        if (stbi_info(j->path, &sw, &sh, &sn) && sw > 0 && sh > 0 && (i64)sw * sh <= 120000000) {
            pr.src_w = sw, pr.src_h = sh;
            ok = load_image(&pr, j->path);
        }
    }
    if (!ok && (!strcmp(ext, "svg") || ext_in(ext, " webp avif heic heif jxl ico tiff tif ")))
        ok = try_thumbnail(&pr, j->path, st.st_mtime, ext);
    if (!ok && !strcmp(ext, "svg")) ok = load_svg_preview(&pr, j->path);
    if (ok && pr.rgba && pr.w > 0 && pr.h > 0) {
        if (!strcmp(ext, "svg") && pr.src_w <= 0) svg_intrinsic_size(j->path, &pr.src_w, &pr.src_h);
        else if (!strcmp(ext, "webp") && pr.src_w <= 0) md_webp_dims(j->path, &pr.src_w, &pr.src_h);
        j->rgba = pr.rgba;
        j->w = pr.w, j->h = pr.h;
        j->src_w = pr.src_w > 0 ? pr.src_w : pr.w;
        j->src_h = pr.src_h > 0 ? pr.src_h : pr.h;
        j->nframes = 1;
        j->ok = true;
    } else {
        free(pr.rgba);
    }
    main_post(md_img_loaded, j);
}

static int md_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Resolve a local image path relative to g_md.path. Returns false for remote URLs or invalid paths.
static bool md_resolve_img_path(const char *s, int len, char *out, size_t cap) {
    while (len > 0 && (*s == ' ' || *s == '\t')) s++, len--;
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) len--;
    if (len >= 2 && s[0] == '<' && s[len - 1] == '>') s++, len -= 2;
    for (int i = 0; i < len; i++) {
        if (s[i] == '#' || s[i] == '?') { len = i; break; }
    }
    if (len <= 0) return false;
    if ((len >= 2 && s[0] == '/' && s[1] == '/') ||
        (len > 5 && (!strncasecmp(s, "http://", 7) || !strncasecmp(s, "https://", 8) || !strncasecmp(s, "data:", 5) ||
                     !strncasecmp(s, "mailto:", 7) || !strncasecmp(s, "ftp://", 6))))
        return false;
    if (len > 7 && !strncasecmp(s, "file://", 7)) {
        if (s[7] != '/') return false;
        s += 7, len -= 7;
    }
    char dec[PATH_MAX];
    size_t o = 0;
    int i = 0;
    for (; i < len && o + 1 < sizeof dec; i++) {
        if (s[i] == '%' && i + 2 < len) {
            int hi = md_hex(s[i + 1]), lo = md_hex(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                int v = (hi << 4) | lo;
                if (!v) return false;
                dec[o++] = (char)v;
                i += 2;
                continue;
            }
        }
        dec[o++] = s[i];
    }
    if (i < len || !o) return false; // truncated or empty
    dec[o] = 0;
    if (dec[0] == '/') {
        if (o >= cap) return false;
        memcpy(out, dec, o + 1);
        return true;
    }
    char dir[PATH_MAX];
    parent_of(g_md.path, dir, sizeof dir);
    if (strlen(dir) + 1 + o >= cap) return false;
    path_join(out, cap, dir, dec);
    return out[0] != 0;
}

static void md_img_pump(void) {
    for (int i = 0; i < g_md.nimgs && g_md.imgs_inflight < MD_IMG_MAX_INFLIGHT; i++) {
        if (g_md.imgs[i].state != MDI_QUEUED) continue;
        g_md.imgs[i].state = MDI_LOADING;
        g_md.imgs_inflight++;
        MdImgJob *j = xcalloc(1, sizeof *j);
        j->gen = atomic_load(&g_md_gen);
        j->idx = i;
        j->max_px = CLAMP((int)roundf(S(1200)), 900, 2048);
        snprintf(j->path, sizeof j->path, "%s", g_md.imgs[i].path);
        pool_submit(md_img_job, j);
    }
}

// Find or enqueue a local image for loading. Returns its index in g_md.imgs, or -1 if remote/invalid/capped.
static int md_img_request(const char *src, int len) {
    char resolved[PATH_MAX];
    if (!md_resolve_img_path(src, len, resolved, sizeof resolved)) return -1;
    for (int i = 0; i < g_md.nimgs; i++)
        if (!strcmp(g_md.imgs[i].path, resolved)) return i;
    if (g_md.nimgs >= MD_MAX_IMAGES) return -1;
    if (g_md.nimgs == g_md.cap_imgs) {
        g_md.cap_imgs = g_md.cap_imgs ? g_md.cap_imgs * 2 : 16;
        g_md.imgs = xrealloc(g_md.imgs, (size_t)g_md.cap_imgs * sizeof *g_md.imgs);
    }
    int idx = g_md.nimgs++;
    g_md.imgs[idx] = (MdImg){.path = strdup(resolved), .state = MDI_QUEUED};
    g_md.imgs_pending++;
    md_img_pump();
    return idx;
}

static int mdv_wait_ms(void) {
    if (!mdv_active()) return 0;
    u64 now = now_ns();
    int best = 0;
    for (int i = 0; i < g_md.nimgs; i++) {
        MdImg *im = &g_md.imgs[i];
        if (im->state != MDI_READY || im->nframes <= 1 || !im->tex || !im->visible) continue;
        int ms = now >= im->next_ns ? 1 : (int)((im->next_ns - now) / 1000000ull) + 1;
        if (!best || ms < best) best = ms;
    }
    return best;
}

static void mdv_tick(void) {
    if (!mdv_active()) return;
    u64 now = now_ns();
    for (int i = 0; i < g_md.nimgs; i++) {
        MdImg *im = &g_md.imgs[i];
        if (im->state != MDI_READY || im->nframes <= 1 || !im->tex || !im->frames || !im->visible) continue;
        if (now < im->next_ns) continue;
        im->cur_frame = (im->cur_frame + 1) % im->nframes;
        u64 d = (u64)MAX(20, im->delays[im->cur_frame]) * 1000000ull;
        im->next_ns = (now - im->next_ns > d * 4) ? now + d : im->next_ns + d;
        SDL_UpdateTexture(im->tex, NULL, im->frames + (size_t)im->cur_frame * (size_t)im->w * (size_t)im->h * 4, im->w * 4);
        A.redraw = true;
    }
}

// --- reference definitions ([id]: url) --------------------------------------------------------------------------

static int md_ref_cmp(const void *a, const void *b) {
    const MdRef *x = a, *y = b;
    return strcasecmp(x->id, y->id);
}

static bool md_parse_ref_def(const char *l, const char *e, const char **id, int *idl, const char **url, int *urll) {
    while (l < e && (*l == ' ' || *l == '\t')) l++;
    if (l >= e || *l != '[') return false;
    const char *a = l + 1;
    if (a < e && *a == '^') return false; // footnotes ([^1]: ...) are visible text, not link defs
    const char *b = a;
    while (b < e && *b != ']' && *b != '[') b++;
    if (b <= a || b + 1 >= e || *b != ']' || b[1] != ':') return false;
    const char *u = b + 2;
    while (u < e && (*u == ' ' || *u == '\t')) u++;
    if (u >= e) return false;
    const char *ue, *after;
    if (*u == '<') {
        u++;
        ue = memchr(u, '>', (size_t)(e - u));
        if (!ue) return false;
        after = ue + 1;
    } else {
        ue = u;
        while (ue < e && *ue != ' ' && *ue != '\t' && *ue != '\r') ue++;
        after = ue;
    }
    if (ue <= u) return false;
    // After the URL, only optional whitespace or a single quoted/(...) title may follow (ordinary prose like "[Note]: do X" is rejected)
    while (after < e && (*after == ' ' || *after == '\t')) after++;
    if (after < e) {
        char open = *after, close = open == '"' ? '"' : open == '\'' ? '\'' : open == '(' ? ')' : 0;
        if (!close) return false;
        const char *q = after + 1;
        while (q < e && *q != close) q += (*q == '\\' && q + 1 < e) ? 2 : 1;
        if (q >= e || *q != close) return false;
        after = q + 1;
        while (after < e && (*after == ' ' || *after == '\t' || *after == '\r')) after++;
        if (after < e) return false;
    }
    *id = a, *idl = (int)(b - a), *url = u, *urll = (int)(ue - u);
    return true;
}

static void md_scan_refs(const char *s, const char *end) {
    bool in_fence = false;
    char fence = 0;
    for (const char *ln = s; ln < end;) {
        const char *le = memchr(ln, '\n', (size_t)(end - ln));
        if (!le) le = end;
        const char *e = le > ln && le[-1] == '\r' ? le - 1 : le;
        const char *l = ln;
        while (l < e && (*l == ' ' || *l == '\t')) l++;
        if (l < e && *l == '>') { l++; if (l < e && *l == ' ') l++; }
        const char *t = l;
        while (t < e && (*t == ' ' || *t == '\t')) t++;
        if (e - t >= 3 && (!strncmp(t, "```", 3) || !strncmp(t, "~~~", 3))) {
            if (!in_fence) in_fence = true, fence = *t;
            else if (*t == fence) in_fence = false;
        } else if (!in_fence) {
            const char *id, *u;
            int idl, ul;
            if (md_parse_ref_def(l, e, &id, &idl, &u, &ul)) {
                if (g_md.nrefs == g_md.cap_refs) {
                    g_md.cap_refs = g_md.cap_refs ? g_md.cap_refs * 2 : 16;
                    g_md.refs = xrealloc(g_md.refs, (size_t)g_md.cap_refs * sizeof *g_md.refs);
                }
                g_md.refs[g_md.nrefs++] = (MdRef){strndup(id, (size_t)idl), strndup(u, (size_t)ul), idl};
            }
        }
        ln = le < end ? le + 1 : end;
    }
    if (g_md.nrefs > 1) qsort(g_md.refs, (size_t)g_md.nrefs, sizeof *g_md.refs, md_ref_cmp);
}

static const char *md_ref_find(const char *id, int idl) {
    if (!g_md.nrefs || idl <= 0) return NULL;
    int lo = 0, hi = g_md.nrefs - 1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        int mlen = g_md.refs[mid].id_len;
        int c = strncasecmp(g_md.refs[mid].id, id, (size_t)MIN(mlen, idl));
        if (!c) c = mlen - idl;
        if (!c) return g_md.refs[mid].url;
        if (c < 0) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

// --- inline text: tokens (a word, or the part of one in one style, or an inline image) --------------------------

typedef struct { int off, len; u8 style; bool space; int url; int img, img_w; bool img_pct; } MdTok;

static struct { MdTok *t; int n, cap; char *buf; int nb, capb; bool space; } g_mt;

static void mt_reset(void) { g_mt.n = g_mt.nb = 0; g_mt.space = false; }

static int mt_cur = -1; // the token being added to (-1: none)

static void mt_put(char c, u8 style, int url) {
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { mt_cur = -1; g_mt.space = g_mt.n > 0; return; }
    if (mt_cur < 0 || g_mt.t[mt_cur].img >= 0 || g_mt.t[mt_cur].style != style || g_mt.t[mt_cur].url != url) {
        if (g_mt.n == g_mt.cap) { g_mt.cap = g_mt.cap ? g_mt.cap * 2 : 256; g_mt.t = xrealloc(g_mt.t, (size_t)g_mt.cap * sizeof *g_mt.t); }
        g_mt.t[g_mt.n] = (MdTok){g_mt.nb, 0, style, g_mt.space, url, -1, 0, false};
        mt_cur = g_mt.n++;
        g_mt.space = false;
    }
    if (g_mt.nb == g_mt.capb) { g_mt.capb = g_mt.capb ? g_mt.capb * 2 : 4096; g_mt.buf = xrealloc(g_mt.buf, (size_t)g_mt.capb); }
    g_mt.buf[g_mt.nb++] = c;
    g_mt.t[mt_cur].len++;
}

static void mt_put_img(int img, int img_w, bool img_pct, u8 style, int url) {
    if (g_mt.n == g_mt.cap) { g_mt.cap = g_mt.cap ? g_mt.cap * 2 : 256; g_mt.t = xrealloc(g_mt.t, (size_t)g_mt.cap * sizeof *g_mt.t); }
    g_mt.t[g_mt.n++] = (MdTok){0, 0, style, g_mt.space, url, img, img_w, img_pct};
    mt_cur = -1;
    g_mt.space = false;
}

static void mt_puts(const char *s, int n, u8 style, int url) { for (int i = 0; i < n; i++) mt_put(s[i], style, url); }

static void md_inline(const char *s, int n, u8 style, int url);

static void md_emit_image(const char *src, int slen, const char *alt, int alen, int img_w, bool img_pct, u8 style, int url) {
    int idx = slen > 0 ? md_img_request(src, slen) : -1;
    if (idx >= 0 && g_md.imgs[idx].state == MDI_READY && g_md.imgs[idx].tex) {
        mt_put_img(idx, img_w, img_pct, style, url);
        return;
    }
    mt_puts("[image", 6, style | MDS_DIM, url);
    if (alen > 0) { mt_put(':', style | MDS_DIM, url); mt_put(' ', style | MDS_DIM, url); md_inline(alt, alen, style | MDS_DIM, url); }
    mt_put(']', style | MDS_DIM, url);
}

static bool md_html_attr(const char *tag, int len, const char *name, const char **val, int *vlen) {
    int nl = (int)strlen(name);
    for (int i = 0; i < len;) {
        while (i < len && (tag[i] == ' ' || tag[i] == '\t' || tag[i] == '\n' || tag[i] == '\r' || tag[i] == '/')) i++;
        int ks = i;
        while (i < len && (isalnum((u8)tag[i]) || tag[i] == '-' || tag[i] == '_' || tag[i] == ':')) i++;
        int ke = i;
        while (i < len && (tag[i] == ' ' || tag[i] == '\t')) i++;
        const char *vs = NULL;
        int vl = 0;
        if (i < len && tag[i] == '=') {
            i++;
            while (i < len && (tag[i] == ' ' || tag[i] == '\t')) i++;
            if (i < len && (tag[i] == '"' || tag[i] == '\'')) {
                char q = tag[i++];
                vs = tag + i;
                while (i < len && tag[i] != q) i++;
                vl = (int)((tag + i) - vs);
                if (i < len && tag[i] == q) i++;
            } else {
                vs = tag + i;
                while (i < len && tag[i] != ' ' && tag[i] != '\t' && tag[i] != '\n' && tag[i] != '\r' && tag[i] != '>' &&
                       !(tag[i] == '/' && (i + 1 >= len || tag[i + 1] == '>')))
                    i++;
                vl = (int)((tag + i) - vs);
            }
        }
        if (ke - ks == nl && !strncasecmp(tag + ks, name, (size_t)nl) && vs) {
            *val = vs, *vlen = vl;
            return true;
        }
        if (ke == ks) i++;
    }
    return false;
}

static void md_parse_width(const char *s, int len, int *w, bool *pct) {
    *w = 0, *pct = false;
    while (len > 0 && (*s == ' ' || *s == '\t')) s++, len--;
    int v = 0, d = 0;
    while (d < len && isdigit((u8)s[d]) && d < 6) v = v * 10 + (s[d++] - '0');
    if (d == 0 || v <= 0) return;
    if (d < len && s[d] == '%') *w = CLAMP(v, 1, 100), *pct = true;
    else *w = CLAMP(v, 1, 4096), *pct = false;
}

static int md_url(const char *s, int n) {
    if (!(n > 7 && (!strncmp(s, "http://", 7) || !strncmp(s, "https://", 8) || !strncmp(s, "mailto:", 7)))) return -1;
    g_md.urls = xrealloc(g_md.urls, (size_t)(g_md.nurls + 1) * sizeof *g_md.urls);
    g_md.urls[g_md.nurls] = strndup(s, (size_t)n);
    return g_md.nurls++;
}

// Is there a closing delimiter d (length dl) after i, before the end? (Else it's just a character.)
static bool md_closes(const char *s, int n, int i, const char *d, int dl) {
    n = MIN(n, i + MD_SCAN);
    for (int j = i; j + dl <= n; j++) {
        if (s[j] == '\\') { j++; continue; }
        if (!strncmp(s + j, d, (size_t)dl) && j > i) return true;
    }
    return false;
}

static void md_inline(const char *s, int n, u8 style, int url);

static int md_entity(const char *s, int n, char *out) { // &amp; and friends: returns the length used, 0 if none
    static const char *const ents[][2] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&nbsp;", " "}, {"&copy;", "(c)"}};
    for (size_t i = 0; i < ARRAY_COUNT(ents); i++) {
        int l = (int)strlen(ents[i][0]);
        if (n >= l && !strncmp(s, ents[i][0], (size_t)l)) { strcpy(out, ents[i][1]); return l; }
    }
    return 0;
}

static int g_md_depth; // md_inline's nesting

static void md_inline_in(const char *s, int n, u8 style, int url);

static void md_inline(const char *s, int n, u8 style, int url) {
    if (g_md_depth >= MD_DEPTH) { mt_puts(s, n, style, url); return; }
    g_md_depth++;
    md_inline_in(s, n, style, url);
    g_md_depth--;
}

static void md_inline_in(const char *s, int n, u8 style, int url) {
    for (int i = 0; i < n;) {
        char c = s[i];
        int lim = MIN(n, i + MD_SCAN); // (the closing one is looked for this far)
        bool alnum_before = i > 0 && isalnum((unsigned char)s[i - 1]);
        if (c == '\\' && i + 1 < n && ispunct((unsigned char)s[i + 1])) { mt_put(s[i + 1], style, url); i += 2; continue; }
        if (c == '`') { // code: up to the same number of backticks
            int k = 0;
            while (i + k < n && s[i + k] == '`') k++;
            int j = i + k;
            for (; j + k <= lim; j++) {
                int m = 0;
                while (j + m < n && s[j + m] == '`') m++;
                if (m == k) break;
                if (m) j += m - 1;
            }
            if (j + k <= lim) {
                int a = i + k, b = j;
                if (b - a >= 2 && s[a] == ' ' && s[b - 1] == ' ') a++, b--;
                for (int q = a; q < b; q++) mt_put(s[q] == ' ' ? '\x01' : s[q], style | MDS_CODE, url); // (spaces kept in code)
                i = j + k;
                continue;
            }
        }
        if ((c == '*' || c == '_') && i + 1 < n && s[i + 1] == c && !(c == '_' && alnum_before)) {
            char d[3] = {c, c, 0};
            if (md_closes(s, n, i + 2, d, 2)) {
                int j = i + 2;
                while (j + 1 < n && !(s[j] == c && s[j + 1] == c)) j += s[j] == '\\' ? 2 : 1;
                md_inline(s + i + 2, j - i - 2, style | MDS_BOLD, url);
                i = j + 2;
                continue;
            }
        }
        if ((c == '*' || c == '_') && !(c == '_' && alnum_before) && i + 1 < n && s[i + 1] != ' ') {
            char d[2] = {c, 0};
            int j = i + 1;
            while (j < lim && !(s[j] == c && s[j - 1] != ' ' && !(j + 1 < n && s[j + 1] == c && c == '*'))) j += s[j] == '\\' ? 2 : 1;
            if (j < lim && md_closes(s, n, i + 1, d, 1) && !(c == '_' && j + 1 < n && isalnum((unsigned char)s[j + 1]))) {
                md_inline(s + i + 1, j - i - 1, style | MDS_ITALIC, url);
                i = j + 1;
                continue;
            }
        }
        if (c == '~' && i + 1 < n && s[i + 1] == '~' && md_closes(s, n, i + 2, "~~", 2)) {
            int j = i + 2;
            while (j + 1 < n && !(s[j] == '~' && s[j + 1] == '~')) j++;
            md_inline(s + i + 2, j - i - 2, style | MDS_STRIKE, url);
            i = j + 2;
            continue;
        }
        // Obsidian / wiki-style embed: ![[file.png]] or ![[file.png|400]] or ![[file.png|alt]]
        if (c == '!' && i + 2 < n && s[i + 1] == '[' && s[i + 2] == '[') {
            int j = i + 3;
            while (j + 1 < lim && !(s[j] == ']' && s[j + 1] == ']')) j++;
            if (j + 1 < lim && s[j] == ']' && s[j + 1] == ']') {
                const char *src = s + i + 3, *bar = memchr(src, '|', (size_t)(j - (i + 3)));
                int slen = bar ? (int)(bar - src) : j - (i + 3);
                const char *alt = src;
                int alen = slen, iw = 0;
                bool pct = false;
                if (bar) {
                    const char *r = bar + 1;
                    int rl = j - (int)(r - s), dl = rl > 0 && r[rl - 1] == '%' ? rl - 1 : rl;
                    bool digits = dl > 0;
                    for (int k = 0; k < dl && digits; k++) if (!isdigit((u8)r[k])) digits = false;
                    if (digits) md_parse_width(r, rl, &iw, &pct);
                    else alt = r, alen = rl;
                }
                md_emit_image(src, slen, alt, alen, iw, pct, style, url);
                i = j + 2;
                continue;
            }
        }
        if (c == '[' || (c == '!' && i + 1 < n && s[i + 1] == '[')) { // [text](url), ![alt](src), [text][ref], ![alt][ref]
            bool img = c == '!';
            int a = i + (img ? 2 : 1), depth = 1, j = a;
            for (; j < lim && depth; j++) depth += s[j] == '[' ? 1 : s[j] == ']' ? -1 : 0;
            if (!depth) {
                int te = j - 1, ue = -1, us = j + 1, lim2 = MIN(n, j + MD_SCAN);
                bool is_ref = false;
                if (j < n && s[j] == '(') {
                    int d2 = 1, q = j + 1;
                    for (; q < lim2 && d2; q++) d2 += s[q] == '(' ? 1 : s[q] == ')' ? -1 : 0;
                    if (!d2) ue = q - 1;
                } else if (j < n && s[j] == '[') {
                    const char *e = memchr(s + j, ']', (size_t)(lim2 - j));
                    if (e) ue = (int)(e - s), is_ref = true;
                }
                if (ue >= 0 || !img) {
                    int end = ue >= 0 ? ue + 1 : j;
                    const char *u = "";
                    int ul = 0;
                    if (ue >= 0) {
                        if (is_ref) {
                            const char *rid = ue > us ? s + us : s + a;
                            int rlen = ue > us ? ue - us : te - a;
                            const char *ru = md_ref_find(rid, rlen);
                            if (ru) u = ru, ul = (int)strlen(ru);
                        } else {
                            u = s + us, ul = ue - us;
                            while (ul > 0 && (*u == ' ' || *u == '\t')) u++, ul--;
                            if (ul > 0 && *u == '<') {
                                const char *gt = memchr(u + 1, '>', (size_t)(ul - 1));
                                if (gt) u++, ul = (int)(gt - u);
                            } else {
                                const char *sp = memchr(u, ' ', (size_t)ul); // (a "title" after the URL)
                                if (sp) ul = (int)(sp - u);
                            }
                        }
                    }
                    if (img) {
                        md_emit_image(u, ul, s + a, te - a, 0, false, style, url);
                    } else if (ue >= 0) {
                        md_inline(s + a, te - a, style | MDS_LINK, md_url(u, ul));
                    } else { mt_put('[', style, url); i++; continue; } // ([text] alone: as written)
                    i = end;
                    continue;
                }
            }
        }
        if (c == '<') { // <https://...> a link; <img ...> local image; other <tag ...> dropped
            const char *e = memchr(s + i, '>', (size_t)(lim - i));
            if (e) {
                int l = (int)(e - s) - i - 1;
                if (l > 7 && (!strncmp(s + i + 1, "http://", 7) || !strncmp(s + i + 1, "https://", 8))) {
                    md_inline(s + i + 1, l, style | MDS_LINK, md_url(s + i + 1, l));
                    i += l + 2;
                    continue;
                }
                if (l >= 4 && !strncasecmp(s + i + 1, "img", 3) && (s[i + 4] == ' ' || s[i + 4] == '\t' || s[i + 4] == '\n' || s[i + 4] == '\r' || s[i + 4] == '/')) {
                    const char *src = NULL, *alt = "", *ws = NULL;
                    int slen = 0, alen = 0, wlen = 0, iw = 0;
                    bool pct = false;
                    md_html_attr(s + i + 4, l - 3, "src", &src, &slen);
                    md_html_attr(s + i + 4, l - 3, "alt", &alt, &alen);
                    if (md_html_attr(s + i + 4, l - 3, "width", &ws, &wlen)) md_parse_width(ws, wlen, &iw, &pct);
                    if (src && slen > 0) md_emit_image(src, slen, alt, alen, iw, pct, style, url);
                    i += l + 2;
                    continue;
                }
                if (l > 0 && (isalpha((unsigned char)s[i + 1]) || s[i + 1] == '/' || s[i + 1] == '!')) { i += l + 2; continue; }
            }
        }
        if (c == '&') {
            char out[8];
            int l = md_entity(s + i, n - i, out);
            if (l) { mt_puts(out, (int)strlen(out), style, url); i += l; continue; }
        }
        mt_put(c, style, url);
        i++;
    }
}

// The tokens of a piece of text (inline code's spaces, kept out of the word breaks, become spaces again).
static void md_tokens(const char *t, int n, u8 style) {
    mt_reset(), mt_cur = -1;
    md_inline(t, n, style, -1);
    for (int i = 0; i < g_mt.nb; i++) if (g_mt.buf[i] == '\x01') g_mt.buf[i] = ' ';
}

// --- layout -----------------------------------------------------------------------------------------------------

static void md_box(u8 kind, f32 x, f32 y, f32 w, f32 h) {
    if (g_md.nboxes == g_md.cap_boxes) { g_md.cap_boxes = g_md.cap_boxes ? g_md.cap_boxes * 2 : 64; g_md.boxes = xrealloc(g_md.boxes, (size_t)g_md.cap_boxes * sizeof *g_md.boxes); }
    g_md.boxes[g_md.nboxes++] = (MdBox){kind, x, y, w, h};
}

static void md_ibox(int img, int url, f32 x, f32 y, f32 w, f32 h) {
    if (g_md.niboxes == g_md.cap_iboxes) { g_md.cap_iboxes = g_md.cap_iboxes ? g_md.cap_iboxes * 2 : 16; g_md.iboxes = xrealloc(g_md.iboxes, (size_t)g_md.cap_iboxes * sizeof *g_md.iboxes); }
    g_md.iboxes[g_md.niboxes++] = (MdImgBox){img, url, x, y, w, h};
}

static void md_img_size(const MdImg *im, int img_w, bool img_pct, f32 avail, f32 *ow, f32 *oh) {
    avail = MAX(1.f, avail);
    f32 nw = (f32)MAX(1, im->src_w), nh = (f32)MAX(1, im->src_h);
    f32 dw = img_w > 0 ? (img_pct ? avail * ((f32)img_w / 100.f) : S((f32)img_w)) : nw * A.scale;
    if (dw > avail) dw = avail;
    f32 dh = dw * (nh / nw);
    *ow = MAX(1.f, roundf(dw));
    *oh = MAX(1.f, roundf(dh));
}

static void md_run(int font, u32 col, u8 style, f32 x, f32 y, f32 w, const char *s, int len, int url) {
    if (g_md.nruns == g_md.cap_runs) { g_md.cap_runs = g_md.cap_runs ? g_md.cap_runs * 2 : 512; g_md.runs = xrealloc(g_md.runs, (size_t)g_md.cap_runs * sizeof *g_md.runs); }
    if (g_md.ntxt + len > g_md.cap_txt) { g_md.cap_txt = MAX(g_md.cap_txt * 2, g_md.ntxt + len + 4096); g_md.txt = xrealloc(g_md.txt, (size_t)g_md.cap_txt); }
    memcpy(g_md.txt + g_md.ntxt, s, (size_t)len);
    for (int i = 0; i < len; i++) if (g_md.txt[g_md.ntxt + i] == '\x01') g_md.txt[g_md.ntxt + i] = ' ';
    g_md.runs[g_md.nruns++] = (MdRun){font, col, style, x, y, w, g_md.ntxt, len, url};
    g_md.ntxt += len;
}

// A line of a code block, wrapped to the block's width (at a space when one is near the end, else mid-word) so a long
// line stays inside its box; continuation lines are indented a little. Returns y under it.
static f32 md_code_line(Font *mf, const char *s, int len, f32 x, f32 y, f32 maxw, f32 lh) {
    f32 ind = 0;
    while (len > 0) {
        int n = text_fit_len(mf, s, len, MAX(maxw - ind, S(40)));
        if (n <= 0) { n = 1; while (n < len && ((u8)s[n] & 0xC0) == 0x80) n++; } // (not even one character fits: one anyway)
        if (n < len) { // break after the last space in the latter part of the piece, when there is one
            for (int k = n; k > n / 2; k--)
                if (s[k - 1] == ' ') { n = k; break; }
        }
        md_run(MDF_MONO, COL_TEXT2, MDS_CODE | 0x80, x + ind, y, text_width(mf, s, n), s, n, -1); // (0x80: in a block)
        s += n, len -= n, y += lh;
        if (len > 0 && !ind) ind = text_width(mf, "  ", 2);
        while (len > 0 && *s == ' ') s++, len--; // (a wrapped line doesn't start with the space it broke at)
    }
    return y;
}

static int md_tok_font(u8 style, int base) {
    if (style & MDS_CODE) return MDF_MONO;
    if (base >= MDF_H1) return base;
    if (style & MDS_BOLD) return MDF_BOLD;
    if (style & MDS_ITALIC) return MDF_ITALIC;
    return base;
}

static u32 md_tok_col(u8 style, u32 base) {
    if (style & MDS_LINK) return COL_ACCENT;
    if (style & MDS_DIM) return COL_TEXT_DIM;
    return base;
}

// Flows the tokens from x0 to x1 starting at y; returns the y under the last line.
static f32 md_flow(f32 x0, f32 x1, f32 y, int base, u32 col) {
    Font *bf = md_font(base);
    f32 lh = roundf(bf->line_h * (base >= MDF_H1 ? 1.25f : 1.45f)), x = x0, sp = text_width(bf, " ", 1);
    f32 avail = MAX(1.f, x1 - x0);
    int r0 = g_md.nruns, ib0 = g_md.niboxes;
    f32 cur_h = lh;
    bool has_text = false, has_tall_img = false, has_any = false;
#define MD_END_LINE()                                                                                                  \
    do {                                                                                                               \
        if (has_any) {                                                                                                 \
            if (cur_h > lh)                                                                                            \
                for (int _r = r0; _r < g_md.nruns; _r++) g_md.runs[_r].y += roundf((cur_h - lh) * 0.5f);               \
            for (int _b = ib0; _b < g_md.niboxes; _b++) g_md.iboxes[_b].y += roundf((cur_h - g_md.iboxes[_b].h) * 0.5f); \
            y += cur_h + (has_tall_img ? roundf(S(6)) : 0);                                                            \
            x = x0, r0 = g_md.nruns, ib0 = g_md.niboxes, cur_h = lh;                                                   \
            has_text = has_tall_img = has_any = false;                                                                 \
        }                                                                                                              \
    } while (0)
    for (int i = 0; i < g_mt.n;) {
        if (g_mt.t[i].img >= 0) {
            MdTok *t = &g_mt.t[i];
            MdImg *im = &g_md.imgs[t->img];
            f32 dw, dh;
            md_img_size(im, t->img_w, t->img_pct, avail, &dw, &dh);
            bool tall = dh > lh * 1.5f;
            if (tall && has_text) MD_END_LINE();
            f32 lead = has_any ? (tall ? roundf(S(8)) : (t->space ? sp : 0)) : 0;
            if (has_any && x + lead + dw > x1) { MD_END_LINE(); lead = 0; }
            x += lead;
            md_ibox(t->img, t->url, x, y, dw, dh);
            x += dw;
            if (dh > cur_h) cur_h = dh;
            if (tall) has_tall_img = true;
            has_any = true;
            i++;
            continue;
        }
        if (has_tall_img) MD_END_LINE();
        int j = i + 1; // the group of text tokens without spaces between
        f32 gw = 0;
        while (j < g_mt.n && !g_mt.t[j].space && g_mt.t[j].img < 0) j++;
        for (int k = i; k < j; k++) gw += text_width(md_font(md_tok_font(g_mt.t[k].style, base)), g_mt.buf + g_mt.t[k].off, g_mt.t[k].len);
        f32 lead = g_mt.t[i].space && has_any ? sp : 0;
        if (has_any && x + lead + gw > x1) { MD_END_LINE(); lead = 0; }
        x += lead;
        for (int k = i; k < j; k++) {
            MdTok *t = &g_mt.t[k];
            int fi = md_tok_font(t->style, base);
            Font *f = md_font(fi);
            f32 w = text_width(f, g_mt.buf + t->off, t->len);
            md_run(fi, md_tok_col(t->style, col), t->style, x, roundf(y + (lh - f->line_h) * 0.5f), w, g_mt.buf + t->off, t->len, t->url);
            x += w;
        }
        has_text = has_any = true;
        i = j;
    }
    MD_END_LINE();
#undef MD_END_LINE
    return y;
}

static bool md_blank(const char *l, int n) {
    for (int i = 0; i < n; i++) if (l[i] != ' ' && l[i] != '\t' && l[i] != '\r') return false;
    return true;
}

static int md_indent(const char *l, int n) { // leading spaces (a tab counts 4)
    int k = 0;
    for (int i = 0; i < n && (l[i] == ' ' || l[i] == '\t'); i++) k += l[i] == '\t' ? 4 : 1;
    return k;
}

static const char *md_skip_ws(const char *l, const char *e) { while (l < e && (*l == ' ' || *l == '\t')) l++; return l; }

static bool md_rule(const char *l, const char *e) { // ---, ***, ___ (3 or more, spaces allowed)
    l = md_skip_ws(l, e);
    if (l >= e || (*l != '-' && *l != '*' && *l != '_')) return false;
    char c = *l;
    int k = 0;
    for (; l < e; l++) {
        if (*l == c) k++;
        else if (*l != ' ' && *l != '\t' && *l != '\r') return false;
    }
    return k >= 3;
}

// A list item's marker: returns where its text starts (NULL: not one); *num: the number (0 for a bullet).
static const char *md_item(const char *l, const char *e, int *num) {
    l = md_skip_ws(l, e);
    *num = 0;
    if (l + 1 < e && (*l == '-' || *l == '*' || *l == '+') && (l[1] == ' ' || l[1] == '\t')) return l + 2;
    if (l + 1 == e && (*l == '-' || *l == '*' || *l == '+')) return e;
    const char *d = l;
    while (d < e && isdigit((unsigned char)*d) && d - l < 9) d++;
    if (d > l && d + 1 < e && (*d == '.' || *d == ')') && (d[1] == ' ' || d[1] == '\t')) { *num = atoi(l); return d + 2; }
    return NULL;
}

static bool md_table_sep(const char *l, const char *e) { // |---|:--:|
    bool dash = false;
    for (; l < e; l++) {
        if (*l == '-') dash = true;
        else if (*l != '|' && *l != ':' && *l != ' ' && *l != '\t' && *l != '\r') return false;
    }
    return dash;
}

static int md_cells(const char *l, const char *e, const char **cs, int *cl, int max) { // splits a table row
    l = md_skip_ws(l, e);
    while (e > l && (e[-1] == ' ' || e[-1] == '\r')) e--;
    if (l < e && *l == '|') l++;
    if (e > l && e[-1] == '|') e--;
    int n = 0;
    while (l <= e && n < max) {
        const char *p = l;
        while (p < e && !(*p == '|' && (p == l || p[-1] != '\\'))) p++;
        const char *a = md_skip_ws(l, p), *b = p;
        while (b > a && (b[-1] == ' ' || b[-1] == '\t')) b--;
        cs[n] = a, cl[n] = (int)(b - a), n++;
        if (p >= e) break;
        l = p + 1;
    }
    return n;
}

static void md_layout(f32 W) {
    md_free_layout();
    g_md.built_w = W, g_md.built_px = md_px(MDF_BODY);
    const char *s = g_md.src, *end = s + strlen(s);
    md_scan_refs(s, end);
    Font *body = md_font(MDF_BODY);
    f32 y = 0, para_gap = roundf(body->line_h * 0.7f), ind = roundf(S(22));
    // a paragraph's text, gathered line by line
    char *para = NULL;
    int np = 0, capp = 0, para_base = MDF_BODY;
    f32 para_x0 = 0;
    u32 para_col = COL_TEXT;
    bool para_open = false;
    f32 quote_y = 0;
#define MD_FLUSH()                                                                                                     \
    do {                                                                                                               \
        if (para_open) {                                                                                               \
            md_tokens(para, np, 0);                                                                                    \
            if (g_mt.n) y = md_flow(para_x0, W, y, para_base, para_col) + para_gap; /* (HTML only: nothing) */       \
            np = 0, para_open = false;                                                                                 \
        }                                                                                                              \
    } while (0)
    const char *ln = s;
    if (!strncmp(s, "---\n", 4) || !strncmp(s, "---\r\n", 5)) { // front matter (YAML between --- lines): not shown
        for (const char *q = strchr(s, '\n'); q && q < end; q = strchr(q + 1, '\n'))
            if (!strncmp(q + 1, "---", 3) && (q[4] == '\n' || q[4] == '\r' || !q[4])) { ln = strchr(q + 1, '\n'); ln = ln ? ln + 1 : end; break; }
    }
    bool in_quote = false;
    while (ln < end) {
        const char *le = memchr(ln, '\n', (size_t)(end - ln));
        if (!le) le = end;
        const char *next = le < end ? le + 1 : end;
        const char *l = ln, *e = le;
        if (e > l && e[-1] == '\r') e--;
        // quotes: "> " lines (their text goes through the same rules, indented, with a bar)
        const char *q = md_skip_ws(l, e);
        bool quote = q < e && *q == '>';
        if (quote) { l = q + 1; if (l < e && *l == ' ') l++; }
        if (quote != in_quote) {
            MD_FLUSH();
            if (quote) quote_y = y - para_gap * 0.3f;
            else md_box(MDB_QUOTE, 0, quote_y, roundf(S(3)), y - para_gap - quote_y + para_gap * 0.3f);
            in_quote = quote;
        }
        f32 x0 = quote ? ind : 0;
        u32 col = quote ? COL_TEXT_DIM : COL_TEXT;
        const char *t = md_skip_ws(l, e);
        int num;
        const char *it;
        if (md_blank(l, (int)(e - l))) { MD_FLUSH(); ln = next; continue; }
        // reference link/image definition ([id]: url): consumed by md_scan_refs, not shown as text
        {
            const char *rid, *ru;
            int ridl, rul;
            if (!para_open && md_parse_ref_def(l, e, &rid, &ridl, &ru, &rul)) { ln = next; continue; }
        }
        // fenced code
        if ((e - t >= 3) && (!strncmp(t, "```", 3) || !strncmp(t, "~~~", 3))) {
            MD_FLUSH();
            char fence = *t;
            Font *mf = md_font(MDF_MONO);
            f32 lh = roundf(mf->line_h * 1.35f), pad = roundf(S(10)), y0 = y;
            y += pad;
            const char *cl = next;
            while (cl < end) {
                const char *ce = memchr(cl, '\n', (size_t)(end - cl));
                if (!ce) ce = end;
                const char *ct = md_skip_ws(cl, ce);
                if (ce - ct >= 3 && ct[0] == fence && ct[1] == fence && ct[2] == fence) { cl = ce < end ? ce + 1 : end; break; }
                int len = (int)(ce - cl);
                if (len && cl[len - 1] == '\r') len--;
                char exp[1024];
                int o = 0;
                for (int i = 0; i < len && o < (int)sizeof exp - 5; i++) {
                    if (cl[i] == '\t') for (int k = 0; k < 4; k++) exp[o++] = ' ';
                    else exp[o++] = cl[i];
                }
                y = o ? md_code_line(mf, exp, o, x0 + pad, y, W - x0 - pad * 2, lh) : y + lh;
                cl = ce < end ? ce + 1 : end;
            }
            y += pad;
            md_box(MDB_CODE, x0, y0, W - x0, y - y0);
            y += para_gap;
            ln = cl;
            continue;
        }
        // headings: # to ######
        if (*t == '#') {
            int lv = 0;
            while (t + lv < e && t[lv] == '#') lv++;
            if (lv <= 6 && (t + lv == e || t[lv] == ' ')) {
                MD_FLUSH();
                const char *h = md_skip_ws(t + lv, e), *he = e;
                while (he > h && (he[-1] == '#' || he[-1] == ' ')) he--;
                int base = lv == 1 ? MDF_H1 : lv == 2 ? MDF_H2 : lv == 3 ? MDF_H3 : MDF_BOLD;
                y += lv <= 2 && y > 0 ? para_gap * 0.8f : 0;
                md_tokens(h, (int)(he - h), 0);
                y = md_flow(x0, W, y, base, COL_TEXT_STRONG);
                if (lv <= 2) { md_box(MDB_RULE, x0, y + roundf(S(4)), W - x0, 1); y += roundf(S(8)); }
                y += para_gap * 0.7f;
                ln = next;
                continue;
            }
        }
        // setext headings: a line of === or --- under a paragraph's one line
        if (para_open && !memchr(para, '\n', (size_t)np) && t < e && (*t == '=' || *t == '-')) {
            const char *z = t;
            while (z < e && *z == *t) z++;
            if (md_blank(z, (int)(e - z)) && z - t >= 2) {
                int base = *t == '=' ? MDF_H1 : MDF_H2;
                md_tokens(para, np, 0);
                np = 0, para_open = false;
                y += y > 0 ? para_gap * 0.8f : 0;
                y = md_flow(x0, W, y, base, COL_TEXT_STRONG);
                md_box(MDB_RULE, x0, y + roundf(S(4)), W - x0, 1);
                y += roundf(S(8)) + para_gap * 0.7f;
                ln = next;
                continue;
            }
        }
        if (md_rule(l, e)) { MD_FLUSH(); md_box(MDB_RULE, x0, y + para_gap * 0.5f, W - x0, 1); y += para_gap * 1.5f; ln = next; continue; }
        // tables: a row, then a |---| line
        if (memchr(t, '|', (size_t)(e - t)) && next < end) {
            const char *l2 = next, *e2 = memchr(l2, '\n', (size_t)(end - l2));
            if (!e2) e2 = end;
            if (md_table_sep(l2, e2)) {
                MD_FLUSH();
                enum { MAXC = 16, MAXR = 400 };
                const char *rows_s[MAXR][MAXC];
                int rows_l[MAXR][MAXC], ncol[MAXR], nr = 0, cols = 0;
                ncol[nr] = md_cells(t, e, rows_s[nr], rows_l[nr], MAXC), cols = ncol[nr], nr++;
                const char *rl = e2 < end ? e2 + 1 : end;
                while (rl < end && nr < MAXR) {
                    const char *re = memchr(rl, '\n', (size_t)(end - rl));
                    if (!re) re = end;
                    if (md_blank(rl, (int)(re - rl)) || !memchr(rl, '|', (size_t)(re - rl))) break;
                    ncol[nr] = md_cells(rl, re, rows_s[nr], rows_l[nr], MAXC);
                    cols = MAX(cols, ncol[nr]);
                    nr++;
                    rl = re < end ? re + 1 : end;
                }
                // column widths: what the cells need on one line (cw), and at least their longest word (cmin). Too wide:
                // each column gets its longest word, the room left is shared evenly, a column taking no more than it needs
                // (so a narrow column like a key's stays whole beside a long description, not squeezed into it)
                f32 cw[MAXC] = {0}, cmin[MAXC] = {0}, pad = roundf(S(8)), sum = 0;
                for (int r = 0; r < nr; r++)
                    for (int c = 0; c < ncol[r]; c++) {
                        md_tokens(rows_s[r][c], rows_l[r][c], r ? 0 : MDS_BOLD);
                        f32 w = 0, word = 0;
                        for (int k = 0; k < g_mt.n; k++) {
                            f32 tw;
                            if (g_mt.t[k].img >= 0) {
                                f32 dw, dh;
                                md_img_size(&g_md.imgs[g_mt.t[k].img], g_mt.t[k].img_w, g_mt.t[k].img_pct, S(240), &dw, &dh);
                                tw = dw;
                                cmin[c] = MAX(cmin[c], MIN(dw, S(64)) + pad * 2);
                                word = 0;
                            } else {
                                tw = text_width(md_font(md_tok_font(g_mt.t[k].style, MDF_BODY)), g_mt.buf + g_mt.t[k].off, g_mt.t[k].len);
                                if (g_mt.t[k].space) word = 0;
                                word += tw;
                                cmin[c] = MAX(cmin[c], word + pad * 2);
                            }
                            w += tw + (g_mt.t[k].space ? text_width(body, " ", 1) : 0);
                        }
                        cw[c] = MAX(cw[c], w + pad * 2);
                    }
                for (int c = 0; c < cols; c++) sum += cw[c];
                f32 avail = W - x0, k = 1.f;
                if (sum > avail) {
                    f32 smin = 0;
                    for (int c = 0; c < cols; c++) smin += cmin[c];
                    if (smin >= avail) { // not even the longest words fit: those, shrunk alike
                        for (int c = 0; c < cols; c++) cw[c] = cmin[c];
                        k = avail / smin;
                    } else {
                        f32 got[MAXC], left = avail - smin;
                        bool done[MAXC] = {0};
                        for (int c = 0; c < cols; c++) got[c] = cmin[c];
                        for (int open = cols; open > 0 && left > 0.5f;) { // water-filling: equal shares, capped at the need
                            f32 share = left / (f32)open;
                            bool capped = false;
                            for (int c = 0; c < cols; c++)
                                if (!done[c] && cw[c] - got[c] <= share) { left -= cw[c] - got[c], got[c] = cw[c], done[c] = true, open--, capped = true; }
                            if (!capped) {
                                for (int c = 0; c < cols; c++) if (!done[c]) got[c] += share;
                                left = 0;
                            }
                        }
                        for (int c = 0; c < cols; c++) cw[c] = got[c];
                    }
                    sum = 0;
                    for (int c = 0; c < cols; c++) sum += cw[c];
                }
                f32 rh = roundf(body->line_h * 1.6f), y0 = y;
                for (int r = 0; r < nr; r++) {
                    f32 cx = x0, rowh = rh;
                    if (!r) md_box(MDB_CELL_HEAD, x0, y, sum * k, rh);
                    for (int c = 0; c < cols; c++) {
                        f32 w = roundf(cw[c] * k);
                        if (c < ncol[r]) {
                            md_tokens(rows_s[r][c], rows_l[r][c], r ? 0 : MDS_BOLD);
                            f32 yb = md_flow(cx + pad, cx + w - pad, y + roundf((rh - body->line_h * 1.45f) * 0.5f), MDF_BODY, r ? COL_TEXT : COL_TEXT_STRONG);
                            rowh = MAX(rowh, yb - y + roundf((rh - body->line_h * 1.45f) * 0.5f));
                        }
                        cx += w;
                    }
                    y += rowh;
                    md_box(MDB_GRID, x0, y, sum * k, 1);
                }
                md_box(MDB_GRID, x0, y0, sum * k, 1);
                y += para_gap;
                ln = rl;
                continue;
            }
        }
        // list items (nested by indentation; task boxes)
        if ((it = md_item(l, e, &num))) {
            MD_FLUSH();
            int depth = md_indent(l, (int)(e - l)) / 2;
            depth = MIN(depth, 8);
            f32 ix = x0 + ind * (f32)(depth + 1) + (depth ? 0 : 0), mx = ix - ind;
            const char *tt = it;
            Font *bf = md_font(MDF_BODY);
            f32 lh = roundf(bf->line_h * 1.45f);
            if (e - tt >= 3 && tt[0] == '[' && (tt[1] == ' ' || tt[1] == 'x' || tt[1] == 'X') && tt[2] == ']') {
                f32 bs = roundf(bf->line_h * 0.8f);
                md_box(tt[1] == ' ' ? MDB_BOX : MDB_BOX_ON, mx + roundf(S(2)), roundf(y + (lh - bs) * 0.5f), bs, bs);
                tt += 3;
                ix += roundf(S(6));
            } else if (num) {
                char nb[16];
                int k2 = snprintf(nb, sizeof nb, "%d.", num);
                md_run(MDF_BODY, COL_TEXT_DIM, 0, mx, roundf(y + (lh - bf->line_h) * 0.5f), text_width(bf, nb, k2), nb, k2, -1);
            } else {
                f32 d = roundf(S(depth ? 5 : 6));
                md_box(MDB_BULLET, mx + roundf(S(4)), roundf(y + (lh - d) * 0.5f), d, d);
            }
            // the item's text: this line and the lines that continue it (not blank, not another block)
            np = 0;
            const char *cl = next;
            int tl = (int)(e - tt);
            if (np + tl + 1 > capp) { capp = (np + tl + 1) * 2; para = xrealloc(para, (size_t)capp); }
            memcpy(para + np, tt, (size_t)tl), np += tl;
            while (cl < end) {
                const char *ce = memchr(cl, '\n', (size_t)(end - cl));
                if (!ce) ce = end;
                const char *ct = md_skip_ws(cl, ce);
                int dummy;
                if (md_blank(cl, (int)(ce - cl)) || md_item(cl, ce, &dummy) || *ct == '#' || *ct == '>' || !strncmp(ct, "```", 3) || md_rule(cl, ce)) break;
                int cl2 = (int)(ce - ct);
                if (np + cl2 + 2 > capp) { capp = (np + cl2 + 2) * 2; para = xrealloc(para, (size_t)capp); }
                para[np++] = '\n';
                memcpy(para + np, ct, (size_t)cl2), np += cl2;
                cl = ce < end ? ce + 1 : end;
            }
            md_tokens(para, np, 0);
            np = 0;
            y = md_flow(ix, W, y, MDF_BODY, col) + roundf(S(3));
            // a blank line after the list ends it with the paragraph gap
            const char *nb2 = cl;
            if (nb2 < end) {
                const char *ne = memchr(nb2, '\n', (size_t)(end - nb2));
                if (!ne) ne = end;
                int dummy;
                if (md_blank(nb2, (int)(ne - nb2)) || !md_item(nb2, ne, &dummy)) y += para_gap - roundf(S(3));
            }
            ln = cl;
            continue;
        }
        // indented code (4 spaces, not in a paragraph)
        if (!para_open && md_indent(l, (int)(e - l)) >= 4) {
            Font *mf = md_font(MDF_MONO);
            f32 lh = roundf(mf->line_h * 1.35f), pad = roundf(S(10)), y0 = y;
            y += pad;
            const char *cl = ln;
            while (cl < end) {
                const char *ce = memchr(cl, '\n', (size_t)(end - cl));
                if (!ce) ce = end;
                if (!md_blank(cl, (int)(ce - cl)) && md_indent(cl, (int)(ce - cl)) < 4) break;
                const char *a = cl;
                for (int k = 0; k < 4 && a < ce && *a == ' '; k++) a++;
                int len = (int)(ce - a);
                if (len && a[len - 1] == '\r') len--;
                y = len ? md_code_line(mf, a, len, x0 + pad, y, W - x0 - pad * 2, lh) : y + lh;
                cl = ce < end ? ce + 1 : end;
            }
            while (y - lh > y0 + pad && g_md.nruns && g_md.runs[g_md.nruns - 1].y < y - lh - 1) y -= lh; // (trailing blank lines)
            y += pad;
            md_box(MDB_CODE, x0, y0, W - x0, y - y0);
            y += para_gap;
            ln = cl;
            continue;
        }
        // a paragraph line
        if (!para_open) { para_open = true, np = 0, para_x0 = x0, para_base = MDF_BODY, para_col = col; }
        int tl = (int)(e - t);
        if (np + tl + 2 > capp) { capp = (np + tl + 2) * 2; para = xrealloc(para, (size_t)capp); }
        if (np) para[np++] = '\n';
        memcpy(para + np, t, (size_t)tl), np += tl;
        ln = next;
    }
    MD_FLUSH();
    if (in_quote) md_box(MDB_QUOTE, 0, quote_y, roundf(S(3)), y - para_gap - quote_y + para_gap * 0.3f);
#undef MD_FLUSH
    free(para);
    g_md.total_h = y;
}

// --- drawing and input ------------------------------------------------------------------------------------------

static bool mdv_has_sel(void) {
    return g_md.state == MD_READY && g_md.sel_a_r >= 0 && g_md.sel_b_r >= 0 &&
           (g_md.sel_a_r != g_md.sel_b_r || g_md.sel_a_o != g_md.sel_b_o);
}

static void mdv_sel_bounds(int *lr, int *lo, int *hr, int *ho) {
    if (g_md.sel_a_r < g_md.sel_b_r || (g_md.sel_a_r == g_md.sel_b_r && g_md.sel_a_o <= g_md.sel_b_o)) {
        *lr = g_md.sel_a_r; *lo = g_md.sel_a_o; *hr = g_md.sel_b_r; *ho = g_md.sel_b_o;
    } else {
        *lr = g_md.sel_b_r; *lo = g_md.sel_b_o; *hr = g_md.sel_a_r; *ho = g_md.sel_a_o;
    }
}

static int mdv_char_at(Font *f, const char *s, int len, f32 rx, f32 x) {
    f32 dx = x - rx;
    if (dx <= 0) return 0;
    int off = 0;
    f32 prev = 0;
    while (off < len) {
        int next = off + 1;
        while (next < len && ((u8)s[next] & 0xC0) == 0x80) next++;
        f32 w = text_width(f, s, next);
        if (dx < (prev + w) * 0.5f) return off;
        prev = w;
        off = next;
    }
    return len;
}

static bool mdv_hit(f32 x, f32 y, int *out_r, int *out_o) {
    if (g_md.state != MD_READY || !g_md.nruns) return false;
    f32 dx = x - g_md.ox, dy = y - g_md.oy;
    int best_r = -1;
    f32 best_d = 1e30f;
    for (int i = 0; i < g_md.nruns; i++) {
        MdRun *r = &g_md.runs[i];
        Font *f = md_font(r->font);
        if (dy >= r->y - S(3) && dy <= r->y + f->line_h + S(3)) {
            f32 hd = dx < r->x ? r->x - dx : dx > r->x + r->w ? dx - (r->x + r->w) : 0.f;
            if (hd < best_d) { best_d = hd; best_r = i; }
        }
    }
    if (best_r < 0) { // between lines or above/below all runs
        for (int i = 0; i < g_md.nruns; i++) {
            MdRun *r = &g_md.runs[i];
            Font *f = md_font(r->font);
            f32 cy = r->y + f->line_h * 0.5f, vd = fabsf(dy - cy);
            f32 hd = dx < r->x ? r->x - dx : dx > r->x + r->w ? dx - (r->x + r->w) : 0.f;
            f32 d = vd * 4.f + hd;
            if (d < best_d) { best_d = d; best_r = i; }
        }
    }
    if (best_r < 0) return false;
    MdRun *r = &g_md.runs[best_r];
    *out_r = best_r;
    *out_o = mdv_char_at(md_font(r->font), g_md.txt + r->off, r->len, g_md.ox + r->x, x);
    return true;
}

static bool mdv_copy_sel(void) {
    if (!mdv_has_sel()) return false;
    int lr, lo, hr, ho;
    mdv_sel_bounds(&lr, &lo, &hr, &ho);
    size_t cap = 256, n = 0;
    char *buf = xmalloc(cap);
    for (int i = lr; i <= hr; i++) {
        MdRun *r = &g_md.runs[i];
        int a = i == lr ? lo : 0, b = i == hr ? ho : r->len;
        if (b < a) b = a;
        if (i > lr) {
            MdRun *pr = &g_md.runs[i - 1];
            char sep = fabsf(r->y - pr->y) > S(2) ? '\n' : (r->x > pr->x + pr->w + S(1) ? ' ' : 0);
            if (sep) {
                if (n + 2 > cap) { cap *= 2; buf = xrealloc(buf, cap); }
                buf[n++] = sep;
            }
        }
        int take = b - a;
        if (take > 0) {
            if (n + (size_t)take + 2 > cap) { cap = (n + (size_t)take + 2) * 2; buf = xrealloc(buf, cap); }
            memcpy(buf + n, g_md.txt + r->off + a, (size_t)take);
            n += (size_t)take;
        }
    }
    buf[n] = 0;
    SDL_SetClipboardText(buf);
    free(buf);
    toast("Copied");
    return true;
}

static void mdv_draw(Rect b, f32 icon_x, f32 icon_y, f32 icon_s, const char *name) {
    if (g_md.state != MD_READY) {
        if (!draw_icon_for_name(icon_x, icon_y, icon_s, name, false)) draw_file_icon(icon_x, icon_y, icon_s, 0x8C8F99);
        return;
    }
    f32 sbw = roundf(S(10)), W = roundf(MIN(b.w - sbw - S(12), S(900))); // (a readable width, centred)
    md_font(MDF_BODY); // (the UI font changed: its fonts made again, first)
    if (W != g_md.built_w || md_px(MDF_BODY) != g_md.built_px) md_layout(W);
    int total = (int)ceilf(g_md.total_h);
    A.ql_total = total, A.ql_vis = (int)b.h;
    A.ql_scroll = CLAMP(A.ql_scroll, 0.f, (f32)MAX(0, total - (int)b.h));
    if (total > (int)b.h) {
        Rect tr = {A.r_ql.x + A.r_ql.w - roundf(S(9)) - sbw, b.y, sbw, b.h};
        f32 th = MAX(roundf(S(32)), tr.h * b.h / (f32)total), ty0 = tr.y + (tr.h - th) * (A.ql_scroll / (f32)(total - (int)b.h));
        A.r_ql_track = tr;
        A.r_ql_thumb = (Rect){tr.x, roundf(ty0), sbw, th};
        bool sh = A.ql_drag || (A.mouse_in && in_rect(tr, A.mx, A.my));
        draw_rrect(tr.x + sbw * 0.25f, tr.y, sbw * 0.5f, tr.h, sbw * 0.25f, CA(COL_TEXT, 0.05f));
        draw_rrect(tr.x + (sh ? 0 : sbw * 0.2f), A.r_ql_thumb.y, sh ? sbw : sbw * 0.6f, th, S(4), C(sh ? COL_SCROLL_HOVER : COL_SCROLL));
    }
    f32 ox = roundf(b.x + (b.w - sbw - W) * 0.5f), oy = roundf(b.y - A.ql_scroll), top = b.y - S(40), bot = b.y + b.h;
    g_md.ox = ox, g_md.oy = oy, g_md.body = (Rect){b.x, b.y, b.w - sbw - S(6), b.h};
    if (A.mouse_in && in_rect(g_md.body, A.mx, A.my)) A.ptr_text = true;
    for (int i = 0; i < g_md.nboxes; i++) {
        MdBox *x = &g_md.boxes[i];
        f32 bx = ox + x->x, by = oy + x->y;
        if (by > bot || by + x->h < top) continue;
        switch (x->kind) {
        case MDB_CODE: draw_rrect(bx, by, x->w, x->h, S(6), CA(COL_TEXT, 0.06f)); break;
        case MDB_QUOTE: draw_rrect(bx, by, x->w, x->h, x->w * 0.5f, CA(COL_ACCENT, 0.6f)); break;
        case MDB_RULE: draw_rect(bx, by, x->w, x->h, C(COL_BORDER)); break;
        case MDB_GRID: draw_rect(bx, by, x->w, x->h, C(COL_BORDER)); break;
        case MDB_CELL_HEAD: draw_rect(bx, by, x->w, x->h, CA(COL_TEXT, 0.05f)); break;
        case MDB_BULLET: draw_rrect(bx, by, x->w, x->h, x->w * 0.5f, C(COL_TEXT_DIM)); break;
        case MDB_BOX:
        case MDB_BOX_ON:
            if (x->kind == MDB_BOX_ON) {
                draw_rrect(bx, by, x->w, x->h, S(3), C(COL_ACCENT));
                f32 t = MAX(1.5f, S(1.8f));
                draw_line(bx + x->w * 0.22f, by + x->h * 0.52f, bx + x->w * 0.42f, by + x->h * 0.72f, t, C(COL_ON_ACCENT));
                draw_line(bx + x->w * 0.42f, by + x->h * 0.72f, bx + x->w * 0.78f, by + x->h * 0.3f, t, C(COL_ON_ACCENT));
            } else draw_rrect_outline(bx, by, x->w, x->h, S(3), MAX(1.f, S(1.2f)), C(COL_TEXT_DIM));
            break;
        }
    }
    for (int i = 0; i < g_md.nimgs; i++) g_md.imgs[i].visible = false;
    if (g_md.niboxes) draw_flush(); // (boxes/scrollbar drawn above must flush behind the textures)
    for (int i = 0; i < g_md.niboxes; i++) {
        MdImgBox *ib = &g_md.iboxes[i];
        f32 bx = ox + ib->x, by = oy + ib->y;
        if (by > bot || by + ib->h < top) continue;
        MdImg *im = &g_md.imgs[ib->img];
        if (!im->tex) continue;
        im->visible = true;
        draw_flush();
        SDL_RenderTexture(A.ren, im->tex, NULL, &(SDL_FRect){bx, by, ib->w, ib->h});
        if (ib->w >= S(32) && ib->h >= S(32))
            draw_rrect_outline(bx, by, ib->w, ib->h, S(2), 1, CA(COL_BORDER, 0.45f));
        if (ib->url >= 0 && A.mouse_in && in_rect(g_md.body, A.mx, A.my) && in_rect((Rect){bx, by, ib->w, ib->h}, A.mx, A.my)) {
            A.ptr_text = false;
            hand_if(true);
        }
    }
    bool has_sel = mdv_has_sel();
    int slr = 0, slo = 0, shr = 0, sho = 0;
    if (has_sel) mdv_sel_bounds(&slr, &slo, &shr, &sho);
    for (int i = 0; i < g_md.nruns; i++) {
        MdRun *r = &g_md.runs[i];
        Font *f = md_font(r->font);
        f32 rx = ox + r->x, ry = oy + r->y;
        if (ry > bot || ry + f->line_h < top) continue;
        if ((r->style & MDS_CODE) && !(r->style & 0x80)) draw_rrect(rx - S(2), ry, r->w + S(4), f->line_h, S(3), CA(COL_TEXT, 0.08f));
        if (has_sel && i >= slr && i <= shr) {
            int a = i == slr ? slo : 0, b2 = i == shr ? sho : r->len;
            if (b2 > a) {
                f32 sx = rx + text_width(f, g_md.txt + r->off, a);
                f32 sw = text_width(f, g_md.txt + r->off + a, b2 - a);
                draw_rrect(sx, ry, sw, f->line_h, S(2), CA(COL_ACCENT, 0.32f));
            }
        }
        bool hot = r->url >= 0 && A.mouse_in && in_rect(g_md.body, A.mx, A.my) && in_rect((Rect){rx, ry, r->w, f->line_h}, A.mx, A.my);
        if (r->url >= 0 && hot) { A.ptr_text = false; hand_if(true); }
        Color c = C(r->col);
        draw_text(f, rx, ry, g_md.txt + r->off, r->len, c);
        if (r->style & MDS_STRIKE) draw_rect(rx, roundf(ry + f->line_h * 0.55f), r->w, MAX(1.f, roundf(S(1))), c);
        if (hot) draw_rect(rx, roundf(ry + f->ascent + S(2)), r->w, MAX(1.f, roundf(S(1))), c);
    }
}

static bool mdv_wheel(f32 wy) {
    if (!mdv_active() || !wy) return false;
    glide_by(&A.ql_scroll, -wy * S(120), (f32)MAX(0, A.ql_total - A.ql_vis));
    return true;
}

static bool mdv_key(SDL_KeyboardEvent *k) {
    if (!mdv_active()) return false;
    bool ctrl = k->mod & SDL_KMOD_CTRL, shift = k->mod & SDL_KMOD_SHIFT;
    if (ctrl && !shift && k->key == SDLK_A && g_md.nruns > 0) {
        g_md.sel_a_r = 0; g_md.sel_a_o = 0;
        g_md.sel_b_r = g_md.nruns - 1; g_md.sel_b_o = g_md.runs[g_md.nruns - 1].len;
        A.redraw = true;
        return true;
    }
    if (ctrl && !shift && k->key == SDLK_C && mdv_has_sel()) return mdv_copy_sel();
    f32 page = (f32)MAX(1, A.ql_vis) * 0.9f, lim = (f32)MAX(0, A.ql_total - A.ql_vis);
    switch (k->key) {
    case SDLK_PAGEUP: glide_by(&A.ql_scroll, -page, lim); return true;
    case SDLK_PAGEDOWN: glide_by(&A.ql_scroll, page, lim); return true;
    default: return false;
    }
}

static bool mdv_click(f32 x, f32 y, int button, int clicks) { // text selection; plain click on a web link opens it on release
    if (!mdv_active() || button != SDL_BUTTON_LEFT || !in_rect(g_md.body, x, y)) return false;
    g_md.down_url = -1;
    g_md.down_x = x;
    g_md.down_y = y;
    for (int i = 0; i < g_md.nruns; i++) {
        MdRun *r = &g_md.runs[i];
        if (r->url < 0) continue;
        Font *f = md_font(r->font);
        if (in_rect((Rect){g_md.ox + r->x, g_md.oy + r->y, r->w, f->line_h}, x, y)) { g_md.down_url = r->url; break; }
    }
    if (g_md.down_url < 0) {
        for (int i = 0; i < g_md.niboxes; i++) {
            MdImgBox *ib = &g_md.iboxes[i];
            if (ib->url >= 0 && in_rect((Rect){g_md.ox + ib->x, g_md.oy + ib->y, ib->w, ib->h}, x, y)) {
                g_md.down_url = ib->url;
                g_md.sel_drag = true;
                g_md.sel_a_r = g_md.sel_b_r = -1;
                A.redraw = true;
                return true;
            }
        }
    }
    int ri, oi;
    if (!mdv_hit(x, y, &ri, &oi)) return g_md.down_url >= 0;
    if (clicks >= 3) {
        f32 ly = g_md.runs[ri].y;
        int a = ri, b2 = ri;
        while (a > 0 && fabsf(g_md.runs[a - 1].y - ly) <= S(2)) a--;
        while (b2 + 1 < g_md.nruns && fabsf(g_md.runs[b2 + 1].y - ly) <= S(2)) b2++;
        g_md.sel_a_r = a; g_md.sel_a_o = 0;
        g_md.sel_b_r = b2; g_md.sel_b_o = g_md.runs[b2].len;
        g_md.sel_drag = false;
        g_md.down_url = -1;
    } else if (clicks == 2) {
        MdRun *r = &g_md.runs[ri];
        const char *s = g_md.txt + r->off;
        int a = oi, b2 = oi;
        while (a > 0 && (isalnum((u8)s[a - 1]) || s[a - 1] == '_' || (u8)s[a - 1] >= 128)) a--;
        while (b2 < r->len && (isalnum((u8)s[b2]) || s[b2] == '_' || (u8)s[b2] >= 128)) b2++;
        if (a == b2) { a = 0; b2 = r->len; }
        g_md.sel_a_r = g_md.sel_b_r = ri;
        g_md.sel_a_o = a; g_md.sel_b_o = b2;
        g_md.sel_drag = false;
        g_md.down_url = -1;
    } else {
        if ((SDL_GetModState() & SDL_KMOD_SHIFT) && g_md.sel_a_r >= 0) {
            g_md.sel_b_r = ri; g_md.sel_b_o = oi;
        } else {
            g_md.sel_a_r = g_md.sel_b_r = ri;
            g_md.sel_a_o = g_md.sel_b_o = oi;
        }
        g_md.sel_drag = true;
    }
    A.redraw = true;
    return true;
}

static bool mdv_motion(f32 x, f32 y) {
    if (!g_md.sel_drag) return false;
    if (fabsf(x - g_md.down_x) + fabsf(y - g_md.down_y) > S(4)) g_md.down_url = -1;
    if (y < g_md.body.y) A.ql_scroll = MAX(0.f, A.ql_scroll - S(18));
    else if (y > g_md.body.y + g_md.body.h) A.ql_scroll = MIN((f32)MAX(0, A.ql_total - A.ql_vis), A.ql_scroll + S(18));
    int ri, oi;
    if (mdv_hit(x, y, &ri, &oi)) { g_md.sel_b_r = ri; g_md.sel_b_o = oi; }
    A.redraw = true;
    return true;
}

static bool mdv_up(void) {
    if (!g_md.sel_drag) return false;
    g_md.sel_drag = false;
    if (g_md.down_url >= 0 && g_md.down_url < g_md.nurls && !mdv_has_sel()) SDL_OpenURL(g_md.urls[g_md.down_url]);
    g_md.down_url = -1;
    A.redraw = true;
    return true;
}
