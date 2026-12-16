// Quick Look image viewer: zoom and pan for static images (PV_IMAGE). Included from app.c after render.c.
// Fits the image inside Quick Look's body by default (capped at 100% so small pictures aren't upscaled), with
// +/- or wheel zoom (anchored at the pointer), 0 to fit, 1 for 100%, double-click to toggle fit/zoom, drag or
// Shift+arrows to pan, and a compact bar underneath matching the PDF viewer.

static const f32 g_imgv_steps[] = {
    0.10f, 0.15f, 0.25f, 0.33f, 0.50f, 0.67f, 0.75f,
    1.0f, 1.25f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f
};
enum { IMGV_NSTEPS = (int)(sizeof g_imgv_steps / sizeof g_imgv_steps[0]) };

static struct {
    bool active;
    char path[PATH_MAX];
    bool fit;             // true: fit to card (capped at 100%); false: manual zoom
    f32 zoom;             // scale relative to source image pixels (1.0 = 100%)
    f32 fit_sc;           // current fit scale (computed each frame from card & image size)
    f32 sw, sh;           // source image dimensions in pixels
    f32 pan_x, pan_y;     // pan offset in screen pixels from viewport center
    bool panning;         // left button held in the image viewport
    f32 drag_x, drag_y;   // pointer at drag start
    f32 drag_px, drag_py; // pan offset at drag start
    Rect r_view;          // clipped image viewport (for hit-testing pan, double-click, wheel anchor)
    Rect r_out, r_in, r_fit, r_actual;
    bool shot_done;       // FE_SHOT_IMG applied (screenshot self-check)
} g_imgv;

static f32 imgv_bar_h(void) { return roundf(S(44)); }

static void imgv_reset(void) {
    g_imgv.fit = true;
    g_imgv.zoom = 1.f;
    g_imgv.pan_x = g_imgv.pan_y = 0.f;
    g_imgv.panning = false;
    g_imgv.shot_done = false;
}

static void imgv_close(void) {
    g_imgv.active = false;
    g_imgv.path[0] = 0;
    imgv_reset();
    g_imgv.r_view = g_imgv.r_out = g_imgv.r_in = g_imgv.r_fit = g_imgv.r_actual = (Rect){0};
}

static void imgv_sync(const char *path) {
    if (!A.ql_on || !path || !path[0]) {
        if (g_imgv.active || g_imgv.path[0]) imgv_close();
        return;
    }
    if (!g_imgv.active || strcmp(g_imgv.path, path) != 0) {
        snprintf(g_imgv.path, sizeof g_imgv.path, "%s", path);
        g_imgv.active = true;
        imgv_reset();
    }
}

static bool imgv_active(void) { return A.ql_on && g_imgv.active; }
static bool imgv_panning(void) { return imgv_active() && g_imgv.panning; }

static f32 imgv_min_zoom(void) { return g_imgv.fit_sc > 0.f ? MIN(g_imgv_steps[0], g_imgv.fit_sc) : g_imgv_steps[0]; }
static f32 imgv_max_zoom(void) { return g_imgv_steps[IMGV_NSTEPS - 1]; }

static f32 imgv_scale(void) {
    if (g_imgv.fit) return g_imgv.fit_sc > 0.f ? g_imgv.fit_sc : 1.f;
    return CLAMP(g_imgv.zoom, imgv_min_zoom(), imgv_max_zoom());
}

static void imgv_clamp_pan(void) {
    if (g_imgv.fit || g_imgv.r_view.w <= 0.f || g_imgv.r_view.h <= 0.f) {
        g_imgv.pan_x = g_imgv.pan_y = 0.f;
        return;
    }
    f32 sc = imgv_scale();
    f32 iw = roundf(g_imgv.sw * sc), ih = roundf(g_imgv.sh * sc);
    f32 mx = MAX(0.f, (iw - g_imgv.r_view.w) * 0.5f);
    f32 my = MAX(0.f, (ih - g_imgv.r_view.h) * 0.5f);
    g_imgv.pan_x = CLAMP(g_imgv.pan_x, -mx, mx);
    g_imgv.pan_y = CLAMP(g_imgv.pan_y, -my, my);
}

static bool imgv_can_pan(void) {
    if (!imgv_active() || g_imgv.fit || g_imgv.r_view.w <= 0.f || g_imgv.r_view.h <= 0.f) return false;
    f32 sc = imgv_scale();
    return roundf(g_imgv.sw * sc) > g_imgv.r_view.w + 0.5f || roundf(g_imgv.sh * sc) > g_imgv.r_view.h + 0.5f;
}

static void imgv_set_fit(void) {
    g_imgv.fit = true;
    g_imgv.pan_x = g_imgv.pan_y = 0.f;
    g_imgv.panning = false;
    A.redraw = true;
}

// Zoom to target scale z, keeping the image point under screen anchor (ax, ay) stationary.
static void imgv_zoom_to(f32 z, bool use_anchor, f32 ax, f32 ay) {
    f32 old_sc = imgv_scale();
    f32 new_sc = CLAMP(z, imgv_min_zoom(), imgv_max_zoom());
    f32 cx = g_imgv.r_view.x + g_imgv.r_view.w * 0.5f;
    f32 cy = g_imgv.r_view.y + g_imgv.r_view.h * 0.5f;
    if (!use_anchor || g_imgv.r_view.w <= 0.f) ax = cx, ay = cy;
    f32 ratio = old_sc > 0.f ? new_sc / old_sc : 1.f;
    g_imgv.fit = false;
    g_imgv.zoom = new_sc;
    g_imgv.pan_x = (ax - cx) - (ax - (cx + g_imgv.pan_x)) * ratio;
    g_imgv.pan_y = (ay - cy) - (ay - (cy + g_imgv.pan_y)) * ratio;
    imgv_clamp_pan();
    A.redraw = true;
}

static void imgv_zoom_step(int dir, bool use_anchor, f32 ax, f32 ay) {
    f32 cur = imgv_scale();
    f32 to = cur;
    if (dir > 0) {
        to = imgv_max_zoom();
        for (int i = 0; i < IMGV_NSTEPS; i++)
            if (g_imgv_steps[i] > cur * 1.04f) { to = g_imgv_steps[i]; break; }
    } else {
        to = imgv_min_zoom();
        for (int i = IMGV_NSTEPS - 1; i >= 0; i--)
            if (g_imgv_steps[i] < cur * 0.96f) { to = g_imgv_steps[i]; break; }
    }
    imgv_zoom_to(to, use_anchor, ax, ay);
}

static bool imgv_button(Rect r, const char *label, int ui, bool primary, bool enabled) {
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

// The image and its zoom bar inside Quick Look's card r (below header hh).
static void imgv_draw(Rect r, f32 hh, f32 pad, const PreviewResult *pv) {
    f32 bh = imgv_bar_h();
    f32 div_y = roundf(r.y + r.h - bh);
    Rect vp = {r.x + 1.f, r.y + hh + 1.f, MAX(1.f, r.w - 2.f), MAX(1.f, div_y - (r.y + hh + 1.f))};
    g_imgv.r_view = vp;
    g_imgv.sw = (f32)(pv->src_w > 0 ? pv->src_w : MAX(1, pv->w));
    g_imgv.sh = (f32)(pv->src_h > 0 ? pv->src_h : MAX(1, pv->h));
    f32 fit_w = MAX(1.f, r.w - pad * 2.f);
    f32 fit_h = MAX(1.f, (div_y - (r.y + hh)) - pad * 2.f);
    g_imgv.fit_sc = MIN(MIN(fit_w / g_imgv.sw, fit_h / g_imgv.sh), 1.f);

    if (!g_imgv.shot_done) { // visual checks: FE_SHOT_IMG="zoom%" (e.g. "200")
        g_imgv.shot_done = true;
        const char *s = A.screenshot ? getenv("FE_SHOT_IMG") : NULL;
        if (s && atoi(s) > 0) imgv_zoom_to((f32)atoi(s) / 100.f, false, 0, 0);
    }

    imgv_clamp_pan();
    f32 sc = imgv_scale();
    f32 iw = roundf(g_imgv.sw * sc), ih = roundf(g_imgv.sh * sc);
    f32 cx = vp.x + vp.w * 0.5f, cy = vp.y + vp.h * 0.5f;
    SDL_FRect dst = {roundf(cx + g_imgv.pan_x - iw * 0.5f), roundf(cy + g_imgv.pan_y - ih * 0.5f), iw, ih};

    if (imgv_can_pan()) hand_if(A.mouse_in && in_rect(vp, A.mx, A.my));

    ClipSave cs = draw_clip_push((SDL_Rect){(int)vp.x, (int)vp.y, (int)vp.w, (int)vp.h});
    draw_flush();
    SDL_RenderTexture(A.ren, A.pv_tex, NULL, &dst);
    draw_clip_pop(cs);

    // the bar: - zoom% +   Fit  1:1
    draw_rect(r.x, div_y, r.w, 1, C(COL_BORDER));
    Font *fs = &A.font_small;
    f32 h = roundf(S(28)), y = roundf(div_y + (bh - h) * 0.5f), g = roundf(S(6));
    char zl[16];
    snprintf(zl, sizeof zl, "%d%%", MAX(1, (int)lroundf(sc * 100.f)));
    f32 zw = roundf(text_width(fs, "800%", 4) + S(8));
    const char *fl = "Fit", *al = "1:1";
    f32 fw = roundf(text_width(fs, fl, (int)strlen(fl)) + S(20));
    f32 aw = roundf(text_width(fs, al, (int)strlen(al)) + S(20));
    f32 all = h + g + zw + g + h + S(20) + fw + g + aw;
    f32 x = roundf(r.x + (r.w - all) * 0.5f);
    bool can_out = sc > imgv_min_zoom() * 1.01f;
    bool can_in = sc < imgv_max_zoom() * 0.99f;
    bool at_actual = !g_imgv.fit && fabsf(sc - 1.f) < 0.005f;
    g_imgv.r_out = (Rect){x, y, h, h};
    imgv_button(g_imgv.r_out, "\xE2\x88\x92", -1, false, can_out); // minus sign
    x += h + g;
    draw_text(fs, roundf(x + (zw - text_width(fs, zl, (int)strlen(zl))) * 0.5f), text_y(fs, y, h), zl, (int)strlen(zl), C(COL_TEXT));
    x += zw + g;
    g_imgv.r_in = (Rect){x, y, h, h};
    imgv_button(g_imgv.r_in, NULL, UI_PLUS, false, can_in);
    x += h + S(20);
    g_imgv.r_fit = (Rect){x, y, fw, h};
    imgv_button(g_imgv.r_fit, fl, -1, g_imgv.fit, true);
    x += fw + g;
    g_imgv.r_actual = (Rect){x, y, aw, h};
    imgv_button(g_imgv.r_actual, al, -1, at_actual, true);
}

// --- input (Quick Look hands these over first; true when the viewer took it) ------------------------------------

static bool imgv_key(SDL_KeyboardEvent *k) {
    if (!imgv_active()) return false;
    bool shift = (k->mod & SDL_KMOD_SHIFT) != 0;
    f32 step = roundf(S(80));
    switch (k->key) {
    case SDLK_EQUALS: case SDLK_PLUS: case SDLK_KP_PLUS: imgv_zoom_step(1, false, 0, 0); return true;
    case SDLK_MINUS: case SDLK_KP_MINUS: imgv_zoom_step(-1, false, 0, 0); return true;
    case SDLK_0: case SDLK_KP_0: imgv_set_fit(); return true;
    case SDLK_1: case SDLK_KP_1: imgv_zoom_to(1.f, false, 0, 0); return true;
    case SDLK_LEFT:  if (shift && imgv_can_pan()) { g_imgv.pan_x += step; imgv_clamp_pan(); A.redraw = true; return true; } return false;
    case SDLK_RIGHT: if (shift && imgv_can_pan()) { g_imgv.pan_x -= step; imgv_clamp_pan(); A.redraw = true; return true; } return false;
    case SDLK_UP:    if (shift && imgv_can_pan()) { g_imgv.pan_y += step; imgv_clamp_pan(); A.redraw = true; return true; } return false;
    case SDLK_DOWN:  if (shift && imgv_can_pan()) { g_imgv.pan_y -= step; imgv_clamp_pan(); A.redraw = true; return true; } return false;
    default: return false;
    }
}

static bool imgv_wheel(SDL_MouseWheelEvent *w, f32 wy) {
    if (!imgv_active()) return false;
    (void)wy;
    if (!w->y) return true;
    bool in_v = in_rect(g_imgv.r_view, w->mouse_x, w->mouse_y);
    if (fabsf(w->y) < 0.8f) imgv_zoom_to(imgv_scale() * powf(1.25f, w->y), in_v, w->mouse_x, w->mouse_y);
    else imgv_zoom_step(w->y > 0 ? 1 : -1, in_v, w->mouse_x, w->mouse_y);
    return true;
}

static bool imgv_click(f32 x, f32 y, int button, int clicks) {
    if (!imgv_active() || button != SDL_BUTTON_LEFT) return false;
    if (in_rect(g_imgv.r_out, x, y)) { imgv_zoom_step(-1, false, 0, 0); return true; }
    if (in_rect(g_imgv.r_in, x, y)) { imgv_zoom_step(1, false, 0, 0); return true; }
    if (in_rect(g_imgv.r_fit, x, y)) { imgv_set_fit(); return true; }
    if (in_rect(g_imgv.r_actual, x, y)) { imgv_zoom_to(1.f, false, 0, 0); return true; }
    if (in_rect(g_imgv.r_view, x, y)) {
        if (clicks >= 2) {
            if (g_imgv.fit) imgv_zoom_to(g_imgv.fit_sc < 0.995f ? 1.f : 2.f, true, x, y);
            else imgv_set_fit();
            return true;
        }
        if (imgv_can_pan()) {
            g_imgv.panning = true;
            g_imgv.drag_x = x, g_imgv.drag_y = y;
            g_imgv.drag_px = g_imgv.pan_x, g_imgv.drag_py = g_imgv.pan_y;
            A.redraw = true;
            return true;
        }
    }
    return false;
}

static bool imgv_motion(f32 x, f32 y) {
    if (!g_imgv.panning) return false;
    g_imgv.pan_x = g_imgv.drag_px + (x - g_imgv.drag_x);
    g_imgv.pan_y = g_imgv.drag_py + (y - g_imgv.drag_y);
    imgv_clamp_pan();
    A.redraw = true;
    return true;
}

static bool imgv_up(void) {
    if (!g_imgv.panning) return false;
    g_imgv.panning = false;
    A.redraw = true;
    return true;
}
