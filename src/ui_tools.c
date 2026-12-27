// ui_tools.c - modal "sheets": Open with, Properties, Batch rename, Options, Connect to server, Compress (included from app.c)

enum { SHEET_NONE, SHEET_OPENWITH, SHEET_PROPS, SHEET_RENAME, SHEET_OPTIONS, SHEET_CONNECT, SHEET_SECRET, SHEET_ADDON, SHEET_BORG, SHEET_COMPRESS, SHEET_COMPARE }; // SHEET_ADDON: an add-on's (addons.c)

typedef struct {
    int kind;
    Rect r;
    char **paths;
    int npaths;
    Pane *pane;
    int hover;
    // open with
    char mime[160];
    DesktopApp *apps[512];
    int napps, sel;
    f32 ow_scroll;   // app list scroll offset (pixels)
    bool ow_reveal;  // keep the selection in view on the next draw (keyboard / filter changes)
    bool show_all, set_default;
    TextEdit filter;
    Rect rlist, rsearch, ropen, rcancel, rcheck_def, rcheck_all;
    f32 row_h;
    // properties
    StatsJob *stats;
    MediaJob *media; // an image's / video's / song's / PDF's details
    ArcInfoJob *arc; // an archive's contents
    SumJob *sum;
    struct stat st;
    i64 btime;
    bool have_st;
    char link_target[PATH_MAX];
    Rect rperm[9], rsum, rclose, rchange, rcopy_sha, rcopy_md5, rreveal, rbody;
    SnapJob *snap;                  // previous versions (snapshots)
    Rect rsv_open[8], rsv_act[8];   // their Open / Restore... (Compare for folders) buttons
    Rect rsv_admin;                 // "Show as administrator" (snapshots only root can read)
    f32 pv_scroll, pv_content; // properties body scroll offset / content height
    // batch rename
    TextEdit tmpl, find, repl;
    int focus; // 0 template, 1 find, 2 replace
    int case_mode;
    int num_start;
    bool match_case;
    char **newnames;
    u8 *status; // 0 unchanged, 1 change, 2 conflict
    int nconflicts, nchanges;
    f32 rn_scroll; // the preview list (pixels)
    Rect rfield[3], rcase[4], rmatch, rapply, rnum_minus, rnum_plus;
    // connect to server
    TextEdit cn[7]; // CN_* fields (+ CN_NAME)
    int cn_focus, cn_proto;
    bool cn_remember, cn_remember_pw;
    int cn_edit; // editing saved server i (-1: a new connection)
    Rect cn_rsave;
    Rect cn_body; // connect: the scrolling part between the title and the buttons
    f32 cn_scroll, cn_max_scroll, cn_content; // (cn_content: the fields' height, measured in the last frame)
    Rect cn_rf[7], cn_rproto[8], cn_rremember, cn_rremember_pw, cn_rconnect, cn_rsaved[8], cn_rforget[8];
    DevJob *sec_job; // password prompt: the connection waiting for it
    BorgOpen *sec_borg; // ... or a Borg repository's passphrase
    int borg_edit;      // SHEET_BORG: the saved backup edited (A.borgs)
    // compress: paths (above) go into cz_dir/<cn[CN_NAME]><ext>; focus 0 name, 1 format, 2 level
    char cz_dir[PATH_MAX];
    int cz_fmt, cz_lvl, cz_num, cz_focus; // cz_lvl: ARC_LVL_* (ARC_LVL_CUSTOM: cz_num)
    bool cz_kb; // moved there by keyboard: the focused row shows an outline (not after a click)
    Rect cz_rfmt[8], cz_rlvl[3], cz_rminus, cz_rplus;
    // connect: the location's icon (network icon key, "" = default) and its picker popover
    char cn_icon[160];
    bool cn_pick;
    Rect cn_ricon, cn_rpick, cn_rpick_body;
    f32 cn_pick_scroll, cn_pick_content;
    Rect cn_rcell[256];
    int cn_cell_idx[256], cn_ncell;
    // compare: the two folders (left, right), folder suggestions under the focused one
    TextEdit cp[2];
    int cp_focus, cp_nsug, cp_hover; // cp_hover: the suggestion the keyboard / pointer is on (-1 none)
    char *cp_sug[8];
    u32 cp_gen; // the suggestions asked for last (older answers are dropped)
    char cp_err[160];
    Rect cp_rf[2], cp_rsug[8], cp_rlist;
    f32 cp_mx, cp_my; // the pointer when last drawn: the highlight follows it only when it moves (not over the keys)
} Sheet;
enum { CN_HOST, CN_PORT, CN_PATH, CN_USER, CN_PASS, CN_DOMAIN, CN_COUNT, CN_NAME = CN_COUNT, CN_ALL }; // CN_COUNT: the server card

static Sheet g_sheet;

// Scrollbars in sheets, as drawn in the last frame (sheet_scrollbar), so a press can grab the thumb and drag it
typedef struct { f32 *scroll, maxs, y0, travel, th; Rect hit; } SheetBar;
static struct {
    SheetBar bar[4];
    int n;
    f32 *drag; // scroll offset whose thumb is held (NULL none)
    f32 off;   // where on the thumb it was grabbed
} g_sbar;

static void sheet_close(void) {
    Sheet *s = &g_sheet;
    g_sbar.n = 0, g_sbar.drag = NULL;
    if (s->kind == SHEET_SECRET && s->sec_job) { dev_net_answer(s->sec_job, -1); s->sec_job = NULL; } // closed: cancel the login
    if (s->kind == SHEET_SECRET && s->sec_borg) { borg_prompt_answer(s->sec_borg, NULL, false); s->sec_borg = NULL; }
    explicit_bzero(s->cn[CN_PASS].buf, sizeof s->cn[CN_PASS].buf); // the typed password doesn't linger
    if (s->stats) { atomic_store(&s->stats->cancel, 1); stats_release(s->stats); }
    if (s->media) media_release(s->media);
    if (s->arc) { atomic_store(&s->arc->cancel, 1); arcinfo_release(s->arc); }
    if (s->sum) { atomic_store(&s->sum->cancel, 1); sum_release(s->sum); }
    if (s->snap) snap_release(s->snap);
    strv_free(s->newnames, s->npaths);
    free(s->status);
    strv_free(s->paths, s->npaths);
    for (int i = 0; i < s->cp_nsug; i++) free(s->cp_sug[i]);
    memset(s, 0, sizeof *s);
    g_glide.v = NULL;
    A.redraw = true;
}

static bool sheet_open(void) { return g_sheet.kind != SHEET_NONE; }

// --- app icons (hicolor theme / pixmaps / absolute paths) --------------------

typedef struct { char name[128]; int px; SDL_Texture *tex; bool missing; } AppIcon;
static AppIcon g_app_icons[96];
static int g_napp_icons;

static SDL_Texture *app_icon_tex(const char *icon, int px) {
    if (!icon || !icon[0]) return NULL;
    for (int i = 0; i < g_napp_icons; i++)
        if (g_app_icons[i].px == px && !strcmp(g_app_icons[i].name, icon)) return g_app_icons[i].tex;
    if (g_napp_icons == (int)ARRAY_COUNT(g_app_icons)) { // simple flush
        for (int i = 0; i < g_napp_icons; i++)
            if (g_app_icons[i].tex) SDL_DestroyTexture(g_app_icons[i].tex);
        g_napp_icons = 0;
    }
    AppIcon *ai = &g_app_icons[g_napp_icons++];
    memset(ai, 0, sizeof *ai);
    snprintf(ai->name, sizeof ai->name, "%s", icon);
    ai->px = px;
    char found[PATH_MAX] = "";
    if (icon[0] == '/') {
        if (access(icon, R_OK) == 0) snprintf(found, sizeof found, "%s", icon);
    } else {
        // hicolor (where apps install their icons) in the data home, Flatpak's exports and every $XDG_DATA_DIRS entry
        const char *home = getenv("HOME") ? getenv("HOME") : "/";
        char data[24][PATH_MAX], bases[28][PATH_MAX];
        int nd = xdg_dirs("XDG_DATA_DIRS", XDG_DATA_DEF, data, 24), nb = 0;
        const char *xd = getenv("XDG_DATA_HOME");
        if (xd && xd[0] == '/') snprintf(bases[nb++], PATH_MAX, "%s/icons/hicolor", xd);
        else snprintf(bases[nb++], PATH_MAX, "%s/.local/share/icons/hicolor", home);
        snprintf(bases[nb++], PATH_MAX, "%s/.local/share/flatpak/exports/share/icons/hicolor", home);
        snprintf(bases[nb++], PATH_MAX, "/var/lib/flatpak/exports/share/icons/hicolor");
        for (int i = 0; i < nd; i++) snprintf(bases[nb++], PATH_MAX, "%.*s/icons/hicolor", PATH_MAX - 16, data[i]);
        static const char *sizes[] = {"scalable", "256x256", "128x128", "96x96", "64x64", "48x48", "32x32", "24x24"};
        for (int b = 0; b < nb && !found[0]; b++)
            for (size_t z = 0; z < ARRAY_COUNT(sizes) && !found[0]; z++)
                for (int e = 0; e < 2 && !found[0]; e++) {
                    char p[PATH_MAX * 2];
                    snprintf(p, sizeof p, "%s/%s/apps/%s.%s", bases[b], sizes[z], icon, e ? "png" : "svg");
                    if (access(p, R_OK) == 0) snprintf(found, sizeof found, "%s", p);
                }
        for (int i = 0; i < nd && !found[0]; i++)
            for (int e = 0; e < 2 && !found[0]; e++) {
                char p[PATH_MAX * 2];
                snprintf(p, sizeof p, "%s/pixmaps/%s.%s", data[i], icon, e ? "png" : "svg");
                if (access(p, R_OK) == 0) snprintf(found, sizeof found, "%s", p);
            }
    }
    if (!found[0]) { ai->missing = true; return NULL; }
    u8 *rgba = NULL;
    int w = 0, h = 0;
    size_t fl = strlen(found);
    if (fl > 4 && !strcmp(found + fl - 4, ".svg")) {
        NSVGimage *img = nsvgParseFromFile(found, "px", 96.0f);
        if (img && img->width > 0 && img->height > 0) {
            if (!g_rast) g_rast = nsvgCreateRasterizer();
            w = h = px;
            rgba = xcalloc((size_t)px * px, 4);
            f32 sc = (f32)px / MAX(img->width, img->height);
            nsvgRasterize(g_rast, img, (px - img->width * sc) * 0.5f, (px - img->height * sc) * 0.5f, sc, rgba, px, px, px * 4);
        }
        if (img) nsvgDelete(img);
    } else {
        int n;
        u8 *px0 = stbi_load(found, &w, &h, &n, 4);
        if (px0) rgba = downscale(px0, w, h, px, &w, &h);
    }
    if (!rgba) { ai->missing = true; return NULL; }
    ai->tex = SDL_CreateTexture(A.ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (ai->tex) {
        SDL_UpdateTexture(ai->tex, NULL, rgba, w * 4);
        SDL_SetTextureBlendMode(ai->tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(ai->tex, SDL_SCALEMODE_LINEAR);
    }
    if (fl > 4 && !strcmp(found + fl - 4, ".svg")) free(rgba);
    else stbi_image_free(rgba);
    return ai->tex;
}

// --- small widgets -------------------------------------------------------------

static void sheet_frame(Rect r, const char *title, const char *subtitle) {
    draw_rect(0, 0, (f32)A.W, (f32)A.H, CA(0x000000, 0.45f));
    draw_rrect(r.x, r.y, r.w, r.h, S(12), C(COL_POPUP));
    draw_rrect_outline(r.x, r.y, r.w, r.h, S(12), 1, C(COL_POPUP_BORDER));
    Font *tf = &A.font_brand, *fs = &A.font_small; // title: semibold, a size up
    f32 pad = roundf(S(20));
    draw_text_fit(tf, r.x + pad, r.y + pad - roundf(S(2)), r.w - pad * 2, title, (int)strlen(title), C(COL_TEXT_STRONG), 0);
    if (subtitle && subtitle[0])
        draw_text_fit(fs, r.x + pad, r.y + pad + roundf(S(24)), r.w - pad * 2, subtitle, (int)strlen(subtitle), C(COL_TEXT_DIM), 0);
}

// Records a scrollbar (thumb th tall moving over [y0, y0 + track], grabbed anywhere in hit) and returns the thumb's top;
// *hot: hovered or being dragged.
static f32 sheet_scrollbar(f32 *scroll, f32 maxs, Rect hit, f32 y0, f32 track, f32 th, bool *hot) {
    if (g_sbar.n < (int)ARRAY_COUNT(g_sbar.bar))
        g_sbar.bar[g_sbar.n++] = (SheetBar){scroll, maxs, y0, MAX(0.f, track - th), th, hit};
    *hot = g_sbar.drag == scroll || (!g_sbar.drag && A.mouse_in && in_rect(hit, A.mx, A.my));
    return y0 + (track - th) * (maxs > 0 ? *scroll / maxs : 0);
}

// A left press on a scrollbar: grabs the thumb, or pages towards the pointer (like the file list's).
static bool sheet_scrollbar_press(f32 x, f32 y) {
    for (int i = 0; i < g_sbar.n; i++) {
        SheetBar *b = &g_sbar.bar[i];
        if (b->maxs <= 0 || !in_rect(b->hit, x, y)) continue;
        f32 ty = b->y0 + b->travel * (*b->scroll / b->maxs);
        if (y >= ty && y < ty + b->th) g_sbar.drag = b->scroll, g_sbar.off = y - ty;
        else *b->scroll = CLAMP(*b->scroll + (y < ty ? -1 : 1) * (b->travel + b->th) * 0.9f, 0.f, b->maxs);
        A.redraw = true;
        return true;
    }
    return false;
}

static bool sheet_scrollbar_motion(f32 y) {
    if (!g_sbar.drag) return false;
    for (int i = 0; i < g_sbar.n; i++) {
        SheetBar *b = &g_sbar.bar[i];
        if (b->scroll != g_sbar.drag) continue;
        f32 t = b->travel > 0 ? (y - g_sbar.off - b->y0) / b->travel : 0;
        *b->scroll = CLAMP(t, 0.f, 1.f) * b->maxs;
    }
    A.redraw = true;
    return true;
}

static bool sheet_scrollbar_release(void) {
    if (!g_sbar.drag) return false;
    g_sbar.drag = NULL;
    A.redraw = true;
    return true;
}

static bool sheet_button(Rect r, const char *label, bool primary, bool enabled) {
    bool hv = hand_if(enabled && A.mouse_in && in_rect(r, A.mx, A.my));
    Font *f = &A.font;
    u32 col = !enabled ? COL_CONTROL_OFF : primary ? (hv ? COL_ACCENT_HOVER : COL_ACCENT) : (hv ? COL_CONTROL_HOVER : COL_CONTROL);
    draw_rrect(r.x, r.y, r.w, r.h, S(7), C(col));
    f32 tw = text_width(f, label, (int)strlen(label));
    draw_text(f, r.x + (r.w - tw) * 0.5f, text_y(f, r.y, r.h), label, (int)strlen(label),
              C(!enabled ? COL_TEXT_FAINT : primary ? COL_ON_ACCENT : COL_TEXT));
    return hv;
}

static void sheet_check(Rect r, const char *label, bool on) {
    hot(r);
    Font *fs = &A.font_small;
    f32 cb = roundf(S(16)), cy = roundf(r.y + (r.h - cb) * 0.5f);
    draw_rrect(r.x, cy, cb, cb, S(4), on ? C(COL_ACCENT) : C(COL_CHIP));
    if (on) {
        f32 t = MAX(1.5f, S(1.8f));
        draw_line(r.x + cb * 0.22f, cy + cb * 0.52f, r.x + cb * 0.42f, cy + cb * 0.72f, t, C(COL_ON_ACCENT));
        draw_line(r.x + cb * 0.42f, cy + cb * 0.72f, r.x + cb * 0.8f, cy + cb * 0.3f, t, C(COL_ON_ACCENT));
    }
    draw_text_fit(fs, r.x + cb + S(8), text_y(fs, r.y, r.h), r.w - cb - S(8), label, (int)strlen(label), C(COL_TEXT2), 0);
}

static void sheet_field(Rect r, TextEdit *te, bool focused, const char *placeholder) {
    if (A.mouse_in && in_rect(r, A.mx, A.my)) A.ptr_text = true;
    draw_rrect(r.x, r.y, r.w, r.h, S(6), C(focused ? COL_FIELD_HOVER : COL_FIELD));
    if (focused) draw_rrect_outline(r.x, r.y, r.w, r.h, S(6), MAX(1.f, S(1.2f)), C(COL_ACCENT));
    else // an outline so an idle field still reads as a field (stronger under the pointer)
        draw_rrect_outline(r.x, r.y, r.w, r.h, S(6), MAX(1.f, S(1)), C(rgb_mix(COL_POPUP, COL_TEXT, A.mouse_in && in_rect(r, A.mx, A.my) ? 0.40f : 0.24f)));
    if (focused) te_draw(te, &A.font, r, roundf(S(8)), C(COL_TEXT));
    else {
        te_register_ex(te, &A.font, r, roundf(S(8)), false, false); // a click moves the keyboard here (sheet_text_focus)
        draw_text_fit(&A.font, r.x + S(8), text_y(&A.font, r.y, r.h), r.w - S(16), te->buf, (int)strlen(te->buf), C(COL_TEXT), 0);
    }
    if (!te->buf[0] && placeholder)
        draw_text_fit(&A.font, r.x + S(10), text_y(&A.font, r.y, r.h), r.w - S(20), placeholder, (int)strlen(placeholder),
                      C(COL_TEXT_FAINT), 0);
}

// A password field: one dot per character, the selection and the caret among the dots (te_hit finds them the same way).
static void te_draw_masked(TextEdit *te, Font *f, Rect fr, bool focused) {
    te_register_ex(te, f, fr, roundf(S(10)), true, focused);
    if (A.mouse_in && in_rect(fr, A.mx, A.my)) A.ptr_text = true;
    int nc = 0;
    for (const char *c = te->buf; *c; c++) nc += ((u8)*c & 0xC0) != 0x80;
    f32 dr = roundf(S(3)), step = dr * 2 + S(4), dx = fr.x + S(10), dcy = fr.y + fr.h * 0.5f;
    int lo = utf8_index(te->buf, MIN(te->anchor, te->caret)), hi = utf8_index(te->buf, MAX(te->anchor, te->caret));
    if (focused && lo != hi) draw_rect(dx + lo * step - S(2), fr.y + S(4), (hi - lo) * step, fr.h - S(8), C(COL_SEL_FOCUS));
    for (int i = 0; i < nc && dx + dr * 2 < fr.x + fr.w - S(8); i++, dx += step) draw_rrect(dx, dcy - dr, dr * 2, dr * 2, dr, C(COL_TEXT));
    if (focused) draw_rect(roundf(MIN(fr.x + S(10) + utf8_index(te->buf, te->caret) * step - S(2), fr.x + fr.w - S(8))), fr.y + S(6), MAX(1.f, roundf(S(1.2f))), fr.h - S(12), C(COL_ACCENT));
}

// --- Open with ---------------------------------------------------------------

static int cmp_app_name(const void *a, const void *b) {
    return natcmp((*(DesktopApp *const *)a)->name, (*(DesktopApp *const *)b)->name);
}

static void openwith_refresh(void) {
    Sheet *s = &g_sheet;
    DesktopApp *tmp[512];
    int n = 0;
    if (s->show_all) {
        apps_load();
        for (int i = 0; i < g_napps && n < 512; i++)
            if (!g_apps[i].nodisplay) tmp[n++] = &g_apps[i];
        qsort(tmp, (size_t)n, sizeof(DesktopApp *), cmp_app_name);
    } else {
        n = apps_for_mime(s->mime, tmp, 512);
    }
    s->napps = 0;
    for (int i = 0; i < n; i++) {
        if (s->filter.buf[0] && !strcasestr(tmp[i]->name, s->filter.buf) && !strcasestr(tmp[i]->id, s->filter.buf)) continue;
        s->apps[s->napps++] = tmp[i];
    }
    s->sel = CLAMP(s->sel, 0, MAX(s->napps - 1, 0));
    s->ow_scroll = 0;
    s->ow_reveal = true;
}

static void openwith_open(char **paths, int n) {
    if (!n) return;
    sheet_close();
    Sheet *s = &g_sheet;
    s->kind = SHEET_OPENWITH;
    s->paths = strv_dup(paths, n);
    s->npaths = n;
    struct stat st;
    bool dir = stat(paths[0], &st) == 0 && S_ISDIR(st.st_mode);
    snprintf(s->mime, sizeof s->mime, "%s", mime_for_file(path_basename(paths[0]), dir));
    te_set(&s->filter, "", 0, 0);
    openwith_refresh();
    if (!s->napps) { s->show_all = true; openwith_refresh(); }
    A.redraw = true;
}

// Folders: the default app for them is the file manager - Options > Integration owns that, not this sheet.
static bool ow_is_folder(const Sheet *s) { return !strcmp(s->mime, "inode/directory"); }

// One of the apps the type lists anyway (the Open with submenu shows those already)?
static bool ow_type_app(const char *mime, const DesktopApp *a) {
    DesktopApp *ta[512];
    int n = apps_for_mime(mime, ta, 512);
    for (int k = 0; k < n; k++)
        if (ta[k] == a) return true;
    return false;
}

static void openwith_go(void) {
    Sheet *s = &g_sheet;
    if (s->sel < 0 || s->sel >= s->napps) return;
    DesktopApp *a = s->apps[s->sel];
    if (s->set_default && !ow_is_folder(s)) app_set_default(a, s->mime);
    if (!app_launch(a, s->paths, s->npaths)) toast("Couldn't start %s", a->name);
    else if (!ow_type_app(s->mime, a)) recent_apps_push(s->mime, a->id); // joins the context menu's Open with submenu
    sheet_close();
}

// The accent is too dim on the dark inset well; selected rows already have their own dimmed colour.
static u32 ow_default_label_color(u32 well, bool sel) {
    if (sel) return COL_SEL_DIM;
    return rgb_luma(well) < 0.5f ? rgb_mix(COL_ACCENT, 0xFFFFFF, 0.15f) : rgb_mix(COL_ACCENT, 0x000000, 0.35f);
}

static void openwith_draw(void) {
    Sheet *s = &g_sheet;
    Font *f = &A.font, *fs = &A.font_small;
    f32 w = roundf(MIN(S(520), A.W - S(40))), h = roundf(MIN(S(560), A.H - S(40)));
    Rect r = {roundf((A.W - w) * 0.5f), roundf((A.H - h) * 0.42f), w, h};
    s->r = r;
    char title[NAME_MAX + 32], sub[256];
    if (s->npaths == 1) snprintf(title, sizeof title, "Open \xE2\x80\x9C%s\xE2\x80\x9D with", path_basename(s->paths[0]));
    else snprintf(title, sizeof title, "Open %d items with", s->npaths);
    snprintf(sub, sizeof sub, "%s", s->mime);
    sheet_frame(r, title, sub);
    f32 pad = roundf(S(20)), y = r.y + pad + roundf(S(48));
    s->rsearch = (Rect){r.x + pad, y, w - pad * 2, roundf(S(32))};
    sheet_field(s->rsearch, &s->filter, true, "Search apps");
    y += roundf(S(42));
    s->row_h = roundf(S(40));
    f32 bh = roundf(S(32)), foot = bh + roundf(S(64));
    // the apps live in a rounded container that scrolls when they don't fit
    // inset well: darker than the dialog, with a border that stands out from it (any theme)
    Rect box = {r.x + pad, y, w - pad * 2, r.y + h - foot - y};
    f32 brad = roundf(S(8));
    u32 well = rgb_mix(COL_POPUP, 0x000000, theme_is_light(&T) ? 0.04f : 0.22f);
    draw_rrect(box.x, box.y, box.w, box.h, brad, C(well));
    f32 in = roundf(S(4)), sw = roundf(S(12)); // sw: scrollbar strip along the right edge
    s->rlist = (Rect){box.x + in, box.y + in, box.w - in * 2, box.h - in * 2};
    f32 content = s->napps * s->row_h, maxs = MAX(0.f, content - s->rlist.h);
    bool overflow = maxs > 0;
    if (overflow) s->rlist.w = box.w - sw - in * 2; // room for the scrollbar
    if (s->ow_reveal && s->napps) { // keyboard moved the selection: scroll just enough to show it
        f32 sy = s->sel * s->row_h;
        if (sy < s->ow_scroll) s->ow_scroll = sy;
        if (sy + s->row_h > s->ow_scroll + s->rlist.h) s->ow_scroll = sy + s->row_h - s->rlist.h;
        s->ow_reveal = false;
    }
    s->ow_scroll = CLAMP(s->ow_scroll, 0.f, maxs);
    ClipSave cs = draw_clip_push((SDL_Rect){(int)s->rlist.x, (int)s->rlist.y, (int)s->rlist.w, (int)s->rlist.h});
    DesktopApp *def = app_default_for(s->mime);
    int first = (int)(s->ow_scroll / s->row_h);
    for (int i = MAX(0, first); i < s->napps; i++) {
        DesktopApp *a = s->apps[i];
        Rect rr = {s->rlist.x, roundf(s->rlist.y + i * s->row_h - s->ow_scroll), s->rlist.w, s->row_h};
        if (rr.y > s->rlist.y + s->rlist.h) break;
        bool sel = i == s->sel, hv = hand_if(A.mouse_in && in_rect(rr, A.mx, A.my) && in_rect(s->rlist, A.mx, A.my));
        if (sel) draw_rrect(rr.x, rr.y + 1, rr.w, rr.h - 2, S(6), C(COL_SEL_FOCUS));
        else if (hv) draw_rrect(rr.x, rr.y + 1, rr.w, rr.h - 2, S(6), C(COL_HOVER));
        f32 is = roundf(S(28)), ix = rr.x + S(10), iy = roundf(rr.y + (rr.h - is) * 0.5f);
        SDL_Texture *t = app_icon_tex(a->icon, (int)is);
        if (t) {
            draw_flush();
            SDL_RenderTexture(A.ren, t, NULL, &(SDL_FRect){ix, iy, is, is});
        } else {
            draw_rrect(ix, iy, is, is, S(6), C(COL_CHIP));
            char ch[2] = {(char)toupper((u8)a->name[0]), 0};
            draw_text(f, ix + (is - text_width(f, ch, 1)) * 0.5f, text_y(f, iy, is), ch, 1, C(COL_TEXT));
        }
        f32 tx = ix + is + S(12);
        f32 ex = draw_text(f, tx, text_y(f, rr.y, rr.h), a->name, (int)strlen(a->name), C(sel ? COL_SEL_TEXT : COL_TEXT));
        if (a == def) draw_text(fs, ex + S(10), text_y(fs, rr.y, rr.h), "default", 7, C(ow_default_label_color(well, sel)));
    }
    if (!s->napps) {
        const char *m = "No apps found";
        draw_text(f, s->rlist.x + S(14), s->rlist.y + S(12), m, (int)strlen(m), C(COL_TEXT_DIM));
    }
    draw_clip_pop(cs);
    if (overflow) { // scrollbar: a strip fused with the container's right edge (its rounded corners included)
        f32 sx = box.x + box.w - sw;
        ClipSave sc = draw_clip_push((SDL_Rect){(int)sx, (int)box.y, (int)sw + 1, (int)box.h});
        draw_rrect(box.x, box.y, box.w, box.h, brad, C(rgb_mix(well, COL_TEXT, 0.06f)));
        draw_clip_pop(sc);
        draw_rect(sx, box.y, 1, box.h, C(rgb_mix(well, COL_TEXT, 0.12f))); // divider between list and strip
        f32 tm = roundf(S(3)), tw = sw - tm * 2, track = box.h - tm * 2;
        f32 th = MAX(S(24), track * s->rlist.h / content);
        bool sh;
        f32 ty = sheet_scrollbar(&s->ow_scroll, maxs, (Rect){sx, box.y, sw, box.h}, box.y + tm, track, th, &sh);
        draw_rrect(sx + tm, roundf(ty), tw, roundf(th), tw * 0.5f, C(sh ? COL_SCROLL_HOVER : COL_SCROLL));
    }
    draw_rrect_outline(box.x, box.y, box.w, box.h, brad, MAX(1.f, S(1)), C(rgb_mix(COL_POPUP, COL_TEXT, 0.16f)));
    f32 fy = r.y + h - foot + S(10);
    char lab[220];
    snprintf(lab, sizeof lab, "Always use this app for %s", s->mime);
    s->rcheck_def = (Rect){0};
    if (!ow_is_folder(s)) {
        s->rcheck_def = (Rect){r.x + pad, fy, w - pad * 2, roundf(S(22))};
        sheet_check(s->rcheck_def, lab, s->set_default);
        fy += roundf(S(24));
    }
    s->rcheck_all = (Rect){r.x + pad, fy, roundf(S(200)), roundf(S(22))};
    sheet_check(s->rcheck_all, "Show all apps", s->show_all);
    f32 bw = roundf(S(96));
    s->ropen = (Rect){r.x + w - pad - bw, r.y + h - pad - bh, bw, bh};
    s->rcancel = (Rect){s->ropen.x - S(8) - bw, s->ropen.y, bw, bh};
    sheet_button(s->rcancel, "Cancel", false, true);
    sheet_button(s->ropen, "Open", true, s->napps > 0);
}

// --- Properties -------------------------------------------------------------

static void props_open(char **paths, int n) {
    if (!n) return;
    sheet_close();
    Sheet *s = &g_sheet;
    s->kind = SHEET_PROPS;
    s->paths = strv_dup(paths, n);
    s->npaths = n;
    if (n == 1) {
        s->have_st = lstat(paths[0], &s->st) == 0;
        struct statx sx;
        if (statx(AT_FDCWD, paths[0], AT_SYMLINK_NOFOLLOW, STATX_BTIME, &sx) == 0 && (sx.stx_mask & STATX_BTIME))
            s->btime = sx.stx_btime.tv_sec;
        if (s->have_st && S_ISLNK(s->st.st_mode)) {
            ssize_t k = readlink(paths[0], s->link_target, sizeof s->link_target - 1);
            if (k > 0) s->link_target[k] = 0;
        }
        struct stat tst;
        bool dir = stat(paths[0], &tst) == 0 && S_ISDIR(tst.st_mode);
        snprintf(s->mime, sizeof s->mime, "%s", mime_for_file(path_basename(paths[0]), dir));
        if (dir) s->stats = stats_start(paths, n);
        bool local = !strstr(paths[0], "::") && !path_is_remote(paths[0]); // (archive members, network folders: not read)
        if (!dir && local && is_archive_name(paths[0])) s->arc = arcinfo_start(paths[0]);
        bool pdf = !strcmp(s->mime, "application/pdf");
        if (!dir && local && (pdf || !strncmp(s->mime, "image/", 6) || !strncmp(s->mime, "video/", 6) || !strncmp(s->mime, "audio/", 6)))
            s->media = media_start(paths[0], pdf, A.selftest ? getenv("FE_FFPROBE") : "ffprobe", A.selftest ? getenv("FE_PDFINFO") : "pdfinfo");
        if (!strstr(paths[0], "::") && !path_is_remote(paths[0])) s->snap = snap_start(paths[0]); // previous versions
    } else {
        s->stats = stats_start(paths, n);
    }
    A.redraw = true;
}

static void props_toggle_perm(int k) {
    Sheet *s = &g_sheet;
    if (!s->have_st || s->npaths != 1) return;
    mode_t bit = 0400 >> k;
    mode_t m = (s->st.st_mode & 07777) ^ bit;
    if (chmod(s->paths[0], m)) { toast("Can't change permissions: %s", strerror(errno)); return; }
    lstat(s->paths[0], &s->st);
}

static void props_date(i64 t0, char *buf, size_t cap);

// Codec names as people know them ("h264" -> "H.264"); others in capitals.
static void media_codec(const char *c, char *out, size_t cap) {
    static const char *const names[][2] = {{"h264", "H.264"}, {"hevc", "HEVC (H.265)"}, {"av1", "AV1"}, {"vp9", "VP9"}, {"vp8", "VP8"},
                                           {"mpeg4", "MPEG-4"}, {"opus", "Opus"}, {"vorbis", "Vorbis"}, {"pcm_s16le", "PCM"}};
    for (size_t i = 0; i < ARRAY_COUNT(names); i++)
        if (!strcmp(c, names[i][0])) { snprintf(out, cap, "%s", names[i][1]); return; }
    size_t i = 0;
    for (; c[i] && i + 1 < cap; i++) out[i] = (char)toupper((unsigned char)c[i]);
    out[i] = 0;
}

// The Media card's rows ("\xE2\x80\xA6" while it's being read); 0: nothing to show.
static int props_media_rows(MediaJob *m, const char **lab, char (*val)[160], int cap) {
    int n = 0;
    if (!atomic_load(&m->done)) { lab[n] = "Details"; snprintf(val[n++], (size_t)cap, "\xE2\x80\xA6"); return n; }
    char c[32], extra[64];
    if (m->w > 0) { lab[n] = "Dimensions"; snprintf(val[n++], (size_t)cap, "%d \xC3\x97 %d pixels", m->w, m->h); }
    if (m->duration > 0) {
        long t = lround(m->duration);
        lab[n] = "Duration";
        if (t >= 3600) snprintf(val[n++], (size_t)cap, "%ld:%02ld:%02ld", t / 3600, t / 60 % 60, t % 60);
        else snprintf(val[n++], (size_t)cap, "%ld:%02ld", t / 60, t % 60);
    }
    if (m->vcodec[0]) {
        media_codec(m->vcodec, c, sizeof c);
        extra[0] = 0;
        if (m->fps > 0) { // "29.97 fps", "25 fps"
            snprintf(extra, sizeof extra, " \xC2\xB7 %.2f", m->fps);
            char *e = extra + strlen(extra);
            while (e[-1] == '0') *--e = 0;
            if (e[-1] == '.') *--e = 0;
            strcat(extra, " fps");
        }
        lab[n] = "Video";
        snprintf(val[n++], (size_t)cap, "%s%s", c, extra);
    }
    if (m->acodec[0]) {
        media_codec(m->acodec, c, sizeof c);
        const char *chs = m->channels == 1 ? "mono" : m->channels == 2 ? "stereo" : m->channels == 6 ? "5.1" : m->channels == 8 ? "7.1" : "";
        char chn[24] = "";
        if (chs[0]) snprintf(chn, sizeof chn, " \xC2\xB7 %s", chs);
        else if (m->channels > 0) snprintf(chn, sizeof chn, " \xC2\xB7 %d channels", m->channels);
        extra[0] = 0;
        if (m->sample_rate > 0) snprintf(extra, sizeof extra, " \xC2\xB7 %g kHz", m->sample_rate / 1000.0);
        lab[n] = "Audio";
        snprintf(val[n++], (size_t)cap, "%s%s%s", c, chn, extra);
    }
    if (m->bit_rate > 0 && !m->vcodec[0] && m->acodec[0]) { lab[n] = "Bit rate"; snprintf(val[n++], (size_t)cap, "%lld kbps", (long long)((m->bit_rate + 500) / 1000)); }
    if (m->taken > 0) { lab[n] = "Taken"; props_date(m->taken, val[n++], (size_t)cap); }
    if (m->camera[0]) { lab[n] = "Camera"; snprintf(val[n++], (size_t)cap, "%s", m->camera); }
    if (m->lens[0]) { lab[n] = "Lens"; snprintf(val[n++], (size_t)cap, "%s", m->lens); }
    if (m->exposure[0]) { lab[n] = "Exposure"; snprintf(val[n++], (size_t)cap, "%s", m->exposure); }
    if (m->has_gps)
        lab[n] = "Location", snprintf(val[n++], (size_t)cap, "%.5f\xC2\xB0 %c, %.5f\xC2\xB0 %c", fabs(m->lat), m->lat < 0 ? 'S' : 'N', fabs(m->lon),
                                      m->lon < 0 ? 'W' : 'E');
    if (m->pages > 0) { lab[n] = "Pages"; snprintf(val[n++], (size_t)cap, "%d", m->pages); }
    if (m->title[0]) { lab[n] = "Title"; snprintf(val[n++], (size_t)cap, "%s", m->title); }
    if (m->artist[0]) { lab[n] = "Artist"; snprintf(val[n++], (size_t)cap, "%s", m->artist); }
    if (m->album[0]) { lab[n] = "Album"; snprintf(val[n++], (size_t)cap, "%s", m->album); }
    if (m->author[0]) { lab[n] = "Author"; snprintf(val[n++], (size_t)cap, "%s", m->author); }
    return n;
}

// Previous versions: restore one (the current one goes to the Trash first, or keep both), compare a folder's.
static struct { char cur[PATH_MAX], ver[PATH_MAX]; i64 when; bool admin; } g_restore;

static void version_restore_cb(int choice, bool check, void *ud) {
    (void)check;
    (void)ud;
    if (choice != 0 && choice != 1) return;
    char dst[PATH_MAX];
    if (choice == 0) snprintf(dst, sizeof dst, "%s", g_restore.cur);
    else { // keep both: "name (2026-11-01 10.00).ext" next to it
        char par[PATH_MAX], base[NAME_MAX + 1], stamp[32];
        path_split(g_restore.cur, par, sizeof par, base, sizeof base);
        time_t t = (time_t)g_restore.when;
        struct tm tm;
        localtime_r(&t, &tm);
        strftime(stamp, sizeof stamp, "%Y-%m-%d %H.%M", &tm);
        const char *dot = strrchr(base, '.');
        int stem = dot && dot != base ? (int)(dot - base) : (int)strlen(base);
        for (int k = 1; k < 100; k++) {
            char nm[NAME_MAX + 64];
            if (k == 1) snprintf(nm, sizeof nm, "%.*s (%s)%s", stem, base, stamp, base + stem);
            else snprintf(nm, sizeof nm, "%.*s (%s %d)%s", stem, base, stamp, k, base + stem);
            path_join(dst, sizeof dst, par, nm);
            struct stat st;
            if (lstat(dst, &st)) break;
        }
    }
    char *src[1] = {g_restore.ver}, *dv[1] = {dst};
    Op *op = op_new(OP_SYNC, src, 1, NULL);
    op->dst = strv_dup(dv, 1);
    op->policy = CF_REPLACE;
    op->trash_first = choice == 0 && !g_restore.admin;
    op->admin = g_restore.admin; // (the snapshot is only readable as root)
    if (op->admin && !admin_allowed()) { op_free(op); return; }
    ops_start(op);
    sheet_close();
}

// A version only root can read: copied (as root) to the cache, then opened from there.
static void version_open_admin(const char *cur, const SnapVer *v) {
    if (!admin_allowed()) return;
    char dir[PATH_MAX], dst[PATH_MAX], stamp[32], nm[NAME_MAX + 40];
    cache_subdir("versions", dir, sizeof dir);
    mkdir_p(dir, 0700);
    time_t t = (time_t)v->when;
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(stamp, sizeof stamp, "%Y-%m-%d_%H.%M", &tm);
    snprintf(nm, sizeof nm, "%s %s", stamp, path_basename(cur));
    path_join(dst, sizeof dst, dir, nm);
    char *src[1] = {(char *)v->path}, *dv[1] = {dst};
    Op *op = op_new(OP_SYNC, src, 1, NULL);
    op->dst = strv_dup(dv, 1);
    op->policy = CF_REPLACE;
    op->admin = true;
    op->open_after = true;
    ops_start(op);
}

static void version_restore_ask(const char *cur, const SnapVer *v, bool admin) {
    g_restore.admin = admin;
    snprintf(g_restore.cur, sizeof g_restore.cur, "%s", cur);
    snprintf(g_restore.ver, sizeof g_restore.ver, "%s", v->path);
    g_restore.when = v->when;
    char d[64], msg[700];
    props_date(v->when, d, sizeof d);
    snprintf(msg, sizeof msg, "Put back \xE2\x80\x9C%s\xE2\x80\x9D as it was on %s (%s)? %s Keep both puts the old version next to it.",
             path_basename(cur), d, v->label, admin ? "Replace overwrites the current one (as the administrator)." : "Replace moves the current one to the Trash.");
    static const char *b[] = {"Replace", "Keep both", "Cancel"};
    dialog_open("Restore previous version", msg, b, 3, 0, 2, NULL, version_restore_cb, NULL);
    A.dlg.icon = DI_QUESTION;
}

static void version_compare(const char *cur, const char *ver) { // the folder now (left) and as it was (right)
    char a[PATH_MAX], b[PATH_MAX];
    snprintf(a, sizeof a, "%s", cur);
    snprintf(b, sizeof b, "%s", ver);
    sheet_close();
    if (!A.ap || !A.ap->cur) return;
    Tab *t = A.ap->cur;
    if (strcmp(t->pane[0].path, a)) pane_navigate(&t->pane[0], a, true);
    Panel *np = panel_split(A.ap, ZONE_RIGHT, NULL, b);
    if (np) cmp_start(t, np->cur);
}

// --- Properties layout: header (icon, name, summary) + sections of rounded cards with label/value rows ---

static void props_date(i64 t0, char *buf, size_t cap) {
    time_t t = (time_t)t0, now = time(NULL);
    struct tm tm, tn, ty;
    localtime_r(&t, &tm);
    localtime_r(&now, &tn);
    time_t yest = now - 86400;
    localtime_r(&yest, &ty);
    if (tm.tm_year == tn.tm_year && tm.tm_yday == tn.tm_yday) strftime(buf, cap, "Today, %H:%M", &tm);
    else if (tm.tm_year == ty.tm_year && tm.tm_yday == ty.tm_yday) strftime(buf, cap, "Yesterday, %H:%M", &tm);
    else strftime(buf, cap, "%-d %b %Y, %H:%M", &tm);
}

static u32 props_well(void) { return rgb_mix(COL_POPUP, 0x000000, theme_is_light(&T) ? 0.04f : 0.22f); }

// Section heading; returns the y where its card starts.
static f32 props_heading(f32 x, f32 y, const char *t) {
    Font *fs = &A.font_small;
    draw_text(fs, x + S(2), y, t, (int)strlen(t), C(COL_TEXT_FAINT));
    return y + roundf(fs->line_h + S(6));
}

// Card background for n rows of height rh (plus extra pixels); dividers between rows.
static void props_card(f32 x, f32 y, f32 w, int n, f32 rh, f32 extra) {
    f32 h = n * rh + extra;
    draw_rrect(x, y, w, h, S(8), C(props_well()));
    draw_rrect_outline(x, y, w, h, S(8), MAX(1.f, S(1)), C(rgb_mix(COL_POPUP, COL_TEXT, 0.12f)));
    for (int i = 1; i < n; i++) draw_rect(x + S(12), roundf(y + i * rh), w - S(24), 1, C(rgb_mix(props_well(), COL_TEXT, 0.08f)));
}

// One label/value row inside a card; btn (optional) is placed at the row's right end and returned in *rb.
static void props_line(f32 x, f32 y, f32 w, f32 rh, const char *label, const char *value, Font *vf, const char *btn, Rect *rb) {
    Font *fs = &A.font_small;
    f32 lw = roundf(S(118)), px = roundf(S(14));
    draw_text_fit(fs, x + px, text_y(fs, y, rh), lw - px, label, (int)strlen(label), C(COL_TEXT_DIM), 0);
    f32 vx = x + lw, vmax = x + w - px - vx;
    if (btn) {
        Font *f = &A.font;
        f32 bw = roundf(text_width(f, btn, (int)strlen(btn)) + S(24)), bh = roundf(S(26));
        Rect b = {roundf(x + w - S(8) - bw), roundf(y + (rh - bh) * 0.5f), bw, bh};
        sheet_button(b, btn, false, true);
        if (rb) *rb = b;
        vmax = b.x - S(10) - vx;
    }
    draw_text_fit(vf, vx, text_y(vf, y, rh), vmax, value, (int)strlen(value), C(COL_TEXT), 0);
}

// Scrolling area b cut at its edges: fade the content out (dialog colour) and draw a divider, only on the
// edges that have more content beyond them.
static void sheet_fade_edges(Rect b, f32 scroll, f32 maxs, f32 dpad) {
    f32 fh = roundf(S(22));
    Color solid = C(COL_POPUP), clear = solid;
    clear.a = 0;
    u32 line = rgb_mix(COL_POPUP, COL_TEXT, 0.12f);
    if (scroll < maxs - 0.5f) {
        draw_reserve(4, 6);
        int a0 = dv(b.x + 1, b.y + b.h - fh, clear, WU, WU), a1 = dv(b.x + b.w - 1, b.y + b.h - fh, clear, WU, WU);
        int a2 = dv(b.x + b.w - 1, b.y + b.h, solid, WU, WU), a3 = dv(b.x + 1, b.y + b.h, solid, WU, WU);
        di4(a0, a1, a2, a3);
        draw_rect(b.x + dpad, b.y + b.h, b.w - dpad * 2, 1, C(line));
    }
    if (scroll > 0.5f) {
        draw_reserve(4, 6);
        int a0 = dv(b.x + 1, b.y, solid, WU, WU), a1 = dv(b.x + b.w - 1, b.y, solid, WU, WU);
        int a2 = dv(b.x + b.w - 1, b.y + fh, clear, WU, WU), a3 = dv(b.x + 1, b.y + fh, clear, WU, WU);
        di4(a0, a1, a2, a3);
        draw_rect(b.x + dpad, b.y - 1, b.w - dpad * 2, 1, C(line));
    }
}

static void props_draw(void) {
    Sheet *s = &g_sheet;
    Font *f = &A.font, *fs = &A.font_small, *fm = A.mono_path ? &A.font_mono : fs;
    // height fits the content (measured last frame), up to the window
    f32 hdr = roundf(S(20)) + roundf(S(48)) + roundf(S(16)), ftr = roundf(S(32)) + roundf(S(20)) * 2;
    f32 want = s->pv_content > 0 ? hdr + s->pv_content + ftr : S(840);
    f32 w = roundf(MIN(S(560), A.W - S(40))), h = roundf(MIN(MIN(S(840), want), A.H - S(40)));
    if (fabsf(want - (hdr + s->pv_content + ftr)) > 0.5f || s->pv_content <= 0) A.redraw = true;
    Rect r = {roundf((A.W - w) * 0.5f), roundf((A.H - h) * 0.42f), w, h};
    s->r = r;
    draw_rect(0, 0, (f32)A.W, (f32)A.H, CA(0x000000, 0.45f));
    draw_rrect(r.x, r.y, r.w, r.h, S(12), C(COL_POPUP));
    draw_rrect_outline(r.x, r.y, r.w, r.h, S(12), 1, C(COL_POPUP_BORDER));
    memset(s->rperm, 0, sizeof s->rperm);
    memset(s->rsv_open, 0, sizeof s->rsv_open);
    memset(s->rsv_act, 0, sizeof s->rsv_act);
    s->rsv_admin = (Rect){0, 0, 0, 0};
    s->rchange = s->rsum = s->rcopy_sha = s->rcopy_md5 = s->rreveal = (Rect){0, 0, 0, 0};
    f32 pad = roundf(S(20)), cw = w - pad * 2;
    char buf[PATH_MAX + 64], b2[64], b3[64], b4[64];
    bool single = s->npaths == 1, isdir = single && s->have_st && S_ISDIR(s->st.st_mode);
    const char *base = single ? (s->paths[0][1] ? path_basename(s->paths[0]) : "/") : NULL;

    // header: icon, name (semibold), one-line summary
    f32 is = roundf(S(48)), ix = r.x + pad, iy = r.y + pad;
    if (single && (isdir || (s->stats && !s->have_st))) draw_path_icon(ix, iy, is, s->paths[0]);
    else if (single) { if (!draw_icon_for_name(ix, iy, is, base, s->have_st && (s->st.st_mode & 0111))) draw_file_icon(ix, iy, is, 0x8C8F99); }
    else draw_dir_icon(ix, iy, is, "", false);
    char title[NAME_MAX + 64], sum[256] = "";
    if (single) snprintf(title, sizeof title, "%s", base);
    else snprintf(title, sizeof title, "%d items", s->npaths);
    if (s->stats) {
        fmt_size(b2, sizeof b2, atomic_load(&s->stats->size));
        snprintf(sum, sizeof sum, "%s \xC2\xB7 %s%s", single ? "Folder" : "Selection", b2, atomic_load(&s->stats->done) ? "" : "\xE2\x80\xA6");
    } else if (single && s->have_st) {
        char tl[64] = "File";
        const char *dot = strrchr(base, '.');
        if (S_ISLNK(s->st.st_mode)) snprintf(tl, sizeof tl, "Link");
        else if (dot && dot != base && strlen(dot + 1) <= 8) {
            size_t k = 0;
            for (const char *c = dot + 1; *c && k + 6 < sizeof tl; c++) tl[k++] = (char)toupper((u8)*c);
            snprintf(tl + k, sizeof tl - k, " file");
        }
        fmt_size(b2, sizeof b2, (u64)s->st.st_size);
        snprintf(sum, sizeof sum, "%s \xC2\xB7 %s", tl, b2);
    }
    f32 tx = ix + is + roundf(S(14));
    Font *tf = &A.font_brand;
    draw_text_fit(tf, tx, iy + roundf(S(2)), r.x + w - pad - tx, title, (int)strlen(title), C(COL_TEXT_STRONG), 0);
    draw_text_fit(fs, tx, iy + roundf(tf->line_h + S(6)), r.x + w - pad - tx, sum, (int)strlen(sum), C(COL_TEXT_DIM), 0);

    // scrolling body between the header and the footer
    f32 bh = roundf(S(32)), foot = bh + pad * 2;
    s->rbody = (Rect){r.x, iy + is + roundf(S(16)), w, r.y + h - foot - (iy + is + roundf(S(16)))};
    s->pv_scroll = CLAMP(s->pv_scroll, 0.f, MAX(0.f, s->pv_content - s->rbody.h));
    ClipSave cs = draw_clip_push((SDL_Rect){(int)s->rbody.x, (int)s->rbody.y, (int)s->rbody.w, (int)s->rbody.h});
    f32 x = r.x + pad, y0 = s->rbody.y - s->pv_scroll, y = y0, rh = roundf(S(36)), gap = roundf(S(18));

    // General
    {
        const char *lab[5];
        char val[5][PATH_MAX + 64];
        int n = 0, reveal_row = -1;
        if (single) {
            lab[n] = "Type";
            snprintf(val[n++], sizeof val[0], "%s", isdir ? "Folder" : s->mime);
        }
        if (s->stats) {
            fmt_size(b2, sizeof b2, atomic_load(&s->stats->size));
            u64 nf = atomic_load(&s->stats->files), nd = atomic_load(&s->stats->dirs);
            fmt_count(b3, nf);
            fmt_count(b4, nd);
            lab[n] = "Size";
            snprintf(val[n++], sizeof val[0], "%s \xC2\xB7 %s file%s, %s folder%s%s", b2, b3, nf == 1 ? "" : "s", b4, nd == 1 ? "" : "s",
                     atomic_load(&s->stats->done) ? "" : " \xE2\x80\xA6");
        } else if (single && s->have_st) {
            char cnt[32];
            fmt_size(b2, sizeof b2, (u64)s->st.st_size);
            fmt_count(cnt, (u64)s->st.st_size);
            lab[n] = "Size";
            snprintf(val[n++], sizeof val[0], "%s (%s bytes)", b2, cnt);
        }
        if (single) {
            char par[PATH_MAX];
            parent_of(s->paths[0], par, sizeof par);
            lab[n] = "Location";
            reveal_row = n;
            tilde_path(par, val[n++], sizeof val[0]);
            if (s->link_target[0]) { lab[n] = "Link to"; snprintf(val[n++], sizeof val[0], "%s", s->link_target); }
        }
        y = props_heading(x, y, "General");
        props_card(x, y, cw, n, rh, 0);
        for (int i = 0; i < n; i++)
            props_line(x, y + i * rh, cw, rh, lab[i], val[i], fs, i == reveal_row ? "Show" : NULL, i == reveal_row ? &s->rreveal : NULL);
        y += n * rh + gap;
    }
    if (s->arc) { // Archive: what it holds, counted as it's read
        ArcInfoJob *aj = s->arc;
        bool done = atomic_load(&aj->done);
        const char *lab[3];
        char val[3][160];
        int n = 0;
        if (atomic_load(&aj->failed)) { lab[n] = "Contents"; snprintf(val[n++], sizeof val[0], "Can't be read"); }
        else {
            u64 nf = atomic_load(&aj->files), nd = atomic_load(&aj->dirs), us = atomic_load(&aj->size);
            fmt_count(b3, nf);
            fmt_count(b4, nd);
            lab[n] = "Contents";
            snprintf(val[n++], sizeof val[0], "%s file%s, %s folder%s%s", b3, nf == 1 ? "" : "s", b4, nd == 1 ? "" : "s", done ? "" : " \xE2\x80\xA6");
            fmt_size(b2, sizeof b2, us);
            lab[n] = "Unpacked size";
            if (done && s->have_st && us > 0 && (u64)s->st.st_size < us) // how much it saves
                snprintf(val[n++], sizeof val[0], "%s \xC2\xB7 packed to %d%%", b2, (int)MAX(1, (s->st.st_size * 100 + us / 2) / us));
            else snprintf(val[n++], sizeof val[0], "%s%s", b2, done ? "" : " \xE2\x80\xA6");
        }
        y = props_heading(x, y, "Archive");
        props_card(x, y, cw, n, rh, 0);
        for (int i = 0; i < n; i++) props_line(x, y + i * rh, cw, rh, lab[i], val[i], fs, NULL, NULL);
        y += n * rh + gap;
    }
    if (s->media) { // Media: what the file holds (nothing found: no card)
        const char *lab[16];
        char val[16][160];
        int n = props_media_rows(s->media, lab, val, (int)sizeof val[0]);
        if (n) {
            y = props_heading(x, y, "Media");
            props_card(x, y, cw, n, rh, 0);
            for (int i = 0; i < n; i++) props_line(x, y + i * rh, cw, rh, lab[i], val[i], fs, NULL, NULL);
            y += n * rh + gap;
        }
    }
    if (single && s->have_st) {
        // Dates
        const char *lab[3];
        char val[3][64];
        int n = 0;
        lab[n] = "Modified"; props_date(s->st.st_mtime, val[n++], 64);
        if (s->btime) { lab[n] = "Created"; props_date(s->btime, val[n++], 64); }
        lab[n] = "Accessed"; props_date(s->st.st_atime, val[n++], 64);
        y = props_heading(x, y, "Dates");
        props_card(x, y, cw, n, rh, 0);
        for (int i = 0; i < n; i++) props_line(x, y + i * rh, cw, rh, lab[i], val[i], fs, NULL, NULL);
        y += n * rh + gap;

        // Permissions: owner / group, then the read-write-execute grid with the octal mode as a chip
        y = props_heading(x, y, "Permissions");
        f32 gh = roundf(S(30)), grid = gh * 4 + roundf(S(8));
        props_card(x, y, cw, 2, rh, grid);
        props_line(x, y, cw, rh, "Owner", owner_name(s->st.st_uid), fs, NULL, NULL);
        props_line(x, y + rh, cw, rh, "Group", group_name(s->st.st_gid), fs, NULL, NULL);
        f32 gy = y + rh * 2 + roundf(S(4)), lw = roundf(S(118)), colw = roundf(S(82)), px = roundf(S(14));
        draw_rect(x + S(12), roundf(y + rh * 2), cw - S(24), 1, C(rgb_mix(props_well(), COL_TEXT, 0.08f)));
        static const char *who[3] = {"Owner", "Group", "Others"}, *what[3] = {"Read", "Write", "Execute"};
        for (int c = 0; c < 3; c++) draw_text(fs, x + lw + c * colw, text_y(fs, gy, gh), what[c], (int)strlen(what[c]), C(COL_TEXT_FAINT));
        snprintf(buf, sizeof buf, "%04o", (unsigned)(s->st.st_mode & 07777));
        f32 chw = roundf(text_width(fm, buf, 4) + S(16)), chh = roundf(S(22));
        Rect chip = {roundf(x + cw - S(12) - chw), roundf(gy + (gh - chh) * 0.5f), chw, chh};
        draw_rrect(chip.x, chip.y, chip.w, chip.h, chh * 0.5f, C(COL_CHIP));
        draw_text(fm, chip.x + S(8), text_y(fm, chip.y, chip.h), buf, 4, C(COL_TEXT2));
        for (int rr = 0; rr < 3; rr++) {
            f32 yy = gy + (rr + 1) * gh;
            draw_text(fs, x + px, text_y(fs, yy, gh), who[rr], (int)strlen(who[rr]), C(COL_TEXT_DIM));
            for (int c = 0; c < 3; c++) {
                int k = rr * 3 + c;
                s->rperm[k] = (Rect){x + lw + c * colw, roundf(yy + (gh - S(20)) * 0.5f), roundf(S(20)), roundf(S(20))};
                sheet_check(s->rperm[k], "", s->st.st_mode & (0400 >> k));
            }
        }
        y += rh * 2 + grid + gap;

        if (!isdir) {
            // Opens with: app icon + name, Change... on the right
            y = props_heading(x, y, "Opens with");
            props_card(x, y, cw, 1, rh + S(8), 0);
            DesktopApp *a = app_default_for(s->mime);
            f32 rr_h = rh + S(8), ais = roundf(S(24)), aix = x + roundf(S(14)), aiy = roundf(y + (rr_h - ais) * 0.5f);
            SDL_Texture *t = a ? app_icon_tex(a->icon, (int)ais) : NULL;
            if (t) { draw_flush(); SDL_RenderTexture(A.ren, t, NULL, &(SDL_FRect){aix, aiy, ais, ais}); }
            else draw_rrect(aix, aiy, ais, ais, S(6), C(COL_CHIP));
            const char *an = a ? a->name : "No default app";
            Font *bf = &A.font;
            f32 bw = roundf(text_width(bf, "Change\xE2\x80\xA6", 9) + S(24)), bh2 = roundf(S(26));
            s->rchange = (Rect){roundf(x + cw - S(8) - bw), roundf(y + (rr_h - bh2) * 0.5f), bw, bh2};
            sheet_button(s->rchange, "Change\xE2\x80\xA6", false, true);
            draw_text_fit(f, aix + ais + S(10), text_y(f, y, rr_h), s->rchange.x - S(10) - (aix + ais + S(10)), an, (int)strlen(an),
                          C(a ? COL_TEXT : COL_TEXT_DIM), 0);
            y += rr_h + gap;

            // Checksums
            y = props_heading(x, y, "Checksums");
            if (!s->sum) {
                props_card(x, y, cw, 1, rh, 0);
                draw_text(fs, x + S(14), text_y(fs, y, rh), "MD5 and SHA-256", 15, C(COL_TEXT_DIM));
                Font *bf2 = &A.font;
                f32 bw2 = roundf(text_width(bf2, "Calculate", 9) + S(24));
                s->rsum = (Rect){roundf(x + cw - S(8) - bw2), roundf(y + (rh - S(26)) * 0.5f), bw2, roundf(S(26))};
                sheet_button(s->rsum, "Calculate", false, true);
                y += rh;
            } else if (!atomic_load(&s->sum->done)) {
                u64 tot = atomic_load(&s->sum->total), pr = atomic_load(&s->sum->progress);
                props_card(x, y, cw, 1, rh, 0);
                snprintf(buf, sizeof buf, "Calculating\xE2\x80\xA6 %d%%", tot ? (int)(pr * 100 / tot) : 0);
                props_line(x, y, cw, rh, "Progress", buf, fs, NULL, NULL);
                y += rh;
            } else {
                props_card(x, y, cw, 2, rh, 0);
                props_line(x, y, cw, rh, "MD5", s->sum->md5, fm, "Copy", &s->rcopy_md5);
                props_line(x, y + rh, cw, rh, "SHA-256", s->sum->sha256, fm, "Copy", &s->rcopy_sha);
                y += rh * 2;
            }
            y += gap;
        }
    }
    if (s->snap) { // Previous versions: one row per version kept in a snapshot, newest first
        y = props_heading(x, y, "Previous versions");
        SnapJob *sj = s->snap;
        if (!atomic_load(&sj->done) || !sj->n) {
            const char *m = !atomic_load(&sj->done) ? "Looking for snapshots\xE2\x80\xA6"
                          : sj->note[0] ? sj->note : "No snapshots of it (Snapper, Timeshift or ZFS)";
            bool adm = atomic_load(&sj->done) && sj->noaccess && !sj->admin; // only root can read them: offer to look as root
            const char *al = "Show as administrator";
            f32 aw = adm ? roundf(text_width(f, al, (int)strlen(al)) + S(24)) : 0;
            int st2[4], ln2[4];
            int nl2 = wrap_text(fs, m, cw - S(28) - (adm ? aw + S(10) : 0), st2, ln2, 4);
            f32 ch = MAX(rh + (adm ? S(8) : 0), nl2 * fs->line_h + S(18));
            props_card(x, y, cw, 1, ch, 0);
            f32 ty0 = y + roundf((ch - nl2 * fs->line_h) * 0.5f);
            for (int i = 0; i < nl2; i++) draw_text(fs, x + S(14), ty0 + i * fs->line_h, m + st2[i], ln2[i], C(COL_TEXT_DIM));
            if (adm) {
                s->rsv_admin = (Rect){roundf(x + cw - S(8) - aw), roundf(y + (ch - S(26)) * 0.5f), aw, roundf(S(26))};
                sheet_button(s->rsv_admin, al, false, true);
            }
            y += ch + gap;
        } else {
            int nr = MIN(sj->n, 8);
            f32 vr = roundf(f->line_h + fs->line_h + S(18));
            props_card(x, y, cw, nr + (sj->n > nr), vr, 0);
            for (int i = 0; i < nr; i++) {
                SnapVer *v = &sj->v[i];
                f32 ry = y + i * vr, bh2 = roundf(S(26)), by2 = roundf(ry + (vr - bh2) * 0.5f);
                const char *a2 = v->dir ? "Compare" : "Restore\xE2\x80\xA6";
                f32 w2 = roundf(text_width(f, a2, (int)strlen(a2)) + S(24)), w1 = roundf(text_width(f, "Open", 4) + S(24));
                s->rsv_act[i] = (Rect){roundf(x + cw - S(8) - w2), by2, w2, bh2};
                s->rsv_open[i] = (Rect){s->rsv_act[i].x - S(6) - w1, by2, w1, bh2};
                sheet_button(s->rsv_open[i], "Open", false, !(v->dir && sj->admin));
                sheet_button(s->rsv_act[i], a2, false, v->dir ? !sj->admin : !v->same_as_now);
                char d1[64], l1[160], l2[300], sz[32] = "";
                if (v->when) props_date(v->when, d1, sizeof d1);
                else snprintf(d1, sizeof d1, "Unknown date");
                snprintf(l1, sizeof l1, "%s%s", d1, v->same_as_now ? "  \xC2\xB7  same as now" : "");
                if (!v->dir) fmt_size(sz, sizeof sz, v->size);
                char mt[64];
                props_date(v->mtime, mt, sizeof mt);
                size_t o = (size_t)snprintf(l2, sizeof l2, "%s", v->label);
                if (sz[0]) o += (size_t)snprintf(l2 + o, sizeof l2 - o, "  \xC2\xB7  %s", sz);
                o += (size_t)snprintf(l2 + o, sizeof l2 - o, "  \xC2\xB7  modified %s", mt);
                if (v->also) snprintf(l2 + o, sizeof l2 - o, "  \xC2\xB7  also in %d older snapshot%s", v->also, v->also == 1 ? "" : "s");
                f32 tw = s->rsv_open[i].x - S(10) - (x + S(14));
                draw_text_fit(f, x + S(14), ry + S(8), tw, l1, (int)strlen(l1), C(v->same_as_now ? COL_TEXT_DIM : COL_TEXT), 0);
                draw_text_fit(fs, x + S(14), ry + S(9) + f->line_h, tw, l2, (int)strlen(l2), C(COL_TEXT_DIM), 0);
            }
            if (sj->n > nr) {
                snprintf(buf, sizeof buf, "and %d older version%s", sj->n - nr, sj->n - nr == 1 ? "" : "s");
                draw_text(fs, x + S(14), text_y(fs, y + nr * vr, vr), buf, (int)strlen(buf), C(COL_TEXT_DIM));
            }
            y += (nr + (sj->n > nr)) * vr + gap;
        }
    }
    s->pv_content = y - gap + roundf(S(4)) - y0;
    draw_clip_pop(cs);
    sheet_fade_edges(s->rbody, s->pv_scroll, MAX(0.f, s->pv_content - s->rbody.h), pad);
    if (s->pv_content > s->rbody.h) { // scrollbar along the dialog's right edge
        f32 maxs = s->pv_content - s->rbody.h, tw = roundf(S(4)), th = MAX(S(24), s->rbody.h * s->rbody.h / s->pv_content);
        bool sh;
        f32 ty = sheet_scrollbar(&s->pv_scroll, maxs, (Rect){r.x + w - S(16), s->rbody.y, S(16), s->rbody.h}, s->rbody.y, s->rbody.h, th, &sh);
        draw_rrect(r.x + w - S(8) - tw * 0.5f, ty, tw, th, tw * 0.5f, C(sh ? COL_SCROLL_HOVER : COL_SCROLL));
    }
    f32 bw = roundf(S(96));
    s->rclose = (Rect){r.x + w - pad - bw, r.y + h - pad - bh, bw, bh};
    sheet_button(s->rclose, "Close", true, true);
}

// --- Batch rename -----------------------------------------------------------

static void str_replace_all(const char *src, const char *find, const char *rep, bool match_case, char *out, size_t cap) {
    size_t fl = strlen(find), o = 0;
    if (!fl) { snprintf(out, cap, "%s", src); return; }
    for (const char *p = src; *p && o + 1 < cap;) {
        bool hit = match_case ? !strncmp(p, find, fl) : !strncasecmp(p, find, fl);
        if (hit) {
            for (const char *q = rep; *q && o + 1 < cap; q++) out[o++] = *q;
            p += fl;
        } else {
            out[o++] = *p++;
        }
    }
    out[o] = 0;
}

// Expand the template for item i: {name} {ext} {n} {n:3} {date} {parent} {orig}
static void rename_expand(int i, char *out, size_t cap) {
    Sheet *s = &g_sheet;
    const char *orig = path_basename(s->paths[i]);
    struct stat st;
    bool ok = lstat(s->paths[i], &st) == 0;
    bool dir = ok && S_ISDIR(st.st_mode);
    const char *dot = dir ? NULL : strrchr(orig, '.');
    if (dot == orig) dot = NULL;
    int stem = dot ? (int)(dot - orig) : (int)strlen(orig);
    char par[PATH_MAX];
    parent_of(s->paths[i], par, sizeof par);
    size_t o = 0;
    for (const char *p = s->tmpl.buf; *p && o + 1 < cap;) {
        char tok[32] = "";
        if (*p == '{') {
            const char *e = strchr(p, '}');
            if (e && e - p < 30) {
                snprintf(tok, sizeof tok, "%.*s", (int)(e - p - 1), p + 1);
                p = e + 1;
            }
        }
        if (!tok[0] && *p) { out[o++] = *p++; continue; }
        char rep[NAME_MAX + 1] = "";
        if (!strcmp(tok, "name")) snprintf(rep, sizeof rep, "%.*s", stem, orig);
        else if (!strcmp(tok, "ext")) snprintf(rep, sizeof rep, "%s", dot ? dot : "");
        else if (!strcmp(tok, "orig")) snprintf(rep, sizeof rep, "%s", orig);
        else if (!strcmp(tok, "parent")) snprintf(rep, sizeof rep, "%s", par[1] ? path_basename(par) : "");
        else if (!strcmp(tok, "date") || !strcmp(tok, "time")) {
            struct tm tm;
            time_t t = ok ? st.st_mtime : 0;
            localtime_r(&t, &tm);
            strftime(rep, sizeof rep, !strcmp(tok, "date") ? "%Y-%m-%d" : "%H%M%S", &tm);
        } else if (!strncmp(tok, "n", 1) && (!tok[1] || tok[1] == ':')) {
            int pad = tok[1] == ':' ? atoi(tok + 2) : 0;
            snprintf(rep, sizeof rep, "%0*d", CLAMP(pad, 0, 12), s->num_start + i);
        } else {
            snprintf(rep, sizeof rep, "{%s}", tok); // unknown token: keep it
        }
        for (const char *q = rep; *q && o + 1 < cap; q++) out[o++] = *q;
    }
    out[o] = 0;
}

static void rename_recompute(void) {
    Sheet *s = &g_sheet;
    s->nconflicts = s->nchanges = 0;
    for (int i = 0; i < s->npaths; i++) {
        char a[NAME_MAX * 2 + 1], b[NAME_MAX * 2 + 1];
        rename_expand(i, a, sizeof a);
        str_replace_all(a, s->find.buf, s->repl.buf, s->match_case, b, sizeof b);
        if (s->case_mode) {
            bool start = true;
            for (char *q = b; *q; q++) {
                u8 c = (u8)*q;
                if (s->case_mode == 1) *q = (char)ascii_lower(c);
                else if (s->case_mode == 2) *q = (char)toupper(c);
                else { *q = (char)(start ? toupper(c) : ascii_lower(c)); start = c == ' ' || c == '_' || c == '-' || c == '.'; }
            }
        }
        free(s->newnames[i]);
        s->newnames[i] = strdup(b);
        s->status[i] = strcmp(b, path_basename(s->paths[i])) ? 1 : 0;
        s->nchanges += s->status[i] == 1;
    }
    // conflicts: invalid names, duplicates within the set, or an existing file outside the set
    for (int i = 0; i < s->npaths; i++) {
        const char *nn = s->newnames[i];
        bool bad = !nn[0] || strchr(nn, '/') || !strcmp(nn, ".") || !strcmp(nn, "..") || strlen(nn) > NAME_MAX;
        for (int k = 0; k < s->npaths && !bad; k++) {
            if (k == i) continue;
            char pi[PATH_MAX], pk[PATH_MAX];
            parent_of(s->paths[i], pi, sizeof pi);
            parent_of(s->paths[k], pk, sizeof pk);
            if (!strcmp(pi, pk) && !strcmp(nn, s->newnames[k])) bad = true;
        }
        if (!bad && s->status[i]) {
            char par[PATH_MAX], np[PATH_MAX];
            parent_of(s->paths[i], par, sizeof par);
            path_join(np, sizeof np, par, nn);
            struct stat st;
            if (lstat(np, &st) == 0) { // exists: fine only if it's one of the items being renamed away
                bool ours = false;
                for (int k = 0; k < s->npaths; k++) ours |= !strcmp(s->paths[k], np) && s->status[k];
                bad = !ours;
            }
        }
        if (bad) { s->status[i] = 2; s->nconflicts++; }
    }
}

static void rename_open(char **paths, int n, Pane *p) {
    if (n < 1) return;
    sheet_close();
    Sheet *s = &g_sheet;
    s->kind = SHEET_RENAME;
    s->paths = strv_dup(paths, n);
    s->npaths = n;
    s->pane = p;
    s->newnames = xcalloc((size_t)n, sizeof(char *));
    s->status = xcalloc((size_t)n, 1);
    te_set(&s->tmpl, "{name}{ext}", 0, 6); // "{name}" pre-selected
    te_set(&s->find, "", 0, 0);
    te_set(&s->repl, "", 0, 0);
    s->num_start = 1;
    rename_recompute();
    A.redraw = true;
}

// Rename a set of paths in two phases (via temporary names) so swaps and chains work.
static int rename_many(char **from, char **to, int n) {
    char **tmp = xcalloc((size_t)n, sizeof(char *));
    int done = 0, i;
    for (i = 0; i < n; i++) {
        char par[PATH_MAX], t[PATH_MAX + 64];
        parent_of(from[i], par, sizeof par);
        snprintf(t, sizeof t, "%s/.fe-rename-%d-%d", par, (int)getpid(), i);
        if (rename(from[i], t)) break;
        tmp[i] = strdup(t);
    }
    if (i < n) { // undo phase 1
        int e = errno;
        for (int k = i - 1; k >= 0; k--) rename(tmp[k], from[k]);
        strv_free(tmp, n);
        toast("Rename failed: %s", strerror(e));
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (rename_noreplace(AT_FDCWD, tmp[i], AT_FDCWD, to[i]) == 0) done++;
        else rename(tmp[i], from[i]); // put it back under its old name
    }
    strv_free(tmp, n);
    return done;
}

static void rename_apply(void) {
    Sheet *s = &g_sheet;
    if (s->nconflicts || !s->nchanges) return;
    char **from = xmalloc((size_t)s->nchanges * sizeof(char *)), **to = xmalloc((size_t)s->nchanges * sizeof(char *));
    int n = 0;
    for (int i = 0; i < s->npaths; i++) {
        if (s->status[i] != 1) continue;
        char par[PATH_MAX], np[PATH_MAX];
        parent_of(s->paths[i], par, sizeof par);
        path_join(np, sizeof np, par, s->newnames[i]);
        from[n] = strdup(s->paths[i]);
        to[n] = strdup(np);
        n++;
    }
    int done = rename_many(from, to, n);
    if (done == n) {
        undo_push(U_RENAME, from, to, NULL, n);
        toast("Renamed %d item%s", n, n == 1 ? "" : "s");
    } else if (done) {
        toast("Renamed %d of %d items", done, n);
    }
    refresh_after(to, n, NULL, 0);
    strv_free(from, n);
    strv_free(to, n);
    sheet_close();
}

static void rename_draw(void) {
    Sheet *s = &g_sheet;
    Font *f = &A.font, *fs = &A.font_small;
    f32 w = roundf(MIN(S(720), A.W - S(40))), h = roundf(MIN(S(620), A.H - S(40)));
    Rect r = {roundf((A.W - w) * 0.5f), roundf((A.H - h) * 0.42f), w, h};
    s->r = r;
    char title[64];
    snprintf(title, sizeof title, "Rename %d items", s->npaths);
    sheet_frame(r, title, "Tokens: {name} {ext} {n} {n:3} {date} {time} {parent} {orig}");
    f32 pad = roundf(S(20)), x = r.x + pad, y = r.y + pad + roundf(S(52)), lw = roundf(S(104)), fh = roundf(S(30));
    static const char *labels[3] = {"Pattern", "Find / Replace", NULL};
    TextEdit *tes[3] = {&s->tmpl, &s->find, &s->repl};
    f32 fw = (w - pad * 2 - lw);
    for (int i = 0; i < 3; i++) {
        f32 yy = y + i * (fh + S(8));
        if (labels[i]) draw_text_fit(fs, x, text_y(fs, yy, fh), lw - S(6), labels[i], (int)strlen(labels[i]), C(COL_TEXT_DIM), 0);
        f32 ww = i == 0 ? fw : (fw - S(8)) * 0.5f;
        f32 xx = x + lw + (i == 2 ? (fw + S(8)) * 0.5f : 0);
        f32 yy2 = i == 2 ? y + (fh + S(8)) : yy;
        s->rfield[i] = (Rect){xx, yy2, ww, fh};
        sheet_field(s->rfield[i], tes[i], s->focus == i, i == 1 ? "text to find" : i == 2 ? "replace with" : NULL);
    }
    y += 2 * (fh + S(8));
    // options rows: case on row 1, match case + number start on row 2 (never overflows narrow windows)
    static const char *cases[4] = {"Keep case", "lower", "UPPER", "Title"};
    f32 cx = x + lw, bw = roundf(S(80)), bh = roundf(S(26));
    draw_text(fs, x, text_y(fs, y, bh), "Options", 7, C(COL_TEXT_DIM));
    for (int i = 0; i < 4; i++) {
        s->rcase[i] = (Rect){cx + i * (bw + S(4)), y, bw, bh};
        bool on = s->case_mode == i, hv = hot(s->rcase[i]);
        draw_rrect(s->rcase[i].x, y, bw, bh, S(6), on ? CA(COL_ACCENT, 0.3f) : C(hv ? COL_CONTROL_HOVER : COL_CONTROL));
        f32 tw = text_width(fs, cases[i], (int)strlen(cases[i]));
        draw_text(fs, s->rcase[i].x + (bw - tw) * 0.5f, text_y(fs, y, bh), cases[i], (int)strlen(cases[i]), on ? C(COL_ACCENT) : C(COL_TEXT));
    }
    y += bh + roundf(S(6));
    s->rmatch = (Rect){cx, y, roundf(S(110)), bh};
    sheet_check(s->rmatch, "Match case", s->match_case);
    f32 nx = cx + roundf(S(126));
    char nb[48];
    snprintf(nb, sizeof nb, "{n} from %d", s->num_start);
    draw_text(fs, nx, text_y(fs, y, bh), nb, (int)strlen(nb), C(COL_TEXT_DIM));
    f32 nbx = nx + text_width(fs, nb, (int)strlen(nb)) + S(8);
    s->rnum_minus = (Rect){nbx, y, bh, bh};
    s->rnum_plus = (Rect){nbx + bh + S(4), y, bh, bh};
    sheet_button(s->rnum_minus, "\xE2\x88\x92", false, s->num_start > 0);
    sheet_button(s->rnum_plus, "+", false, true);
    y += bh + roundf(S(12));
    // preview list
    f32 foot = roundf(S(32)) + pad * 2;
    Rect lr = {r.x + pad * 0.5f, y, w - pad, r.y + h - foot - y};
    draw_rrect(lr.x, lr.y, lr.w, lr.h, S(8), C(COL_SUNKEN));
    f32 rh = roundf(S(24));
    f32 max_sc = MAX(0.f, (f32)s->npaths * rh + S(8) - lr.h);
    f32 sbw = max_sc > 0 ? roundf(S(12)) : 0;
    f32 half = (lr.w - sbw - S(40)) * 0.5f;
    ClipSave cs = draw_clip_push((SDL_Rect){(int)lr.x + 2, (int)lr.y + 2, (int)(lr.w - sbw) - 4, (int)lr.h - 4});
    s->rn_scroll = CLAMP(s->rn_scroll, 0.f, max_sc);
    for (int i = (int)(s->rn_scroll / rh); i < s->npaths; i++) {
        f32 yy = lr.y + S(4) + (f32)i * rh - s->rn_scroll;
        if (yy >= lr.y + lr.h) break;
        const char *old = path_basename(s->paths[i]);
        draw_text_fit(f, lr.x + S(12), text_y(f, yy, rh), half - S(12), old, (int)strlen(old), C(COL_TEXT_DIM), 0);
        draw_chevron(lr.x + S(12) + half + S(8), yy + rh * 0.5f, S(6), 1, MAX(1.f, S(1.3f)), C(COL_TEXT_FAINT));
        Color nc = s->status[i] == 2 ? C(COL_DANGER) : s->status[i] == 1 ? C(COL_TEXT_STRONG) : C(COL_TEXT_FAINT);
        draw_text_fit(f, lr.x + S(28) + half, text_y(f, yy, rh), half - S(8), s->newnames[i], (int)strlen(s->newnames[i]), nc, 0);
    }
    draw_clip_pop(cs);
    if (max_sc > 0) {
        f32 content = lr.h + max_sc, tw = roundf(S(4)), th = MAX(S(24), lr.h * lr.h / content);
        bool sh;
        f32 ty = sheet_scrollbar(&s->rn_scroll, max_sc, (Rect){lr.x + lr.w - S(14), lr.y + S(4), S(14), lr.h - S(8)}, lr.y + S(4), lr.h - S(8), th, &sh);
        draw_rrect(lr.x + lr.w - S(6) - tw * 0.5f, ty, tw, th, tw * 0.5f, C(sh ? COL_SCROLL_HOVER : COL_SCROLL));
    }
    // footer
    char st[96];
    if (s->nconflicts) snprintf(st, sizeof st, "%d conflict%s (duplicate, invalid, or already exists)", s->nconflicts, s->nconflicts == 1 ? "" : "s");
    else snprintf(st, sizeof st, "%d of %d will be renamed", s->nchanges, s->npaths);
    f32 by = r.y + h - pad - roundf(S(32));
    draw_text(fs, x, text_y(fs, by, S(32)), st, (int)strlen(st), C(s->nconflicts ? COL_DANGER_TEXT : COL_TEXT_DIM));
    f32 bw2 = roundf(S(96));
    s->rapply = (Rect){r.x + w - pad - bw2, by, bw2, roundf(S(32))};
    s->rcancel = (Rect){s->rapply.x - S(8) - bw2, by, bw2, roundf(S(32))};
    sheet_button(s->rcancel, "Cancel", false, true);
    sheet_button(s->rapply, "Rename", true, !s->nconflicts && s->nchanges > 0);
}

// --- Connect to server ---------------------------------------------------------------------------------

static bool cn_field_visible(int f) {
    if (f == CN_NAME) return true;
    const char *sch = g_net_protos[g_sheet.cn_proto].scheme;
    if (f == CN_DOMAIN) return !strcmp(sch, "smb");
    if (f == CN_USER || f == CN_PASS) return strcmp(sch, "nfs") != 0; // NFS: access by host
    return true;
}

static void cn_addr(NetAddr *a) {
    Sheet *s = &g_sheet;
    memset(a, 0, sizeof *a);
    a->proto = s->cn_proto;
    snprintf(a->host, sizeof a->host, "%s", s->cn[CN_HOST].buf);
    snprintf(a->port, sizeof a->port, "%s", s->cn[CN_PORT].buf);
    snprintf(a->path, sizeof a->path, "%s", s->cn[CN_PATH].buf);
    if (cn_field_visible(CN_USER)) snprintf(a->user, sizeof a->user, "%s", s->cn[CN_USER].buf);
    if (cn_field_visible(CN_DOMAIN)) snprintf(a->domain, sizeof a->domain, "%s", s->cn[CN_DOMAIN].buf);
    // "host:port" or "host/path" typed into the server field
    char *sl = strchr(a->host, '/');
    if (sl) { if (!a->path[0]) snprintf(a->path, sizeof a->path, "%s", sl + 1); *sl = 0; }
    char *co = strchr(a->host, ':');
    if (co && co == strrchr(a->host, ':') && a->host[0] != '[') { // exactly one ':' (not an IPv6 address)
        if (!a->port[0]) snprintf(a->port, sizeof a->port, "%.6s", co + 1);
        *co = 0;
    }
}

static void cn_fill(const NetAddr *a) {
    Sheet *s = &g_sheet;
    s->cn_proto = a->proto;
    const char *v[CN_COUNT] = {a->host, a->port, a->path, a->user, "", a->domain};
    for (int f = 0; f < CN_COUNT; f++) te_set(&s->cn[f], v[f], (int)strlen(v[f]), (int)strlen(v[f]));
}

// saved: index into A.servers to prefill (password focused), -1 = empty form
static void cn_name(const NetAddr *a, char *name, size_t cap);

static void connect_open(int saved) {
    sheet_close();
    Sheet *s = &g_sheet;
    s->kind = SHEET_CONNECT;
    s->cn_remember = true;
    s->cn_edit = -1;
    s->cn_icon[0] = 0;
    s->cn_pick = false;
    for (int f = 0; f < CN_ALL; f++) te_set(&s->cn[f], "", 0, 0);
    NetAddr a;
    if (saved >= 0 && saved < A.nservers && net_parse(A.servers[saved].uri, &a)) { // edit a saved server
        cn_fill(&a);
        // a name made from the address stays automatic (empty field: follows address edits); a chosen one is shown
        char auto_name[64];
        cn_name(&a, auto_name, sizeof auto_name); // (Name is still empty here)
        const char *nm = A.servers[saved].name;
        if (strcmp(nm, auto_name)) te_set(&s->cn[CN_NAME], nm, (int)strlen(nm), (int)strlen(nm));
        snprintf(s->cn_icon, sizeof s->cn_icon, "%s", A.servers[saved].icon);
        s->cn_edit = saved;
        s->cn_focus = CN_HOST;
    }
    A.redraw = true;
}

// An address typed in the path bar: the dialog prefilled (not remembered unless ticked), password focused.
static void connect_open_addr(const NetAddr *a) {
    connect_open(-1);
    cn_fill(a);
    g_sheet.cn_remember = false;
    g_sheet.cn_focus = cn_field_visible(CN_PASS) ? CN_PASS : CN_HOST;
}

// The display name: what was typed in Name, else made from the address.
static void cn_name(const NetAddr *a, char *name, size_t cap) {
    const char *typed = g_sheet.cn[CN_NAME].buf;
    while (*typed == ' ') typed++;
    if (typed[0]) { snprintf(name, cap, "%s", typed); for (char *c = name; *c; c++) if (*c == '\t' || *c == '\n') *c = ' '; return; }
    if (a->path[0]) snprintf(name, cap, "%.40s/%.20s", a->host, a->path);
    else snprintf(name, cap, "%.63s", a->host);
}

// Edit mode: write the form back into the saved server (no connection). A typed password is kept only if ticked.
static bool connect_save_edit(void) {
    Sheet *s = &g_sheet;
    NetAddr a;
    cn_addr(&a);
    if (s->cn_edit < 0 || s->cn_edit >= A.nservers || !a.host[0]) return false;
    char uri[1024], name[64];
    net_uri(&a, uri, sizeof uri);
    cn_name(&a, name, sizeof name);
    net_server_update(s->cn_edit, name, uri, s->cn_icon);
    if (s->cn_remember_pw && s->cn[CN_PASS].buf[0] && secret_available() && cn_field_visible(CN_PASS))
        secret_put_async(uri, s->cn[CN_PASS].buf);
    return true;
}

static void connect_go(void) {
    Sheet *s = &g_sheet;
    NetAddr a;
    cn_addr(&a);
    if (!a.host[0] || !net_proto_available(s->cn_proto)) return;
    char uri[1024];
    net_uri(&a, uri, sizeof uri);
    if (s->cn_edit >= 0) { // a saved server: update it, connect with its keyring password (or the one typed now)
        int i = s->cn_edit;
        bool typed = cn_field_visible(CN_PASS) && s->cn[CN_PASS].buf[0];
        bool keep = s->cn_remember_pw && typed && secret_available();
        char pw[256];
        snprintf(pw, sizeof pw, "%s", typed ? s->cn[CN_PASS].buf : "");
        s->cn_remember_pw = false; // stored after a successful login instead
        connect_save_edit();
        toast("Connecting to %s\xE2\x80\xA6", A.servers[i].name);
        dev_start_net(A.servers[i].uri, a.user, a.domain, pw, !typed, keep);
        explicit_bzero(pw, sizeof pw);
        sheet_close();
        init_places();
        return;
    }
    if (s->cn_remember || s->cn_remember_pw) {
        char name[64];
        cn_name(&a, name, sizeof name);
        net_server_save(name, uri, s->cn_icon);
    }
    toast("Connecting to %s\xE2\x80\xA6", a.host);
    bool keep = s->cn_remember_pw && cn_field_visible(CN_PASS) && secret_available();
    dev_start_net(uri, a.user, a.domain, cn_field_visible(CN_PASS) ? s->cn[CN_PASS].buf : "", false, keep);
    sheet_close();
    init_places();
}

// The icon currently chosen in the dialog ("" = the sheet's default: globe for servers, an add-on sheet's own).
static const char *cn_icon_key(void) {
    return g_sheet.cn_icon[0] ? g_sheet.cn_icon : g_sheet.kind == SHEET_ADDON ? addon_sheet_icon() : g_sheet.kind == SHEET_BORG ? BORG_ICON_DEFAULT : "";
}
static const char *cn_icon_default(void) {
    return g_sheet.kind == SHEET_ADDON ? addon_sheet_icon() : g_sheet.kind == SHEET_BORG ? BORG_ICON_DEFAULT : NET_ICON_DEFAULT;
}

// The icon picker: a popover under the Display icon button with the built-in icons by group, then the custom
// ones (net-*.svg in the icon themes folder); the hovered icon's name in its footer.
static void connect_icon_picker_draw(void) {
    Sheet *s = &g_sheet;
    Font *fs = &A.font_small;
    Rect ib = s->cn_ricon;
    f32 pad = roundf(S(10)), cs = roundf(S(38)), hh = roundf(fs->line_h + S(10)), foot = roundf(S(34));
    f32 w = ib.w, gw = w - pad * 2;
    int cols = MAX(1, (int)(gw / cs));
    cs = floorf(gw / cols);
    int ngroups = (int)ARRAY_COUNT(g_net_icon_groups);
    // content height: each group's header + rows (custom: its icons or a hint line)
    f32 ch = 0;
    for (int g = 0; g <= ngroups; g++) {
        int n = 0;
        for (int i = 0; i < net_icon_count(); i++) n += (i < NET_ICON_BUILTIN ? g_net_icons[i].group : ngroups) == g;
        ch += hh + (g == ngroups && !n ? roundf(fs->line_h * 2 + S(8)) : ((n + cols - 1) / cols) * cs) + roundf(S(4));
    }
    s->cn_pick_content = ch;
    f32 below = A.H - (ib.y + ib.h + S(6)) - S(12), above = ib.y - S(6) - S(12);
    f32 want = MIN(ch + foot + pad, roundf(S(420)));
    f32 h = MIN(want, MAX(below, above));
    Rect r = {ib.x, below >= want || below >= above ? ib.y + ib.h + S(6) : ib.y - S(6) - h, w, h};
    s->cn_rpick = r;
    draw_rrect(r.x, r.y, r.w, r.h, S(10), C(COL_POPUP));
    draw_rrect_outline(r.x, r.y, r.w, r.h, S(10), 1, C(rgb_mix(COL_POPUP, COL_TEXT, 0.18f)));
    Rect body = {r.x, r.y + S(4), r.w, r.h - foot - S(4)};
    s->cn_rpick_body = body;
    s->cn_pick_scroll = CLAMP(s->cn_pick_scroll, 0, MAX(0.f, ch - body.h + S(4)));
    ClipSave cl = draw_clip_push((SDL_Rect){(int)body.x, (int)body.y, (int)body.w, (int)body.h});
    int sel = net_icon_find(cn_icon_key()), hov = -1;
    s->cn_ncell = 0;
    f32 y = body.y - s->cn_pick_scroll;
    f32 is = roundf(S(22));
    for (int g = 0; g <= ngroups; g++) {
        const char *gt = g < ngroups ? g_net_icon_groups[g] : "Custom";
        draw_text(fs, r.x + pad + S(2), y + S(4), gt, (int)strlen(gt), C(COL_TEXT_FAINT));
        y += hh;
        int k = 0;
        for (int i = 0; i < net_icon_count(); i++) {
            if ((i < NET_ICON_BUILTIN ? g_net_icons[i].group : ngroups) != g) continue;
            Rect c = {r.x + pad + (k % cols) * cs, y + (k / cols) * cs, cs, cs};
            k++;
            bool vis = c.y + c.h > body.y && c.y < body.y + body.h;
            if (vis && s->cn_ncell < (int)ARRAY_COUNT(s->cn_rcell)) { s->cn_rcell[s->cn_ncell] = c; s->cn_cell_idx[s->cn_ncell++] = i; }
            if (!vis) continue;
            bool h = hand_if(A.mouse_in && in_rect(body, A.mx, A.my) && in_rect(c, A.mx, A.my));
            if (h) hov = i;
            f32 in = roundf(S(2));
            if (i == sel) {
                draw_rrect(c.x + in, c.y + in, c.w - in * 2, c.h - in * 2, S(7), CA(COL_ACCENT, 0.22f));
                draw_rrect_outline(c.x + in, c.y + in, c.w - in * 2, c.h - in * 2, S(7), MAX(1.f, S(1.3f)), C(COL_ACCENT));
            } else if (h) draw_rrect(c.x + in, c.y + in, c.w - in * 2, c.h - in * 2, S(7), C(COL_HOVER));
            Glyph *gl = icon_glyph(ICON_NET_BASE + i, (int)is);
            if (gl) draw_glyph(gl, roundf(c.x + (c.w - is) * 0.5f), roundf(c.y + (c.h - is) * 0.5f), (Color){1, 1, 1, 1});
        }
        if (g == ngroups && !k) { // no custom icons yet: how to add them
            const char *h1 = "Add your own: net-<name>.svg files in a folder of", *h2 = "the icon themes folder (Options > Appearance).";
            draw_text_fit(fs, r.x + pad + S(2), y, gw, h1, (int)strlen(h1), C(COL_TEXT_DIM), 0);
            draw_text_fit(fs, r.x + pad + S(2), y + fs->line_h, gw, h2, (int)strlen(h2), C(COL_TEXT_DIM), 0);
            y += roundf(fs->line_h * 2 + S(8));
        } else y += ((k + cols - 1) / cols) * cs;
        y += roundf(S(4));
    }
    draw_clip_pop(cl);
    // footer: the hovered icon's name (else the selected one's)
    f32 fy = r.y + r.h - foot;
    draw_rect(r.x + S(10), fy, r.w - S(20), 1, C(rgb_mix(COL_POPUP, COL_TEXT, 0.10f)));
    int show = hov >= 0 ? hov : sel;
    const char *lbl = net_icon_label(show);
    char line[160];
    if (show >= NET_ICON_BUILTIN) snprintf(line, sizeof line, "%s  \xC2\xB7  %s", lbl, g_net_custom[show - NET_ICON_BUILTIN].theme);
    else snprintf(line, sizeof line, "%s", lbl);
    draw_text_fit(fs, r.x + pad + S(2), text_y(fs, fy, foot), gw, line, (int)strlen(line), C(hov >= 0 ? COL_TEXT : COL_TEXT_DIM), 0);
}

// Icon row (Connect dialog, add-on sheets): a button showing the current icon; opens the picker.
static void sheet_icon_row(f32 x, f32 y, f32 cw, f32 rh, f32 lw0) {
    Sheet *s = &g_sheet;
    Font *f = &A.font, *fs = &A.font_small;
    f32 fh0 = roundf(S(30));
    draw_text(fs, x + S(14), text_y(fs, y, rh), "Icon", 4, C(COL_TEXT_DIM));
    Rect ib = {x + lw0, roundf(y + (rh - fh0) * 0.5f), cw - lw0 - S(10), fh0};
    s->cn_ricon = ib;
    bool ih = hot(ib) || s->cn_pick;
    draw_rrect(ib.x, ib.y, ib.w, ib.h, S(6), C(ih ? COL_FIELD_HOVER : COL_FIELD));
    if (s->cn_pick) draw_rrect_outline(ib.x, ib.y, ib.w, ib.h, S(6), MAX(1.f, S(1.2f)), C(COL_ACCENT));
    f32 is0 = roundf(S(18));
    draw_net_icon(ib.x + S(8), ib.y + (ib.h - is0) * 0.5f, is0, cn_icon_key(), 1.f);
    const char *il = net_icon_label(net_icon_find(cn_icon_key()));
    draw_text_fit(f, ib.x + S(8) + is0 + S(8), text_y(f, ib.y, ib.h), ib.w - is0 - S(48), il, (int)strlen(il), C(COL_TEXT), 0);
    draw_chevron(ib.x + ib.w - S(16), ib.y + ib.h * 0.5f, S(9), s->cn_pick ? 2 : 3, MAX(1.f, S(1.3f)), C(COL_TEXT_DIM));
}

static void connect_draw(void) {
    Sheet *s = &g_sheet;
    Font *f = &A.font, *fs = &A.font_small;
    int nsv = 0, nvis = 0; // (saved servers are edited from the sidebar: right-click > Edit)
    for (int k = 0; k < CN_COUNT; k++) nvis += cn_field_visible(k) && k != CN_PORT; // port shares the server row
    f32 pad = roundf(S(20)), rh = roundf(S(44)), srh = roundf(S(40)), gap = roundf(S(16)), hh = roundf(fs->line_h + S(6));
    f32 h = pad + roundf(S(62)) + (nsv ? hh + nsv * srh + gap : 0) + hh + roundf(S(32)) + gap + hh + nvis * rh + gap +
            roundf(S(48)) + (cn_field_visible(CN_PASS) && s->cn_edit < 0 ? roundf(S(28)) : 0) + roundf(S(32)) + pad +
            hh + rh * 2 + gap; // Name block (display name + icon)
    f32 w = roundf(MIN(S(560), A.W - S(40)));
    if (s->cn_content > 0) h = MAX(h, s->cn_content + pad * 2 + roundf(S(62)) + roundf(S(16)) + roundf(S(32))); // last frame's content
    h = MIN(h, A.H - S(40));
    Rect r = {roundf((A.W - w) * 0.5f), roundf((A.H - h) * 0.42f), w, h};
    s->r = r;
    if (s->cn_edit >= 0 && s->cn_edit < A.nservers) sheet_frame(r, "Edit server", A.servers[s->cn_edit].name);
    else sheet_frame(r, "Connect to server", "Files on another computer, NAS or server");
    f32 x = r.x + pad, cw = w - pad * 2, bh = roundf(S(32));
    s->cn_body = (Rect){x, r.y + pad + roundf(S(62)), cw, h - pad * 2 - roundf(S(62)) - bh - roundf(S(16))};
    s->cn_scroll = CLAMP(s->cn_scroll, 0.f, s->cn_max_scroll);
    f32 y = s->cn_body.y - s->cn_scroll;
    ClipSave cs = draw_clip_push((SDL_Rect){(int)floorf(s->cn_body.x), (int)floorf(s->cn_body.y), (int)ceilf(s->cn_body.w), (int)ceilf(s->cn_body.h)});
    // saved servers
    for (int k = 0; k < 8; k++) s->cn_rsaved[k] = s->cn_rforget[k] = (Rect){0, 0, 0, 0};
    if (nsv) {
        y = props_heading(x, y, "Saved servers");
        props_card(x, y, cw, nsv, srh, 0);
        for (int k = 0; k < nsv; k++) {
            Rect rr = {x, y + k * srh, cw, srh};
            s->cn_rsaved[k] = rr;
            if (hot(rr)) draw_rrect(rr.x + S(3), rr.y + S(3), rr.w - S(6), rr.h - S(6), S(6), C(COL_HOVER));
            Rect fx = {roundf(rr.x + rr.w - S(34)), roundf(rr.y + (srh - S(24)) * 0.5f), roundf(S(24)), roundf(S(24))};
            s->cn_rforget[k] = fx;
            bool fh = hot(fx);
            if (fh) draw_rrect(fx.x, fx.y, fx.w, fx.h, S(5), C(COL_CHIP));
            draw_cross(fx.x + fx.w * 0.5f, fx.y + fx.h * 0.5f, S(4.5f), MAX(1.f, S(1.3f)), C(fh ? COL_TEXT : COL_TEXT_FAINT));
            f32 nx = rr.x + S(14), nw = text_width(f, A.servers[k].name, (int)strlen(A.servers[k].name));
            draw_text_fit(f, nx, text_y(f, rr.y, srh), cw * 0.45f, A.servers[k].name, (int)strlen(A.servers[k].name), C(COL_TEXT), 0);
            f32 ux = nx + MIN(nw, cw * 0.45f) + S(12);
            draw_text_fit(fs, ux, text_y(fs, rr.y, srh), fx.x - S(8) - ux, A.servers[k].uri, (int)strlen(A.servers[k].uri), C(COL_TEXT_FAINT), 0);
        }
        y += nsv * srh + gap;
    }
    // display name (optional): how the server is labelled in the sidebar
    {
        y = props_heading(x, y, "Display");
        props_card(x, y, cw, 2, rh, 0);
        f32 lw0 = roundf(S(110)), fh0 = roundf(S(30));
        draw_text(fs, x + S(14), text_y(fs, y, rh), "Name", 4, C(COL_TEXT_DIM));
        Rect nr = {x + lw0, roundf(y + (rh - fh0) * 0.5f), cw - lw0 - S(10), fh0};
        s->cn_rf[CN_NAME] = nr;
        NetAddr na0;
        cn_addr(&na0);
        char auto_name[96] = "Same as the server name";
        if (na0.host[0]) {
            char tmp[64];
            const char *keep = s->cn[CN_NAME].buf; // cn_name prefers the typed name: compute the automatic one
            char saved_c = keep[0];
            s->cn[CN_NAME].buf[0] = 0;
            cn_name(&na0, tmp, sizeof tmp);
            s->cn[CN_NAME].buf[0] = saved_c;
            snprintf(auto_name, sizeof auto_name, "%s", tmp);
        }
        sheet_field(nr, &s->cn[CN_NAME], s->cn_focus == CN_NAME, auto_name);
        y += rh;
        sheet_icon_row(x, y, cw, rh, lw0);
        y += rh + gap;
    }
    // protocol chips
    y = props_heading(x, y, "Protocol");
    f32 chh = roundf(S(30)), cgap = roundf(S(6)), chw = roundf((cw - cgap * (NET_PROTO_COUNT - 1)) / NET_PROTO_COUNT);
    for (int i = 0; i < NET_PROTO_COUNT; i++) {
        Rect cr = {x + i * (chw + cgap), y, chw, chh};
        s->cn_rproto[i] = cr;
        bool on = s->cn_proto == i, hv = A.mouse_in && in_rect(cr, A.mx, A.my), ok = net_proto_available(i);
        hand_if(hv && ok);
        draw_rrect(cr.x, cr.y, cr.w, cr.h, S(7), C(on ? COL_ACCENT : hv ? COL_CONTROL_HOVER : COL_CONTROL));
        const char *l = g_net_protos[i].label;
        f32 tw = text_width(fs, l, (int)strlen(l));
        draw_text(fs, cr.x + (cr.w - tw) * 0.5f, text_y(fs, cr.y, cr.h), l, (int)strlen(l), C(on ? COL_ON_ACCENT : ok ? COL_TEXT : COL_TEXT_FAINT));
    }
    y += chh + gap;
    // fields
    y = props_heading(x, y, "Server");
    props_card(x, y, cw, nvis, rh, 0);
    const char *sch = g_net_protos[s->cn_proto].scheme;
    const char *labels[CN_COUNT] = {"Server", "Port", !strcmp(sch, "smb") ? "Share" : !strcmp(sch, "nfs") ? "Export" : "Folder", "User",
                                    "Password", "Domain"};
    char portph[16];
    snprintf(portph, sizeof portph, "%d", g_net_protos[s->cn_proto].port);
    const char *ph[CN_COUNT] = {"nas.local or 192.168.1.10", portph, !strcmp(sch, "smb") ? "share name (optional)" : "/ (optional)",
                                "username (optional)", "", "WORKGROUP (optional)"};
    for (int k = 0; k < CN_COUNT; k++) s->cn_rf[k] = (Rect){0, 0, 0, 0};
    f32 lw = roundf(S(110)), fh = roundf(S(30));
    int row = 0;
    for (int k = 0; k < CN_COUNT; k++) {
        if (!cn_field_visible(k) || k == CN_PORT) continue;
        f32 ry = y + row * rh, fy = roundf(ry + (rh - fh) * 0.5f);
        draw_text(fs, x + S(14), text_y(fs, ry, rh), labels[k], (int)strlen(labels[k]), C(COL_TEXT_DIM));
        f32 fx = x + lw, fw = cw - lw - S(10);
        if (k == CN_HOST) { // server + port on one row
            f32 pw = roundf(S(72));
            Rect pr = {x + cw - S(10) - pw, fy, pw, fh};
            s->cn_rf[CN_PORT] = pr;
            sheet_field(pr, &s->cn[CN_PORT], s->cn_focus == CN_PORT, ph[CN_PORT]);
            fw = pr.x - S(8) - fx;
        }
        Rect fr = {fx, fy, fw, fh};
        s->cn_rf[k] = fr;
        if (k == CN_PASS) { // masked: one dot per character
            bool foc = s->cn_focus == CN_PASS;
            draw_rrect(fr.x, fr.y, fr.w, fr.h, S(6), C(foc ? COL_FIELD_HOVER : COL_FIELD));
            if (foc) draw_rrect_outline(fr.x, fr.y, fr.w, fr.h, S(6), MAX(1.f, S(1.2f)), C(COL_ACCENT));
            te_draw_masked(&s->cn[CN_PASS], f, fr, foc);
            if (!s->cn[CN_PASS].buf[0] && !foc) draw_text(f, fr.x + S(10), text_y(f, fr.y, fr.h), "asked when needed", 17, C(COL_TEXT_FAINT));
        } else sheet_field(fr, &s->cn[k], s->cn_focus == k, ph[k]);
        row++;
    }
    y += nvis * rh + roundf(S(10));
    // address preview / availability, remember, buttons
    NetAddr a;
    cn_addr(&a);
    char uri[1024], line[1100];
    bool ok = net_proto_available(s->cn_proto);
    bool preview = (ok && a.host[0]); // the line shows the URI we will connect to
    if (!ok) snprintf(line, sizeof line, "Not available: GVfs's %s backend (gvfsd-%s) isn't installed", g_net_protos[s->cn_proto].label,
                      g_net_protos[s->cn_proto].backend);
    else if (preview) { net_uri(&a, uri, sizeof uri); snprintf(line, sizeof line, "%s", uri); }
    else snprintf(line, sizeof line, "Enter a server name or address for preview");
    Font *fm = A.mono_path ? &A.font_mono : fs;
    u32 pc = !ok ? COL_DANGER : preview ? COL_TEXT_DIM : COL_WARN;
    draw_text_fit(ok && preview ? fm : fs, x + S(2), y, cw, line, (int)strlen(line), C(pc), 0);
    y += roundf(fs->line_h + S(10));
    s->cn_rremember = (Rect){0, 0, 0, 0};
    if (s->cn_edit < 0) {
        s->cn_rremember = (Rect){x, y, roundf(S(340)), roundf(S(22))};
        sheet_check(s->cn_rremember, "Remember this server", s->cn_remember || s->cn_remember_pw);
    }
    s->cn_rremember_pw = (Rect){0, 0, 0, 0};
    if (cn_field_visible(CN_PASS)) { // passwords are only kept when asked to, and then in the system keyring
        if (s->cn_edit < 0) y += roundf(S(28));
        s->cn_rremember_pw = (Rect){x, y, cw, roundf(S(22))};
        sheet_check(s->cn_rremember_pw, secret_available() ? "Remember password in the system keyring" : "Remember password (no system keyring found)",
                    s->cn_remember_pw && secret_available());
    }
    draw_clip_pop(cs);
    f32 content = y + roundf(S(22)) - (s->cn_body.y - s->cn_scroll);
    s->cn_content = content;
    s->cn_max_scroll = MAX(0.f, content - s->cn_body.h);
    if (s->cn_max_scroll > 0) {
        sheet_fade_edges(s->cn_body, s->cn_scroll, s->cn_max_scroll, pad);
        f32 tw = roundf(S(4)), th = MAX(S(24), s->cn_body.h * s->cn_body.h / content);
        bool sh;
        f32 ty = sheet_scrollbar(&s->cn_scroll, s->cn_max_scroll, (Rect){s->cn_body.x + s->cn_body.w - S(12), s->cn_body.y, S(12), s->cn_body.h},
                                 s->cn_body.y, s->cn_body.h, th, &sh);
        draw_rrect(s->cn_body.x + s->cn_body.w - S(4) - tw * 0.5f, ty, tw, th, tw * 0.5f, C(sh ? COL_SCROLL_HOVER : COL_SCROLL));
    }
    f32 bw = roundf(S(110));
    s->cn_rconnect = (Rect){r.x + w - pad - bw, r.y + h - pad - bh, bw, bh};
    s->cn_rsave = (Rect){0, 0, 0, 0};
    f32 lx = s->cn_rconnect.x;
    if (s->cn_edit >= 0) { // edit: Save (no connection) next to Connect
        s->cn_rsave = (Rect){lx - S(8) - roundf(S(96)), s->cn_rconnect.y, roundf(S(96)), bh};
        sheet_button(s->cn_rsave, "Save", false, a.host[0] != 0);
        lx = s->cn_rsave.x;
    }
    s->rcancel = (Rect){lx - S(8) - roundf(S(96)), s->cn_rconnect.y, roundf(S(96)), bh};
    sheet_button(s->rcancel, "Cancel", false, true);
    sheet_button(s->cn_rconnect, "Connect", true, ok && a.host[0]);
    if (s->cn_pick) connect_icon_picker_draw();
}

// --- password / passphrase prompt (a server asked while connecting) ---------------------------------------

static void secret_prompt_open(DevJob *j) {
    if (g_sheet.kind == SHEET_SECRET && g_sheet.sec_job) dev_net_answer(g_sheet.sec_job, -1);
    sheet_close();
    Sheet *s = &g_sheet;
    s->kind = SHEET_SECRET;
    s->sec_job = j;
    s->sec_borg = NULL;
    te_set(&s->cn[CN_PASS], "", 0, 0);
    s->cn_focus = CN_PASS;
    s->cn_remember_pw = false;
    A.redraw = true;
}

// A Borg repository wants its passphrase (o comes back through borg_prompt_answer).
static void borg_prompt_open(BorgOpen *o) {
    sheet_close();
    Sheet *s = &g_sheet;
    s->kind = SHEET_SECRET;
    s->sec_job = NULL;
    s->sec_borg = o;
    te_set(&s->cn[CN_PASS], "", 0, 0);
    s->cn_focus = CN_PASS;
    s->cn_remember_pw = false;
    A.redraw = true;
}

static void secret_prompt_answer(bool ok) {
    Sheet *s = &g_sheet;
    if (s->sec_borg) {
        BorgOpen *o = s->sec_borg;
        s->sec_borg = NULL;
        borg_prompt_answer(o, ok ? s->cn[CN_PASS].buf : NULL, s->cn_remember_pw && secret_available());
        sheet_close();
        return;
    }
    DevJob *j = s->sec_job;
    s->sec_job = NULL;
    if (j) {
        if (ok) {
            pthread_mutex_lock(&j->qmtx);
            snprintf(j->password, sizeof j->password, "%s", s->cn[CN_PASS].buf);
            j->store_secret = s->cn_remember_pw && secret_available();
            pthread_mutex_unlock(&j->qmtx);
        }
        dev_net_answer(j, ok ? 0 : -1);
    }
    sheet_close();
}

static void secret_prompt_draw(void) {
    Sheet *s = &g_sheet;
    DevJob *j = s->sec_job;
    BorgOpen *bo = s->sec_borg;
    if (!j && !bo) { sheet_close(); return; }
    Font *f = &A.font, *fs = &A.font_small;
    bool phrase = bo || str_has_ci(j->question, "passphrase"), retry = bo ? bo->retry : j->qretry;
    f32 w = roundf(MIN(S(460), A.W - S(40))), pad = roundf(S(22)), fh = roundf(S(32)), bh = roundf(S(32));
    int st[6], ln[6];
    char msg[1100];
    NetAddr a;
    char host[300] = "";
    if (bo) tilde_path(bo->dir, host, sizeof host);
    else if (net_parse(j->target, &a)) snprintf(host, sizeof host, "%s%s%s", a.user, a.user[0] ? "@" : "", a.host);
    // gio's text, tidied: "Authentication Required." repeats the title; the trailing ':' was its prompt
    const char *q = bo ? "This Borg backup repository is encrypted. Enter its passphrase." : j->question;
    while (*q == ' ') q++;
    if (!strncasecmp(q, "Authentication Required", 23)) { q += 23; while (*q == '.' || *q == ' ') q++; }
    snprintf(msg, sizeof msg, "%s", q[0] ? q : (phrase ? "Enter the passphrase of your key." : "Enter your password."));
    for (size_t l = strlen(msg); l && (msg[l - 1] == ':' || msg[l - 1] == ' '); ) msg[--l] = 0;
    if (msg[0] && !strchr(".!?", msg[strlen(msg) - 1]) && strlen(msg) + 1 < sizeof msg) strcat(msg, ".");
    int nl = wrap_text(fs, msg, w - pad * 2, st, ln, 6);
    f32 lh = roundf(fs->line_h * 1.3f);
    f32 srv = roundf(S(36)); // server row
    f32 h = pad + roundf(S(30)) + srv + nl * lh + (retry ? lh : 0) + roundf(S(14)) + fh + roundf(S(14)) + (secret_available() ? roundf(S(30)) : 0) + roundf(S(14)) + bh + pad;
    Rect r = {roundf((A.W - w) * 0.5f), roundf((A.H - h) * 0.42f), w, h};
    s->r = r;
    draw_rect(0, 0, (f32)A.W, (f32)A.H, CA(0x000000, 0.45f));
    draw_rrect(r.x, r.y, r.w, r.h, S(12), C(COL_POPUP));
    draw_rrect_outline(r.x, r.y, r.w, r.h, S(12), 1, C(COL_POPUP_BORDER));
    f32 x = r.x + pad, y = r.y + pad;
    const char *title = phrase ? "Passphrase required" : "Password required";
    draw_text(&A.font_brand, x, y - S(1), title, (int)strlen(title), C(COL_TEXT_STRONG));
    y += roundf(S(30));
    { // which server: a globe + user@host in a small card (Borg: a history mark + the repository's folder)
        Rect sc = {x, y, w - pad * 2, srv - S(8)};
        draw_rrect(sc.x, sc.y, sc.w, sc.h, S(7), C(props_well()));
        f32 gs = roundf(S(16));
        const char *sicon = ""; // a saved server: its icon
        for (int i = 0; j && i < A.nservers; i++) if (!strcmp(A.servers[i].uri, dev_net_saved(j))) sicon = A.servers[i].icon;
        if (bo) draw_ui_icon(UI_ROTATE_CCW_CLOCK, sc.x + S(9), sc.y + (sc.h - gs) * 0.5f, gs, C(COL_TEXT_DIM));
        else draw_net_icon(sc.x + S(9), sc.y + (sc.h - gs) * 0.5f, gs, sicon, 1.f);
        draw_text_fit(fs, sc.x + S(10) + gs + S(8), text_y(fs, sc.y, sc.h), sc.w - gs - S(30), host, (int)strlen(host), C(COL_TEXT), 0);
        y += srv;
    }
    for (int i = 0; i < nl; i++, y += lh) draw_text(fs, x, y, msg + st[i], ln[i], C(COL_TEXT2));
    if (retry) {
        const char *e = phrase ? "That passphrase wasn't accepted. Try again." : "That password wasn't accepted. Try again.";
        draw_text(fs, x, y, e, (int)strlen(e), C(COL_DANGER));
        y += lh;
    }
    y += roundf(S(14));
    Rect fr = {x, y, w - pad * 2, fh};
    s->cn_rf[CN_PASS] = fr;
    draw_rrect(fr.x, fr.y, fr.w, fr.h, S(6), C(COL_FIELD_HOVER));
    draw_rrect_outline(fr.x, fr.y, fr.w, fr.h, S(6), MAX(1.f, S(1.2f)), C(COL_ACCENT));
    te_draw_masked(&s->cn[CN_PASS], &A.font, fr, true);
    y += fh + roundf(S(14));
    s->cn_rremember_pw = (Rect){0, 0, 0, 0};
    if (secret_available()) {
        s->cn_rremember_pw = (Rect){x, y, w - pad * 2, roundf(S(22))};
        sheet_check(s->cn_rremember_pw, phrase ? "Remember passphrase in the system keyring" : "Remember password in the system keyring", s->cn_remember_pw);
    }
    (void)f;
    s->cn_rconnect = (Rect){r.x + w - pad - roundf(S(110)), r.y + h - pad - bh, roundf(S(110)), bh};
    s->rcancel = (Rect){s->cn_rconnect.x - S(8) - roundf(S(96)), s->cn_rconnect.y, roundf(S(96)), bh};
    sheet_button(s->rcancel, "Cancel", false, true);
    sheet_button(s->cn_rconnect, bo ? "Open" : "Connect", true, true);
}

// Scrolls the body so field k (its rect from the last frame) is inside it.
static void connect_reveal(int k) {
    Sheet *s = &g_sheet;
    Rect f = s->cn_rf[k];
    if (f.w <= 0) return;
    f32 top = s->cn_body.y + S(8), bottom = s->cn_body.y + s->cn_body.h - S(8);
    if (f.y < top) s->cn_scroll -= top - f.y;
    else if (f.y + f.h > bottom) s->cn_scroll += f.y + f.h - bottom;
    s->cn_scroll = CLAMP(s->cn_scroll, 0.f, s->cn_max_scroll);
}

static void connect_focus_step(int dir) {
    Sheet *s = &g_sheet;
    static const int order[CN_ALL] = {CN_NAME, CN_HOST, CN_PORT, CN_PATH, CN_USER, CN_PASS, CN_DOMAIN};
    int i = 0;
    for (int k = 0; k < CN_ALL; k++) if (order[k] == s->cn_focus) i = k;
    for (int step = 0; step < CN_ALL; step++) {
        i = (i + dir + CN_ALL) % CN_ALL;
        if (cn_field_visible(order[i])) { s->cn_focus = order[i]; connect_reveal(order[i]); return; }
    }
}

// --- a saved Borg backup: its name and icon in the sidebar, kept mounted (Borg 2) ----------------------------

static void borg_edit_open(int i) {
    if (i < 0 || i >= A.nborgs) return;
    sheet_close();
    Sheet *s = &g_sheet;
    s->kind = SHEET_BORG;
    s->borg_edit = i;
    te_set(&s->cn[CN_NAME], A.borgs[i].name, (int)strlen(A.borgs[i].name), (int)strlen(A.borgs[i].name));
    snprintf(s->cn_icon, sizeof s->cn_icon, "%s", A.borgs[i].icon);
    s->cn_pick = false;
    s->cn_remember = A.borgs[i].keep;
    s->cn_focus = CN_NAME;
    A.redraw = true;
}

static void borg_edit_save(void) {
    Sheet *s = &g_sheet;
    borg_saved_update(s->borg_edit, s->cn[CN_NAME].buf, s->cn_icon, s->cn_remember);
    sheet_close();
}

static void borg_edit_draw(void) {
    Sheet *s = &g_sheet;
    int i = s->borg_edit;
    if (i < 0 || i >= A.nborgs) { sheet_close(); return; }
    Font *fs = &A.font_small;
    bool v2 = A.borgs[i].kind == BORG_V2;
    f32 pad = roundf(S(20)), rh = roundf(S(44)), gap = roundf(S(16)), hh = roundf(fs->line_h + S(6)), bh = roundf(S(32));
    f32 lh = roundf(fs->line_h * 1.3f);
    f32 w = roundf(MIN(S(520), A.W - S(40)));
    f32 h = pad + roundf(S(62)) + hh + rh * 2 + gap + hh + rh + lh * 2 + gap + bh + pad;
    Rect r = {roundf((A.W - w) * 0.5f), roundf((A.H - h) * 0.42f), w, h};
    s->r = r;
    char where[PATH_MAX];
    tilde_path(A.borgs[i].repo, where, sizeof where);
    sheet_frame(r, "Edit backup", where);
    f32 x = r.x + pad, cw = w - pad * 2, y = r.y + pad + roundf(S(62)), lw0 = roundf(S(110)), fh0 = roundf(S(30));
    y = props_heading(x, y, "In the sidebar");
    props_card(x, y, cw, 2, rh, 0);
    draw_text(fs, x + S(14), text_y(fs, y, rh), "Display name", 12, C(COL_TEXT_DIM));
    Rect nr = {x + lw0, roundf(y + (rh - fh0) * 0.5f), cw - lw0 - S(10), fh0};
    s->cn_rf[CN_NAME] = nr;
    sheet_field(nr, &s->cn[CN_NAME], !s->cn_pick, path_basename(A.borgs[i].repo));
    sheet_icon_row(x, y + rh, cw, rh, lw0);
    y += rh * 2 + gap;
    y = props_heading(x, y, v2 ? "Borg 2 repository" : "Borg repository");
    props_card(x, y, cw, 1, rh, 0);
    s->cn_rremember = (Rect){x + S(14), roundf(y + (rh - S(22)) * 0.5f), cw - S(28), roundf(S(22))};
    if (v2) sheet_check(s->cn_rremember, "Keep mounted while the app runs", s->cn_remember);
    else {
        s->cn_rremember = (Rect){0, 0, 0, 0};
        const char *t = "Opened when you click it, closed when unused";
        draw_text(fs, x + S(14), text_y(fs, y, rh), t, (int)strlen(t), C(COL_TEXT_DIM));
    }
    y += rh + S(4);
    const char *note = v2 ? "Mounted in the background (its passphrase from the system keyring); new backups still work while it is."
                          : "Borg 1 locks a repository while it's mounted, so backups to it would fail: it isn't kept mounted.";
    int st[3], ln[3];
    int nl = wrap_text(fs, note, cw, st, ln, 2);
    for (int k = 0; k < nl; k++) draw_text(fs, x, y + k * lh, note + st[k], ln[k], C(COL_TEXT_FAINT));
    s->cn_rconnect = (Rect){r.x + w - pad - roundf(S(100)), r.y + h - pad - bh, roundf(S(100)), bh};
    s->rcancel = (Rect){s->cn_rconnect.x - S(8) - roundf(S(96)), s->cn_rconnect.y, roundf(S(96)), bh};
    sheet_button(s->rcancel, "Cancel", false, true);
    sheet_button(s->cn_rconnect, "Save", true, true);
    if (s->cn_pick) connect_icon_picker_draw();
}

// --- Compress: the archive's name, its format and level (Compress to > Custom...) -------------------------------

static const int g_cz_lvls[3] = {ARC_LVL_FAST, ARC_LVL_NORMAL, ARC_LVL_BEST}; // the level chips, left to right

// The level the sheet will compress at: a chip's for the format, or one's own number (kept within the format's range).
static int compress_number(void) {
    Sheet *s = &g_sheet;
    if (s->cz_lvl != ARC_LVL_CUSTOM) return g_arc_fmts[s->cz_fmt].level[s->cz_lvl];
    return CLAMP(s->cz_num, g_arc_fmts[s->cz_fmt].lo, g_arc_fmts[s->cz_fmt].hi);
}

// The stepper: one level up or down; landing on a chip's level picks that chip.
static void compress_step(int d) {
    Sheet *s = &g_sheet;
    int n = CLAMP(compress_number() + d, g_arc_fmts[s->cz_fmt].lo, g_arc_fmts[s->cz_fmt].hi);
    s->cz_lvl = ARC_LVL_CUSTOM, s->cz_num = n;
    for (int l = 0; l < ARC_NLVL; l++)
        if (g_arc_fmts[s->cz_fmt].level[l] == n) s->cz_lvl = l;
}

static void compress_sheet_open(Pane *p, char **paths, int n) {
    sheet_close();
    Sheet *s = &g_sheet;
    s->kind = SHEET_COMPRESS;
    s->paths = paths, s->npaths = n;
    snprintf(s->cz_dir, sizeof s->cz_dir, "%s", p->path);
    char base[NAME_MAX + 1];
    compress_default_name(p, paths, n, base, sizeof base);
    int l = (int)strlen(base);
    te_set(&s->cn[CN_NAME], base, l, l);
    s->cz_fmt = A.compress_fmt > ARC_FMT_AUTO && A.compress_fmt < ARC_NFMT ? A.compress_fmt : ARC_ZIP;
    s->cz_lvl = A.compress_level >= 0 && A.compress_level <= ARC_LVL_CUSTOM ? A.compress_level : ARC_LVL_NORMAL;
    s->cz_num = A.compress_num;
    s->cz_focus = 0, s->cz_kb = false;
    A.redraw = true;
}

// The typed name without the chosen format's extension (typed out of habit): false when it can't be a file name.
static bool compress_name(char *out, size_t cap) {
    Sheet *s = &g_sheet;
    snprintf(out, cap, "%s", s->cn[CN_NAME].buf);
    size_t n = strlen(out), l = strlen(g_arc_fmts[s->cz_fmt].ext);
    if (n > l && !strcasecmp(out + n - l, g_arc_fmts[s->cz_fmt].ext)) out[n - l] = 0;
    return out[0] && !strchr(out, '/') && strcmp(out, ".") && strcmp(out, "..");
}

static void compress_go(void) {
    Sheet *s = &g_sheet;
    char base[NAME_MAX + 1];
    if (!compress_name(base, sizeof base)) return;
    A.compress_fmt = s->cz_fmt, A.compress_level = s->cz_lvl;
    if (s->cz_lvl == ARC_LVL_CUSTOM) A.compress_num = compress_number();
    A.settings_dirty = true;
    compress_start(s->cz_dir, s->paths, s->npaths, base, s->cz_fmt, compress_number());
    sheet_close();
}

// Keys: Tab / Up / Down move between name, format and level (the row then shows an outline), Left / Right pick,
// +/- step the level.
static void compress_key(SDL_Keycode k, SDL_Keymod mod) {
    Sheet *s = &g_sheet;
    if (k == SDLK_RETURN || k == SDLK_KP_ENTER) { compress_go(); return; }
    if (k == SDLK_TAB) { s->cz_focus = (s->cz_focus + (mod & SDL_KMOD_SHIFT ? 2 : 1)) % 3, s->cz_kb = true; return; }
    if (s->cz_focus == 0) {
        if (k == SDLK_DOWN) s->cz_focus = 1, s->cz_kb = true;
        else te_key(&s->cn[CN_NAME], k, mod);
        return;
    }
    s->cz_kb = true;
    if (k == SDLK_UP) { s->cz_focus--; return; }
    if (k == SDLK_DOWN) { s->cz_focus = MIN(s->cz_focus + 1, 2); return; }
    if (s->cz_focus == 2 && (k == SDLK_MINUS || k == SDLK_KP_MINUS)) { compress_step(-1); return; }
    if (s->cz_focus == 2 && (k == SDLK_PLUS || k == SDLK_EQUALS || k == SDLK_KP_PLUS)) { compress_step(1); return; }
    int d = k == SDLK_LEFT ? -1 : k == SDLK_RIGHT ? 1 : 0;
    if (!d) return;
    if (s->cz_focus == 1) s->cz_fmt = CLAMP(s->cz_fmt + d, ARC_ZIP, ARC_NFMT - 1);
    else {
        int i = 1; // (a number of one's own: from Normal)
        for (int c = 0; c < 3; c++) if (g_cz_lvls[c] == s->cz_lvl) i = c;
        s->cz_lvl = g_cz_lvls[CLAMP(i + d, 0, 2)];
    }
}

static void compress_click(f32 x, f32 y) {
    Sheet *s = &g_sheet;
    s->cz_kb = false; // (the outline is for the keyboard)
    for (int f = ARC_ZIP; f < ARC_NFMT; f++)
        if (in_rect(s->cz_rfmt[f], x, y)) { s->cz_fmt = f, s->cz_focus = 1; return; }
    for (int i = 0; i < 3; i++)
        if (in_rect(s->cz_rlvl[i], x, y)) { s->cz_lvl = g_cz_lvls[i], s->cz_focus = 2; return; }
    if (in_rect(s->cz_rminus, x, y)) { compress_step(-1); s->cz_focus = 2; return; }
    if (in_rect(s->cz_rplus, x, y)) { compress_step(1); s->cz_focus = 2; return; }
    if (in_rect(s->cn_rconnect, x, y)) { compress_go(); return; }
    if (in_rect(s->rcancel, x, y)) sheet_close();
}

// A row of chips filling w, one of them chosen (on < 0: none); outlined while it has the keyboard.
static void compress_chips(f32 x, f32 y, f32 w, f32 h, const char *const *labels, int n, int on, bool focused, Rect *out) {
    Font *fs = &A.font_small;
    f32 gap = roundf(S(6)), cw = roundf((w - gap * (n - 1)) / n);
    if (focused) draw_rrect_outline(x - S(3), y - S(3), w + S(6), h + S(6), S(9), MAX(1.f, S(1.2f)), C(COL_ACCENT));
    for (int i = 0; i < n; i++) {
        Rect cr = {x + i * (cw + gap), y, i == n - 1 ? x + w - (x + i * (cw + gap)) : cw, h};
        out[i] = cr;
        bool hv = hand_if(A.mouse_in && in_rect(cr, A.mx, A.my));
        draw_rrect(cr.x, cr.y, cr.w, cr.h, S(7), C(i == on ? COL_ACCENT : hv ? COL_CONTROL_HOVER : COL_CONTROL));
        f32 tw = text_width(fs, labels[i], (int)strlen(labels[i]));
        draw_text(fs, cr.x + (cr.w - tw) * 0.5f, text_y(fs, cr.y, cr.h), labels[i], (int)strlen(labels[i]),
                  C(i == on ? COL_ON_ACCENT : COL_TEXT));
    }
}

static void compress_draw(void) {
    Sheet *s = &g_sheet;
    Font *fs = &A.font_small;
    f32 pad = roundf(S(20)), rh = roundf(S(44)), gap = roundf(S(16)), hh = roundf(fs->line_h + S(6)), bh = roundf(S(32));
    f32 chh = roundf(S(30)), lh = roundf(fs->line_h * 1.3f);
    f32 w = roundf(MIN(S(520), A.W - S(40)));
    f32 h = pad + roundf(S(62)) + hh + rh + gap + (hh + chh + S(6) + lh + gap) * 2 + S(4) + bh + pad;
    Rect r = {roundf((A.W - w) * 0.5f), roundf((A.H - h) * 0.42f), w, h};
    s->r = r;
    char sub[PATH_MAX + 64], where[PATH_MAX];
    tilde_path(s->cz_dir, where, sizeof where);
    if (s->npaths == 1) snprintf(sub, sizeof sub, "%s", path_basename(s->paths[0]));
    else snprintf(sub, sizeof sub, "%d items in %s", s->npaths, where);
    sheet_frame(r, "Compress", sub);
    f32 x = r.x + pad, cw = w - pad * 2, y = r.y + pad + roundf(S(62)), lw0 = roundf(S(110)), fh0 = roundf(S(30));
    // name, the format's extension after it
    y = props_heading(x, y, "Archive");
    props_card(x, y, cw, 1, rh, 0);
    draw_text(fs, x + S(14), text_y(fs, y, rh), "Name", 4, C(COL_TEXT_DIM));
    const char *ext = g_arc_fmts[s->cz_fmt].ext;
    f32 ew = text_width(&A.font, ext, (int)strlen(ext));
    Rect nr = {x + lw0, roundf(y + (rh - fh0) * 0.5f), cw - lw0 - S(10) - ew - S(8), fh0};
    s->cn_rf[CN_NAME] = nr;
    sheet_field(nr, &s->cn[CN_NAME], s->cz_focus == 0, "Name of the archive");
    draw_text(&A.font, nr.x + nr.w + S(6), text_y(&A.font, nr.y, nr.h), ext, (int)strlen(ext), C(COL_TEXT_DIM));
    y += rh + gap;
    // format, a line about it
    y = props_heading(x, y, "Format");
    const char *fl[ARC_NFMT - 1];
    for (int f = ARC_ZIP; f < ARC_NFMT; f++) fl[f - ARC_ZIP] = g_arc_fmts[f].label;
    compress_chips(x, y, cw, chh, fl, ARC_NFMT - 1, s->cz_fmt - ARC_ZIP, s->cz_kb && s->cz_focus == 1, s->cz_rfmt + ARC_ZIP);
    y += chh + S(6);
    const char *hint = g_arc_fmts[s->cz_fmt].hint;
    draw_text_fit(fs, x, y + (lh - fs->line_h) * 0.5f, cw, hint, (int)strlen(hint), C(COL_TEXT_FAINT), 0);
    y += lh + gap;
    // level: the named ones, and the number itself (- n +)
    y = props_heading(x, y, "Compression");
    const char *ll[3];
    int on = -1, num = compress_number(), lo = g_arc_fmts[s->cz_fmt].lo, hi = g_arc_fmts[s->cz_fmt].hi;
    for (int i = 0; i < 3; i++) {
        ll[i] = g_arc_lvl_names[g_cz_lvls[i]];
        if (g_cz_lvls[i] == s->cz_lvl) on = i;
    }
    f32 sb = chh, nw = roundf(S(36)), stw = sb * 2 + nw, sgap = roundf(S(12));
    bool kf = s->cz_kb && s->cz_focus == 2;
    compress_chips(x, y, cw - stw - sgap, chh, ll, 3, on, kf, s->cz_rlvl);
    f32 sx = x + cw - stw;
    if (kf) draw_rrect_outline(sx - S(3), y - S(3), stw + S(6), chh + S(6), S(9), MAX(1.f, S(1.2f)), C(COL_ACCENT));
    s->cz_rminus = (Rect){sx, y, sb, sb};
    s->cz_rplus = (Rect){sx + sb + nw, y, sb, sb};
    sheet_button(s->cz_rminus, "\xE2\x88\x92", false, num > lo);
    sheet_button(s->cz_rplus, "+", false, num < hi);
    char nb[8];
    snprintf(nb, sizeof nb, "%d", num);
    f32 tw = text_width(&A.font, nb, (int)strlen(nb));
    draw_text(&A.font, sx + sb + (nw - tw) * 0.5f, text_y(&A.font, y, chh), nb, (int)strlen(nb),
              C(s->cz_lvl == ARC_LVL_CUSTOM ? COL_ACCENT : COL_TEXT));
    y += chh + S(6);
    char lv[96];
    snprintf(lv, sizeof lv, "Level %d of %d\xE2\x80\x93%d: higher is smaller and slower", num, lo, hi);
    draw_text_fit(fs, x, y + (lh - fs->line_h) * 0.5f, cw, lv, (int)strlen(lv), C(COL_TEXT_FAINT), 0);
    char base[NAME_MAX + 1];
    bool ok = compress_name(base, sizeof base);
    s->cn_rconnect = (Rect){r.x + w - pad - roundf(S(110)), r.y + h - pad - bh, roundf(S(110)), bh};
    s->rcancel = (Rect){s->cn_rconnect.x - S(8) - roundf(S(96)), s->cn_rconnect.y, roundf(S(96)), bh};
    sheet_button(s->rcancel, "Cancel", false, true);
    sheet_button(s->cn_rconnect, "Compress", true, ok);
}

// --- Compare folders: the two folders, typed or picked from suggestions (subfolders of a typed path, else the index) ---

#define CP_NSUG 8
typedef struct {
    u32 gen;
    char q[PATH_MAX];
    int n;
    char *out[CP_NSUG];
} CmpSugJob;

static u32 g_cp_gen;

// A typed folder as a full path: ~ is home, anything else not starting with / is under base.
static void compare_resolve(const char *in, const char *base, char *out, size_t cap) {
    while (*in == ' ') in++;
    const char *home = getenv("HOME");
    if (in[0] == '~' && (in[1] == '/' || !in[1])) snprintf(out, cap, "%s%s", home ? home : "", in + 1);
    else if (in[0] == '/') snprintf(out, cap, "%s", in);
    else path_join(out, cap, base, in);
    size_t n = strlen(out);
    while (n > 1 && out[n - 1] == ' ') out[--n] = 0;
    path_normalize(out);
}

static int cp_natcmp(const void *a, const void *b) { return natcmp(*(char *const *)a, *(char *const *)b); }

// (worker) A path being typed (/ or ~): the folders in its last folder whose names start with what follows the
// last slash. Anything else: the folders of the index that match it best (as in Ctrl+P).
static void cmp_sug_done(void *arg);
static void cmp_sug_work(void *arg) {
    CmpSugJob *j = arg;
    if (j->q[0] == '/' || j->q[0] == '~') {
        char full[PATH_MAX];
        compare_resolve(j->q, "/", full, sizeof full);
        const char *ls = strrchr(j->q, '/');
        const char *part = ls ? ls + 1 : (j->q[1] ? j->q + 1 : ""); // "~": the home folder's
        char dir[PATH_MAX];
        snprintf(dir, sizeof dir, "%s", full);
        if (part[0] && strcmp(part, ".") && strcmp(part, "..")) { char *e = strrchr(dir, '/'); if (e) e[e == dir] = 0; }
        else if (!strcmp(part, ".") || !strcmp(part, "..")) part = "";
        size_t pl = strlen(part);
        DIR *d = opendir(dir);
        char *names[512];
        int nn = 0;
        struct dirent *de;
        while (d && (de = readdir(d)) && nn < 512) {
            const char *nm = de->d_name;
            if (!strcmp(nm, ".") || !strcmp(nm, "..") || (nm[0] == '.' && part[0] != '.') || strncasecmp(nm, part, pl)) continue;
            bool isdir = de->d_type == DT_DIR;
            if (de->d_type == DT_LNK || de->d_type == DT_UNKNOWN) {
                char p[PATH_MAX];
                struct stat st;
                path_join(p, sizeof p, dir, nm);
                isdir = stat(p, &st) == 0 && S_ISDIR(st.st_mode);
            }
            if (isdir) names[nn++] = strdup(nm);
        }
        if (d) closedir(d);
        qsort(names, (size_t)nn, sizeof *names, cp_natcmp);
        for (int i = 0; i < nn; i++) {
            if (j->n < CP_NSUG) {
                char p[PATH_MAX];
                path_join(p, sizeof p, dir, names[i]);
                j->out[j->n++] = strdup(p);
            }
            free(names[i]);
        }
    } else if (j->q[0]) {
        int qn = (int)strlen(j->q), score[CP_NSUG];
        DirIndex *d = index_acquire();
        for (u32 i = 0; d && i < d->n; i++) {
            if (index_is_file(d, i)) continue;
            const char *path = d->buf + d->offs[i];
            int sc = fuzzy_path(path, j->q, qn, NULL, NULL);
            if (sc < 0) continue;
            sc -= (int)strlen(path) / 8; // the shorter (nearer the top) of two alike
            int k = j->n;
            if (k == CP_NSUG && sc <= score[k - 1]) continue;
            if (k == CP_NSUG) free(j->out[--k]);
            for (; k > 0 && score[k - 1] < sc; k--) score[k] = score[k - 1], j->out[k] = j->out[k - 1];
            score[k] = sc, j->out[k] = strdup(path);
            j->n = MIN(j->n + 1, CP_NSUG);
        }
        index_release(d);
    }
    main_post(cmp_sug_done, j);
}

static void cmp_sug_clear(void) {
    Sheet *s = &g_sheet;
    for (int i = 0; i < s->cp_nsug; i++) free(s->cp_sug[i]);
    s->cp_nsug = 0, s->cp_hover = -1;
    s->cp_gen = ++g_cp_gen; // (one still on its way is dropped)
}

static void cmp_sug_done(void *arg) {
    CmpSugJob *j = arg;
    Sheet *s = &g_sheet;
    if (s->kind == SHEET_COMPARE && j->gen == s->cp_gen) {
        for (int i = 0; i < s->cp_nsug; i++) free(s->cp_sug[i]);
        memcpy(s->cp_sug, j->out, sizeof j->out);
        s->cp_nsug = j->n, s->cp_hover = -1;
        A.redraw = true;
    } else for (int i = 0; i < j->n; i++) free(j->out[i]);
    free(j);
}

// The focused field changed: ask for suggestions for it.
static void cmp_sug_query(void) {
    Sheet *s = &g_sheet;
    cmp_sug_clear();
    s->cp_err[0] = 0;
    const char *q = s->cp[s->cp_focus].buf;
    while (*q == ' ') q++;
    if (!q[0]) return;
    CmpSugJob *j = xcalloc(1, sizeof *j);
    j->gen = s->cp_gen;
    snprintf(j->q, sizeof j->q, "%s", q);
    pool_submit(cmp_sug_work, j);
    DirIndex *d = index_acquire(); // (built on first use, like Ctrl+P's)
    if (!d && !(q[0] == '/' || q[0] == '~')) index_rebuild_default();
    index_release(d);
}

// Left: the folder shown; right: the other panel's, if there is one, else empty to type.
static void compare_sheet_open(Pane *p) {
    if (!p) return;
    sheet_close();
    Sheet *s = &g_sheet;
    s->kind = SHEET_COMPARE;
    s->pane = p;
    char t[PATH_MAX];
    tilde_path(p->path, t, sizeof t);
    te_set(&s->cp[0], t, (int)strlen(t), (int)strlen(t));
    Tab *t0 = tab_of(p);
    Panel *ord[MAX_PANELS];
    int n = panels_ordered(A.root, ord, 0);
    for (int i = 0; i < n && !s->cp[1].buf[0]; i++)
        if (t0 && ord[i] != t0->panel && ord[i]->cur && !ord[i]->cur->term) {
            tilde_path(ord[i]->cur->pane[0].path, t, sizeof t);
            te_set(&s->cp[1], t, 0, (int)strlen(t)); // selected: typing replaces it
        }
    s->cp_focus = 1;
    s->cp_hover = -1;
    s->cp_gen = ++g_cp_gen;
    A.redraw = true;
}

// A suggestion into the field, with a slash: its subfolders come up next.
static void compare_accept(int i) {
    Sheet *s = &g_sheet;
    if (i < 0 || i >= s->cp_nsug) return;
    char t[PATH_MAX];
    tilde_path(s->cp_sug[i], t, sizeof t);
    size_t l = strlen(t);
    if (l + 1 < sizeof t && t[l - 1] != '/') t[l++] = '/', t[l] = 0;
    te_set(&s->cp[s->cp_focus], t, (int)l, (int)l);
    cmp_sug_query();
}

static void compare_go(void) {
    Sheet *s = &g_sheet;
    Pane *p = s->pane && pane_exists(s->pane) ? s->pane : active_pane();
    Tab *cur = p ? tab_of(p) : NULL, *other = NULL;
    if (!cur || !cur->panel) return;
    Panel *pn = cur->panel;
    char path[2][PATH_MAX];
    cmp_sug_clear();
    for (int k = 0; k < 2; k++) {
        if (!s->cp[k].buf[0]) { snprintf(s->cp_err, sizeof s->cp_err, "Type or pick the %s folder", k ? "right" : "left"); s->cp_focus = k; return; }
        compare_resolve(s->cp[k].buf, p->path, path[k], sizeof path[k]);
        struct stat st;
        if (stat(path[k], &st) != 0 || !S_ISDIR(st.st_mode)) { snprintf(s->cp_err, sizeof s->cp_err, "The %s one isn't a folder", k ? "right" : "left"); s->cp_focus = k; return; }
    }
    if (!strcmp(path[0], path[1])) { snprintf(s->cp_err, sizeof s->cp_err, "Both are the same folder"); return; }
    sheet_close();
    if (strcmp(cur->pane[0].path, path[0])) pane_navigate(&cur->pane[0], path[0], true);
    Panel *ord[MAX_PANELS], *np = NULL;
    int n = panels_ordered(A.root, ord, 0), i = 0;
    while (i < n && ord[i] != pn) i++;
    if (n >= 2 && i < n) np = ord[i + 1 < n ? i + 1 : i - 1]; // two panels: the right side goes into the other one
    if (np && np->cur && !np->cur->term) {
        if (strcmp(np->cur->pane[0].path, path[1])) pane_navigate(&np->cur->pane[0], path[1], true);
    } else {
        for (int k = 0; k < A.ntabs; k++) // a tab of this panel already there moves into the split
            if (A.tabs[k] != cur && A.tabs[k]->panel == pn && !A.tabs[k]->term && !strcmp(A.tabs[k]->pane[0].path, path[1])) other = A.tabs[k];
        np = panel_split(pn, ZONE_RIGHT, other, path[1]);
        if (!np) return;
    }
    cmp_start(cur, np->cur);
}

static void compare_key(SDL_Keycode k, SDL_Keymod mod) {
    Sheet *s = &g_sheet;
    int ns = s->cp_nsug;
    if (k == SDLK_RETURN || k == SDLK_KP_ENTER) {
        if (ns && s->cp_hover >= 0) compare_accept(s->cp_hover);
        else compare_go();
        return;
    }
    if (k == SDLK_TAB) {
        if (ns) compare_accept(s->cp_hover >= 0 ? s->cp_hover : 0); // like a shell's completion
        else s->cp_focus = !s->cp_focus, cmp_sug_clear();
        (void)mod;
        return;
    }
    if (ns && (k == SDLK_DOWN || k == SDLK_UP)) {
        s->cp_hover = k == SDLK_DOWN ? (s->cp_hover + 1) % ns : s->cp_hover <= 0 ? ns - 1 : s->cp_hover - 1;
        return;
    }
    if (k == SDLK_DOWN || k == SDLK_UP) { s->cp_focus = k == SDLK_DOWN, cmp_sug_clear(); return; }
    char before[PATH_MAX];
    snprintf(before, sizeof before, "%s", s->cp[s->cp_focus].buf);
    te_key(&s->cp[s->cp_focus], k, mod);
    if (strcmp(before, s->cp[s->cp_focus].buf)) cmp_sug_query();
}

// A press on the suggestions: theirs, not the field they cover.
static bool sheet_popup_at(f32 x, f32 y) { return g_sheet.kind == SHEET_COMPARE && g_sheet.cp_nsug && in_rect(g_sheet.cp_rlist, x, y); }

static void compare_text(const char *text) {
    Sheet *s = &g_sheet;
    te_insert(&s->cp[s->cp_focus], text);
    cmp_sug_query();
}

static void compare_click(f32 x, f32 y) {
    Sheet *s = &g_sheet;
    for (int i = 0; i < s->cp_nsug; i++)
        if (in_rect(s->cp_rsug[i], x, y)) { compare_accept(i); return; }
    cmp_sug_clear();
    if (in_rect(s->cn_rconnect, x, y)) { compare_go(); return; }
    if (in_rect(s->rcancel, x, y)) sheet_close();
}

static void compare_draw(void) {
    Sheet *s = &g_sheet;
    Font *fs = &A.font_small;
    f32 pad = roundf(S(20)), rh = roundf(S(44)), gap = roundf(S(12)), bh = roundf(S(32)), lh = roundf(fs->line_h * 1.3f);
    f32 w = roundf(MIN(S(560), A.W - S(40)));
    f32 h = pad + roundf(S(62)) + rh * 2 + gap + lh + gap + bh + pad;
    Rect r = {roundf((A.W - w) * 0.5f), roundf((A.H - h) * 0.36f), w, h};
    s->r = r;
    sheet_frame(r, "Compare folders", "What's new, newer or different gets marked on each side; sync from the bar under them");
    f32 x = r.x + pad, cw = w - pad * 2, y = r.y + pad + roundf(S(62)), lw0 = roundf(S(70)), fh0 = roundf(S(30));
    props_card(x, y, cw, 2, rh, 0);
    static const char *const lab[2] = {"Left", "Right"};
    static const char *const ph[2] = {"Folder", "Type a path (/ or ~) or a folder's name"};
    for (int k = 0; k < 2; k++) {
        f32 ry = y + rh * k;
        draw_text(fs, x + S(14), text_y(fs, ry, rh), lab[k], (int)strlen(lab[k]), C(COL_TEXT_DIM));
        s->cp_rf[k] = (Rect){x + lw0, roundf(ry + (rh - fh0) * 0.5f), cw - lw0 - S(10), fh0};
        sheet_field(s->cp_rf[k], &s->cp[k], s->cp_focus == k, ph[k]);
    }
    y += rh * 2 + gap;
    const char *note = s->cp_err[0] ? s->cp_err : "Tab completes a path; a folder that isn't shown opens in a panel beside this one";
    draw_text_fit(fs, x, y + (lh - fs->line_h) * 0.5f, cw, note, (int)strlen(note), C(s->cp_err[0] ? COL_DANGER_TEXT : COL_TEXT_FAINT), 0);
    s->cn_rconnect = (Rect){r.x + w - pad - roundf(S(110)), r.y + h - pad - bh, roundf(S(110)), bh};
    s->rcancel = (Rect){s->cn_rconnect.x - S(8) - roundf(S(96)), s->cn_rconnect.y, roundf(S(96)), bh};
    sheet_button(s->rcancel, "Cancel", false, true);
    sheet_button(s->cn_rconnect, "Compare", true, s->cp[0].buf[0] && s->cp[1].buf[0]);
    // the suggestions: a list under the focused field, over what's below it
    for (int i = 0; i < CP_NSUG; i++) s->cp_rsug[i] = (Rect){0, 0, 0, 0};
    s->cp_rlist = (Rect){0, 0, 0, 0};
    bool moved = A.mx != s->cp_mx || A.my != s->cp_my;
    s->cp_mx = A.mx, s->cp_my = A.my;
    if (!s->cp_nsug) return;
    Rect f = s->cp_rf[s->cp_focus];
    f32 ih = roundf(S(28)), lp = roundf(S(4));
    Rect lr = {f.x, f.y + f.h + S(4), f.w, ih * s->cp_nsug + lp * 2};
    s->cp_rlist = lr;
    if (A.mouse_in && in_rect(lr, A.mx, A.my)) A.ptr_text = false; // (over the other field, which it hides)
    draw_rrect(lr.x, lr.y, lr.w, lr.h, S(8), C(COL_POPUP));
    draw_rrect_outline(lr.x, lr.y, lr.w, lr.h, S(8), 1, C(COL_POPUP_BORDER));
    for (int i = 0; i < s->cp_nsug; i++) {
        Rect ir = {lr.x + lp, lr.y + lp + ih * i, lr.w - lp * 2, ih};
        s->cp_rsug[i] = ir;
        if (hand_if(A.mouse_in && in_rect(ir, A.mx, A.my)) && moved) s->cp_hover = i;
        bool on = i == s->cp_hover;
        if (on) draw_rrect(ir.x, ir.y, ir.w, ir.h, S(6), C(COL_SEL_FOCUS));
        char t[PATH_MAX];
        tilde_path(s->cp_sug[i], t, sizeof t);
        const char *b = path_basename(t);
        f32 bw = text_width(&A.font, b, (int)strlen(b)), tx = ir.x + S(8);
        draw_text_fit(&A.font, tx, text_y(&A.font, ir.y, ir.h), ir.w - S(16), b, (int)strlen(b), C(COL_TEXT), 0);
        if (b > t + 1 && bw + S(40) < ir.w - S(16)) // where it is, dim after the name
            draw_text_fit(fs, tx + bw + S(10), text_y(fs, ir.y, ir.h), ir.w - S(26) - bw, t, (int)(b - t - 1), C(on ? COL_SEL_DIM : COL_TEXT_FAINT), 0);
    }
}

#include "options.c"

// --- dispatch ----------------------------------------------------------------

static void sheet_draw(void) {
    g_sbar.n = 0; // (each draw records its scrollbars again)
    switch (g_sheet.kind) {
    case SHEET_OPENWITH: openwith_draw(); break;
    case SHEET_PROPS: props_draw(); break;
    case SHEET_RENAME: rename_draw(); break;
    case SHEET_OPTIONS: options_draw(); break;
    case SHEET_CONNECT: connect_draw(); break;
    case SHEET_SECRET: secret_prompt_draw(); break;
    case SHEET_ADDON: addon_sheet_draw(); break;
    case SHEET_BORG: borg_edit_draw(); break;
    case SHEET_COMPRESS: compress_draw(); break;
    case SHEET_COMPARE: compare_draw(); break;
    default: break;
    }
}

static void sheet_key(SDL_Keycode k, SDL_Keymod mod) {
    Sheet *s = &g_sheet;
    A.redraw = true;
    if (s->kind == SHEET_OPTIONS) { options_key(k, mod); return; }
    if (k == SDLK_ESCAPE && (s->kind == SHEET_CONNECT || s->kind == SHEET_ADDON || s->kind == SHEET_BORG) && s->cn_pick) { s->cn_pick = false; return; }
    if (s->kind == SHEET_ADDON && addon_sheet_key(k, mod)) return;
    if (k == SDLK_ESCAPE && s->kind == SHEET_COMPARE && s->cp_nsug) { cmp_sug_clear(); return; } // the suggestions first
    if (k == SDLK_ESCAPE) { sheet_close(); return; }
    switch (s->kind) {
    case SHEET_SECRET:
        if (k == SDLK_RETURN || k == SDLK_KP_ENTER) secret_prompt_answer(true);
        else te_key(&s->cn[CN_PASS], k, mod);
        break;
    case SHEET_COMPRESS: compress_key(k, mod); break;
    case SHEET_COMPARE: compare_key(k, mod); break;
    case SHEET_BORG:
        if (k == SDLK_RETURN || k == SDLK_KP_ENTER) borg_edit_save();
        else te_key(&s->cn[CN_NAME], k, mod);
        break;
    case SHEET_CONNECT:
        if (k == SDLK_RETURN || k == SDLK_KP_ENTER) connect_go();
        else if (k == SDLK_TAB) connect_focus_step(mod & SDL_KMOD_SHIFT ? -1 : 1);
        else te_key(&s->cn[s->cn_focus], k, mod);
        break;
    case SHEET_OPENWITH:
        if (k == SDLK_RETURN || k == SDLK_KP_ENTER) openwith_go();
        else if (k == SDLK_DOWN) { s->sel = MIN(s->sel + 1, s->napps - 1); s->ow_reveal = true; }
        else if (k == SDLK_UP) { s->sel = MAX(s->sel - 1, 0); s->ow_reveal = true; }
        else if (k == SDLK_PAGEDOWN || k == SDLK_PAGEUP) {
            int pg = MAX(1, (int)(s->rlist.h / s->row_h) - 1);
            s->sel = CLAMP(s->sel + (k == SDLK_PAGEDOWN ? pg : -pg), 0, MAX(0, s->napps - 1));
            s->ow_reveal = true;
        } else if (te_key(&s->filter, k, mod)) openwith_refresh();
        break;
    case SHEET_PROPS:
        if (k == SDLK_RETURN || k == SDLK_KP_ENTER) sheet_close();
        break;
    case SHEET_RENAME: {
        TextEdit *tes[3] = {&s->tmpl, &s->find, &s->repl};
        if (k == SDLK_RETURN || k == SDLK_KP_ENTER) rename_apply();
        else if (k == SDLK_TAB) s->focus = (s->focus + (mod & SDL_KMOD_SHIFT ? 2 : 1)) % 3;
        else if (k == SDLK_DOWN) glide_by(&s->rn_scroll, roundf(S(24)), 1e9f); // (clamped when drawn)
        else if (k == SDLK_UP) glide_by(&s->rn_scroll, -roundf(S(24)), 1e9f);
        else if (k == SDLK_PAGEDOWN) glide_by(&s->rn_scroll, roundf(S(168)), 1e9f);
        else if (k == SDLK_PAGEUP) glide_by(&s->rn_scroll, -roundf(S(168)), 1e9f);
        else if (te_key(tes[s->focus], k, mod)) rename_recompute();
        break;
    }
    }
}

static void sheet_text(const char *text) {
    Sheet *s = &g_sheet;
    A.redraw = true;
    if (s->kind == SHEET_OPTIONS) options_text(text);
    else if (s->kind == SHEET_OPENWITH) { te_insert(&s->filter, text); openwith_refresh(); }
    else if (s->kind == SHEET_SECRET) te_insert(&s->cn[CN_PASS], text);
    else if (s->kind == SHEET_BORG) te_insert(&s->cn[CN_NAME], text);
    else if (s->kind == SHEET_COMPRESS) { if (s->cz_focus == 0) te_insert(&s->cn[CN_NAME], text); }
    else if (s->kind == SHEET_COMPARE) compare_text(text);
    else if (s->kind == SHEET_ADDON) addon_sheet_text(text);
    else if (s->kind == SHEET_CONNECT) {
        if (s->cn_focus == CN_PORT) { // digits only
            char d[8];
            size_t o = 0;
            for (const char *c = text; *c && o + 1 < sizeof d; c++) if (isdigit((u8)*c)) d[o++] = *c;
            d[o] = 0;
            if (o && strlen(s->cn[CN_PORT].buf) + o <= 5) te_insert(&s->cn[CN_PORT], d);
        } else te_insert(&s->cn[s->cn_focus], text);
    }
    else if (s->kind == SHEET_RENAME) {
        TextEdit *tes[3] = {&s->tmpl, &s->find, &s->repl};
        te_insert(tes[s->focus], text);
        rename_recompute();
    }
}

// A click on one of the sheet's text fields: whether it goes to the field (te_pointer_down), moving the keyboard there
// when it's one this sheet can focus. Otherwise the click is the sheet's (sheet_mouse).
static bool sheet_text_focus(TextEdit *edit, bool focused) {
    Sheet *s = &g_sheet;
    if (s->kind == SHEET_OPTIONS) return options_text_focus(edit, focused);
    if (s->kind == SHEET_CONNECT && !s->cn_pick) {
        for (int k = 0; k < CN_ALL; k++)
            if (edit == &s->cn[k] && cn_field_visible(k)) { s->cn_focus = k; return true; }
        return false;
    }
    if (s->kind == SHEET_RENAME) {
        TextEdit *tes[3] = {&s->tmpl, &s->find, &s->repl};
        for (int i = 0; i < 3; i++)
            if (edit == tes[i]) { s->focus = i; return true; }
        return false;
    }
    if (s->kind == SHEET_BORG) return edit == &s->cn[CN_NAME] && !s->cn_pick;
    if (s->kind == SHEET_COMPRESS) { if (edit == &s->cn[CN_NAME]) s->cz_focus = 0; return edit == &s->cn[CN_NAME]; }
    if (s->kind == SHEET_COMPARE) {
        for (int k = 0; k < 2; k++)
            if (edit == &s->cp[k]) {
                if (s->cp_focus != k) s->cp_focus = k, cmp_sug_clear();
                return true;
            }
        return false;
    }
    return focused && !((s->kind == SHEET_CONNECT || s->kind == SHEET_ADDON) && s->cn_pick);
}

static void sheet_mouse(SDL_MouseButtonEvent *b) {
    Sheet *s = &g_sheet;
    f32 x = b->x, y = b->y;
    A.redraw = true;
    if (b->button != SDL_BUTTON_LEFT) return;
    if (s->kind == SHEET_OPTIONS) { options_click(x, y, b->clicks); return; }
    if ((s->kind == SHEET_CONNECT || s->kind == SHEET_ADDON || s->kind == SHEET_BORG) && s->cn_pick) { // icon picker open: a click picks an icon or closes it
        if (in_rect(s->cn_rpick, x, y)) {
            if (in_rect(s->cn_rpick_body, x, y))
                for (int c = 0; c < s->cn_ncell; c++)
                    if (in_rect(s->cn_rcell[c], x, y)) {
                        int i = s->cn_cell_idx[c];
                        snprintf(s->cn_icon, sizeof s->cn_icon, "%s", !strcmp(net_icon_key(i), cn_icon_default()) ? "" : net_icon_key(i)); // the default stays ""
                        s->cn_pick = false;
                        return;
                    }
            return;
        }
        s->cn_pick = false;
        if (in_rect(s->cn_ricon, x, y)) return; // (the button toggles)
    }
    if (sheet_scrollbar_press(x, y)) return;
    if (s->kind == SHEET_ADDON) { addon_sheet_click(x, y); return; }
    if (s->kind == SHEET_COMPARE && s->cp_nsug) { compare_click(x, y); return; } // (the suggestions can reach below it)
    if (!in_rect(s->r, x, y)) { sheet_close(); return; }
    switch (s->kind) {
    case SHEET_COMPRESS: compress_click(x, y); return;
    case SHEET_COMPARE: compare_click(x, y); return;
    case SHEET_BORG:
        if (in_rect(s->cn_ricon, x, y)) { s->cn_pick = true; s->cn_pick_scroll = 0; return; }
        if (in_rect(s->cn_rconnect, x, y)) { borg_edit_save(); return; }
        if (in_rect(s->rcancel, x, y)) { sheet_close(); return; }
        if (s->cn_rremember.w > 0 && in_rect(s->cn_rremember, x, y)) { s->cn_remember = !s->cn_remember; return; }
        break;
    case SHEET_SECRET:
        if (in_rect(s->cn_rconnect, x, y)) { secret_prompt_answer(true); return; }
        if (in_rect(s->rcancel, x, y)) { secret_prompt_answer(false); return; }
        if (s->cn_rremember_pw.w > 0 && in_rect(s->cn_rremember_pw, x, y)) { s->cn_remember_pw = !s->cn_remember_pw; return; }
        break;
    case SHEET_CONNECT: {
        bool in_body = in_rect(s->cn_body, x, y); // the rows scrolled out of the body are not clickable
        if (in_body && in_rect(s->cn_ricon, x, y)) { s->cn_pick = true; s->cn_pick_scroll = 0; return; }
        if (in_rect(s->cn_rconnect, x, y)) { connect_go(); return; }
        if (s->cn_rsave.w > 0 && in_rect(s->cn_rsave, x, y)) {
            if (connect_save_edit()) { toast("Saved"); sheet_close(); init_places(); }
            return;
        }
        if (in_rect(s->rcancel, x, y)) { sheet_close(); return; }
        if (in_body && s->cn_rremember.w > 0 && in_rect(s->cn_rremember, x, y)) { s->cn_remember = !(s->cn_remember || s->cn_remember_pw); if (!s->cn_remember) s->cn_remember_pw = false; return; }
        if (in_body && s->cn_rremember_pw.w > 0 && in_rect(s->cn_rremember_pw, x, y) && secret_available()) {
            s->cn_remember_pw = !s->cn_remember_pw;
            if (s->cn_remember_pw) s->cn_remember = true;
            return;
        }
        for (int i = 0; in_body && i < NET_PROTO_COUNT; i++)
            if (in_rect(s->cn_rproto[i], x, y)) {
                s->cn_proto = i;
                if (!cn_field_visible(s->cn_focus)) s->cn_focus = CN_HOST;
                return;
            }
        for (int k = 0; in_body && k < CN_ALL; k++)
            if (s->cn_rf[k].w > 0 && in_rect(s->cn_rf[k], x, y)) { s->cn_focus = k; return; }
        break;
    }
    case SHEET_OPENWITH:
        if (in_rect(s->ropen, x, y)) { openwith_go(); return; }
        if (in_rect(s->rcancel, x, y)) { sheet_close(); return; }
        if (in_rect(s->rcheck_def, x, y)) { s->set_default = !s->set_default; return; }
        if (in_rect(s->rcheck_all, x, y)) { s->show_all = !s->show_all; openwith_refresh(); return; }
        if (in_rect(s->rlist, x, y)) {
            int i = (int)((y - s->rlist.y + s->ow_scroll) / s->row_h);
            if (i >= 0 && i < s->napps) {
                s->sel = i;
                if (b->clicks >= 2) openwith_go();
            }
        }
        break;
    case SHEET_PROPS:
        if (in_rect(s->rclose, x, y)) { sheet_close(); return; }
        if (!in_rect(s->rbody, x, y)) return; // the rest only exists inside the scrolling body
        for (int k = 0; k < 9; k++)
            if (s->rperm[k].w > 0 && in_rect(s->rperm[k], x, y)) { props_toggle_perm(k); return; }
        if (s->rsv_admin.w > 0 && in_rect(s->rsv_admin, x, y)) { // list them as root (pkexec asks for the password)
            if (!admin_allowed()) return;
            snap_release(s->snap);
            s->snap = snap_start_admin(s->paths[0]);
            return;
        }
        if (s->snap && atomic_load(&s->snap->done))
            for (int i = 0; i < MIN(s->snap->n, 8); i++) {
                SnapVer *v = &s->snap->v[i];
                bool adm = s->snap->admin;
                if (s->rsv_open[i].w > 0 && in_rect(s->rsv_open[i], x, y)) { // the old one itself (read-only)
                    if (v->dir && adm) return;
                    if (v->dir) { char vp[PATH_MAX]; snprintf(vp, sizeof vp, "%s", v->path); sheet_close(); tab_new(vp, A.cur + 1, true); }
                    else if (adm) version_open_admin(s->paths[0], v);
                    else open_path(v->path);
                    return;
                }
                if (s->rsv_act[i].w > 0 && in_rect(s->rsv_act[i], x, y)) {
                    if (v->dir) { if (!adm) version_compare(s->paths[0], v->path); }
                    else if (!v->same_as_now) version_restore_ask(s->paths[0], v, adm);
                    return;
                }
            }
        if (s->rreveal.w > 0 && in_rect(s->rreveal, x, y)) { // open the containing folder with the item selected
            char par[PATH_MAX], nm[NAME_MAX + 1];
            parent_of(s->paths[0], par, sizeof par);
            snprintf(nm, sizeof nm, "%s", path_basename(s->paths[0]));
            sheet_close();
            Pane *p = active_pane();
            if (!strcmp(p->path, par) && p->order) { // already there: just put the cursor on it (no reload)
                for (u32 i = 0; i < p->count; i++)
                    if (!strcmp(p->L->entries[p->order[i]].name, nm)) { move_cursor(p, i, false, false); return; }
            }
            pane_navigate(p, par, true);
            snprintf(p->select_name, sizeof p->select_name, "%s", nm);
            return;
        }
        if (s->sum && atomic_load(&s->sum->done) && s->rcopy_md5.w > 0 && in_rect(s->rcopy_md5, x, y)) {
            SDL_SetClipboardText(s->sum->md5);
            toast("MD5 copied");
            return;
        }
        if (s->rchange.w > 0 && in_rect(s->rchange, x, y)) {
            char *p0 = strdup(s->paths[0]);
            openwith_open(&p0, 1);
            free(p0);
            return;
        }
        if (!s->sum && s->rsum.w > 0 && in_rect(s->rsum, x, y)) { s->sum = sum_start(s->paths[0]); return; }
        if (s->sum && atomic_load(&s->sum->done) && s->rcopy_sha.w > 0 && in_rect(s->rcopy_sha, x, y)) {
            SDL_SetClipboardText(s->sum->sha256);
            toast("SHA-256 copied");
        }
        break;
    case SHEET_RENAME:
        for (int i = 0; i < 3; i++)
            if (in_rect(s->rfield[i], x, y)) { s->focus = i; return; }
        for (int i = 0; i < 4; i++)
            if (in_rect(s->rcase[i], x, y)) { s->case_mode = i; rename_recompute(); return; }
        if (in_rect(s->rmatch, x, y)) { s->match_case = !s->match_case; rename_recompute(); return; }
        if (in_rect(s->rnum_minus, x, y) && s->num_start > 0) { s->num_start--; rename_recompute(); return; }
        if (in_rect(s->rnum_plus, x, y)) { s->num_start++; rename_recompute(); return; }
        if (in_rect(s->rapply, x, y)) { rename_apply(); return; }
        if (in_rect(s->rcancel, x, y)) { sheet_close(); return; }
        break;
    }
}

static void sheet_wheel(f32 dy) {
    Sheet *s = &g_sheet;
    if (s->kind == SHEET_OPTIONS) options_wheel(dy);
    else if ((s->kind == SHEET_CONNECT || s->kind == SHEET_ADDON || s->kind == SHEET_BORG) && s->cn_pick) glide_by(&s->cn_pick_scroll, -dy * S(48), 1e9f); // clamped when drawn
    else if (s->kind == SHEET_CONNECT) s->cn_scroll = CLAMP(s->cn_scroll - dy * S(48), 0.f, s->cn_max_scroll);
    else if (s->kind == SHEET_OPENWITH) glide_by(&s->ow_scroll, -dy * s->row_h * 1.5f, 1e9f);
    else if (s->kind == SHEET_PROPS) glide_by(&s->pv_scroll, -dy * S(48), s->pv_content - s->rbody.h);
    else if (s->kind == SHEET_RENAME) glide_by(&s->rn_scroll, -dy * 3 * roundf(S(24)), 1e9f);
    A.redraw = true;
}

// Background work in Properties needs periodic redraws.
static bool sheet_busy(void) {
    Sheet *s = &g_sheet;
    return (s->stats && !atomic_load(&s->stats->done)) || (s->sum && !atomic_load(&s->sum->done)) || (s->snap && !atomic_load(&s->snap->done)) ||
           (s->media && !atomic_load(&s->media->done)) || (s->arc && !atomic_load(&s->arc->done));
}
