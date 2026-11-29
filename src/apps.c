// apps.c - MIME types (shared-mime-info), desktop entries, default apps, launching,
// checksums and background folder statistics (for Properties).

// --- MIME types from globs2 ("weight:type:glob") -----------------------------

typedef struct {
    int weight;
    char *mime;
    char *glob;   // pattern (lowercase)
    char *suffix; // for "*.ext" patterns: ".ext" (fast path)
} MimeGlob;

static MimeGlob *g_globs;
static int g_nglobs;
static pthread_once_t g_mime_once = PTHREAD_ONCE_INIT;
// The globs that aren't "*.ext" (Makefile, README*, *~ ...), with what a name needs to have for a match to be
// possible: its first character (lead), or for "*..." the text up to the next wildcard (needle).
typedef struct { const char *glob; char lead, needle[16]; } MimeSpecial;
static MimeSpecial *g_special;
static int g_nspecial;

static void mime_load_file(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        line[strcspn(line, "\r\n")] = 0;
        char *w = strtok(line, ":"), *m = strtok(NULL, ":"), *g = strtok(NULL, ":");
        if (!w || !m || !g) continue;
        g_globs = xrealloc(g_globs, (size_t)(g_nglobs + 1) * sizeof(MimeGlob));
        MimeGlob *e = &g_globs[g_nglobs++];
        e->weight = atoi(w);
        e->mime = strdup(m);
        for (char *q = g; *q; q++) *q = (char)ascii_lower((u8)*q);
        e->glob = strdup(g);
        e->suffix = (g[0] == '*' && g[1] == '.' && !strpbrk(g + 1, "*?[")) ? strdup(g + 1) : NULL;
    }
    fclose(f);
}

static void mime_init(void) {
    char p[PATH_MAX];
    const char *xd = getenv("XDG_DATA_HOME");
    if (xd && xd[0] == '/') snprintf(p, sizeof p, "%s/mime/globs2", xd);
    else snprintf(p, sizeof p, "%s/.local/share/mime/globs2", getenv("HOME") ? getenv("HOME") : "/");
    mime_load_file(p);
    char dirs[32][PATH_MAX];
    int n = xdg_dirs("XDG_DATA_DIRS", XDG_DATA_DEF, dirs, 32); // (NixOS, Guix, Flatpak: not under /usr)
    for (int i = 0; i < n; i++) {
        snprintf(p, sizeof p, "%s/mime/globs2", dirs[i]);
        mime_load_file(p);
    }
    g_special = xcalloc((size_t)MAX(g_nglobs, 1), sizeof(MimeSpecial));
    for (int i = 0; i < g_nglobs; i++) {
        const char *g = g_globs[i].glob;
        if (g_globs[i].suffix) continue;
        MimeSpecial *m = &g_special[g_nspecial++];
        m->glob = g;
        if (!strchr("*?[\\", g[0])) m->lead = g[0];
        else if (g[0] == '*') {
            size_t l = strcspn(g + 1, "*?[\\");
            snprintf(m->needle, sizeof m->needle, "%.*s", (int)MIN(l, sizeof m->needle - 1), g + 1);
        }
    }
}

// MIME type of a file by name (directories: inode/directory).
static const char *mime_for_file(const char *name, bool is_dir) {
    if (is_dir) return "inode/directory";
    pthread_once(&g_mime_once, mime_init);
    char low[NAME_MAX + 1];
    size_t n = 0;
    for (; name[n] && n < NAME_MAX; n++) low[n] = (char)ascii_lower((u8)name[n]);
    low[n] = 0;
    const char *best = NULL;
    int bw = -1;
    size_t blen = 0;
    for (int i = 0; i < g_nglobs; i++) {
        MimeGlob *g = &g_globs[i];
        bool hit;
        size_t len;
        if (g->suffix) {
            len = strlen(g->suffix);
            hit = n > len && !strcmp(low + n - len, g->suffix);
        } else {
            len = strlen(g->glob);
            hit = fnmatch(g->glob, low, 0) == 0;
        }
        // longer patterns win over shorter ones (".tar.gz" over ".gz"), then weight
        if (hit && (len > blen || (len == blen && g->weight > bw))) {
            best = g->mime;
            bw = g->weight;
            blen = len;
        }
    }
    return best ? best : "application/octet-stream";
}

// Does a pattern other than "*.ext" match low (a lowercased name)? If not, the name's type depends only on what
// follows its first dot (not counting a leading one): files that share that have the same type.
static bool mime_name_special(const char *low) {
    pthread_once(&g_mime_once, mime_init);
    for (int i = 0; i < g_nspecial; i++) {
        const MimeSpecial *m = &g_special[i];
        if ((m->lead && m->lead != low[0]) || (m->needle[0] && !strstr(low, m->needle))) continue; // (can't match)
        if (fnmatch(m->glob, low, 0) == 0) return true;
    }
    return false;
}

// --- desktop entries -------------------------------------------------------

typedef struct {
    char *id;    // e.g. "org.gnome.TextEditor.desktop"
    char *path;  // full path of the .desktop file
    char *name;
    char *exec;
    char *icon;
    char *mimes; // ";type;type;"
    bool nodisplay, terminal;
} DesktopApp;

static DesktopApp *g_apps;
static int g_napps;
static char **g_def_mime, **g_def_apps; // Default Applications: mime -> "a.desktop;b.desktop;"
static int g_ndef;
static char **g_add_mime, **g_add_apps; // Added Associations
static int g_nadd;
static char **g_rem_mime, **g_rem_apps; // Removed Associations: never offered for that type
static int g_nrem;
static bool g_apps_loaded;

// Is one of $XDG_CURRENT_DESKTOP's names in list (";GNOME;KDE;")?
static bool desktop_listed(const char *list) {
    const char *cur = getenv("XDG_CURRENT_DESKTOP");
    if (!cur || !cur[0]) return false;
    char buf[256], key[96];
    snprintf(buf, sizeof buf, "%s", cur);
    char *save = NULL;
    for (char *d = strtok_r(buf, ":", &save); d; d = strtok_r(NULL, ":", &save)) {
        snprintf(key, sizeof key, ";%s;", d);
        if (strstr(list, key)) return true;
    }
    return false;
}

static DesktopApp *app_by_id(const char *id) {
    for (int i = 0; i < g_napps; i++)
        if (!strcmp(g_apps[i].id, id)) return &g_apps[i];
    return NULL;
}

static void apps_scan_dir(const char *dir, const char *prefix) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char path[PATH_MAX];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(path, &st)) continue;
        if (S_ISDIR(st.st_mode)) { // subdirectories contribute "sub-" to the desktop id
            char pre[PATH_MAX];
            snprintf(pre, sizeof pre, "%s%s-", prefix, e->d_name);
            apps_scan_dir(path, pre);
            continue;
        }
        size_t l = strlen(e->d_name);
        if (l < 9 || strcmp(e->d_name + l - 8, ".desktop")) continue;
        char id[PATH_MAX];
        snprintf(id, sizeof id, "%s%s", prefix, e->d_name);
        if (app_by_id(id)) continue; // earlier directories take precedence
        FILE *f = fopen(path, "r");
        if (!f) continue;
        char line[4096], name[256] = "", exec[2048] = "", icon[512] = "", mimes[4096] = "", type[64] = "", tryexec[512] = "";
        char only[512] = "", notin[512] = "";
        bool in_main = false, nodisplay = false, hidden = false, terminal = false;
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (line[0] == '[') { in_main = !strcmp(line, "[Desktop Entry]"); continue; }
            if (!in_main) continue;
            char *eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            const char *k = line, *v = eq + 1;
            if (!strcmp(k, "Name")) snprintf(name, sizeof name, "%s", v);
            else if (!strcmp(k, "Exec")) snprintf(exec, sizeof exec, "%s", v);
            else if (!strcmp(k, "Icon")) snprintf(icon, sizeof icon, "%s", v);
            else if (!strcmp(k, "MimeType")) snprintf(mimes, sizeof mimes, ";%s", v);
            else if (!strcmp(k, "Type")) snprintf(type, sizeof type, "%s", v);
            else if (!strcmp(k, "NoDisplay")) nodisplay = !strcmp(v, "true");
            else if (!strcmp(k, "Hidden")) hidden = !strcmp(v, "true");
            else if (!strcmp(k, "Terminal")) terminal = !strcmp(v, "true");
            else if (!strcmp(k, "TryExec")) snprintf(tryexec, sizeof tryexec, "%s", v);
            else if (!strcmp(k, "OnlyShowIn")) snprintf(only, sizeof only, ";%s", v);
            else if (!strcmp(k, "NotShowIn")) snprintf(notin, sizeof notin, ";%s", v);
        }
        fclose(f);
        if (hidden || strcmp(type, "Application") || !exec[0]) continue;
        if (tryexec[0] && !in_path(tryexec)) continue; // its program isn't installed
        if ((only[0] && !desktop_listed(only)) || (notin[0] && desktop_listed(notin))) nodisplay = true; // other desktops' tools
        size_t ml = strlen(mimes);
        if (ml && mimes[ml - 1] != ';' && ml + 1 < sizeof mimes) strcat(mimes, ";");
        g_apps = xrealloc(g_apps, (size_t)(g_napps + 1) * sizeof(DesktopApp));
        g_apps[g_napps++] = (DesktopApp){strdup(id), strdup(path), strdup(name[0] ? name : id), strdup(exec),
                                         strdup(icon), strdup(mimes), nodisplay, terminal};
    }
    closedir(d);
}

static void mimeapps_load(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[8192];
    int group = 0; // 1 default, 2 added, 3 removed
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '[') {
            group = !strcmp(line, "[Default Applications]") ? 1 : !strcmp(line, "[Added Associations]") ? 2
                  : !strcmp(line, "[Removed Associations]") ? 3 : 0;
            continue;
        }
        char *eq = strchr(line, '=');
        if (!group || !eq) continue;
        *eq = 0;
        if (group == 1) {
            g_def_mime = xrealloc(g_def_mime, (size_t)(g_ndef + 1) * sizeof(char *));
            g_def_apps = xrealloc(g_def_apps, (size_t)(g_ndef + 1) * sizeof(char *));
            g_def_mime[g_ndef] = strdup(line);
            g_def_apps[g_ndef++] = strdup(eq + 1);
        } else if (group == 3) {
            g_rem_mime = xrealloc(g_rem_mime, (size_t)(g_nrem + 1) * sizeof(char *));
            g_rem_apps = xrealloc(g_rem_apps, (size_t)(g_nrem + 1) * sizeof(char *));
            g_rem_mime[g_nrem] = strdup(line);
            g_rem_apps[g_nrem++] = strdup(eq + 1);
        } else {
            g_add_mime = xrealloc(g_add_mime, (size_t)(g_nadd + 1) * sizeof(char *));
            g_add_apps = xrealloc(g_add_apps, (size_t)(g_nadd + 1) * sizeof(char *));
            g_add_mime[g_nadd] = strdup(line);
            g_add_apps[g_nadd++] = strdup(eq + 1);
        }
    }
    fclose(f);
}

static void apps_load(void) {
    if (g_apps_loaded) return;
    g_apps_loaded = true;
    const char *home = getenv("HOME") ? getenv("HOME") : "/";
    char p[PATH_MAX];
    const char *xd = getenv("XDG_DATA_HOME");
    if (xd && xd[0] == '/') snprintf(p, sizeof p, "%s/applications", xd);
    else snprintf(p, sizeof p, "%s/.local/share/applications", home);
    apps_scan_dir(p, "");
    snprintf(p, sizeof p, "%s/.local/share/flatpak/exports/share/applications", home);
    apps_scan_dir(p, "");
    apps_scan_dir("/var/lib/flatpak/exports/share/applications", "");
    const char *dd = getenv("XDG_DATA_DIRS");
    char dirs[4096];
    snprintf(dirs, sizeof dirs, "%s", dd && dd[0] ? dd : "/usr/local/share:/usr/share");
    for (char *s = strtok(dirs, ":"); s; s = strtok(NULL, ":")) {
        snprintf(p, sizeof p, "%s/applications", s);
        apps_scan_dir(p, "");
    }
    // mimeapps.list in the spec's order (earlier wins): config home, config dirs, data home, data dirs; in each,
    // the desktop's own "<desktop>-mimeapps.list" (kde-, gnome-...) before the shared one
    char where[40][PATH_MAX];
    int nw = 0;
    const char *xc = getenv("XDG_CONFIG_HOME");
    if (xc && xc[0] == '/') snprintf(where[nw++], PATH_MAX, "%s", xc);
    else snprintf(where[nw++], PATH_MAX, "%s/.config", home);
    nw += xdg_dirs("XDG_CONFIG_DIRS", "/etc/xdg", where + nw, 16);
    if (xd && xd[0] == '/') snprintf(where[nw++], PATH_MAX, "%s/applications", xd);
    else snprintf(where[nw++], PATH_MAX, "%s/.local/share/applications", home);
    char dd2[16][PATH_MAX];
    int nd = xdg_dirs("XDG_DATA_DIRS", XDG_DATA_DEF, dd2, 16);
    for (int i = 0; i < nd && nw < 40; i++) snprintf(where[nw++], PATH_MAX, "%s/applications", dd2[i]);
    const char *cur = getenv("XDG_CURRENT_DESKTOP");
    for (int i = 0; i < nw; i++) {
        char desks[256];
        snprintf(desks, sizeof desks, "%s", cur ? cur : "");
        char *save = NULL;
        for (char *d = strtok_r(desks, ":", &save); d; d = strtok_r(NULL, ":", &save)) {
            for (char *c = d; *c; c++) *c = (char)ascii_lower((u8)*c);
            snprintf(p, sizeof p, "%s/%s-mimeapps.list", where[i], d);
            mimeapps_load(p);
        }
        snprintf(p, sizeof p, "%s/mimeapps.list", where[i]);
        mimeapps_load(p);
    }
}

// Has the user removed this app from the type's list ([Removed Associations])?
static bool app_removed(const DesktopApp *a, const char *mime) {
    for (int i = 0; i < g_nrem; i++) {
        if (strcmp(g_rem_mime[i], mime)) continue;
        char key[PATH_MAX + 2];
        snprintf(key, sizeof key, "%s;", a->id);
        const char *s = g_rem_apps[i];
        for (const char *h = strstr(s, key); h; h = strstr(h + 1, key))
            if (h == s || h[-1] == ';') return true;
        size_t l = strlen(a->id), sl = strlen(s); // (last entry without the ';')
        if (sl >= l && !strcmp(s + sl - l, a->id) && (sl == l || s[sl - l - 1] == ';')) return true;
    }
    return false;
}

static bool app_handles(const DesktopApp *a, const char *mime) {
    char key[256];
    snprintf(key, sizeof key, ";%s;", mime);
    return strstr(a->mimes, key) != NULL;
}

// Default app for a MIME type (falls back to text/plain for text/*), or NULL.
static DesktopApp *app_default_for(const char *mime) {
    apps_load();
    for (int pass = 0; pass < 2; pass++) {
        const char *m = pass == 0 ? mime : (!strncmp(mime, "text/", 5) ? "text/plain" : NULL);
        if (!m) break;
        for (int i = 0; i < g_ndef; i++) {
            if (strcmp(g_def_mime[i], m)) continue;
            char buf[8192];
            snprintf(buf, sizeof buf, "%s", g_def_apps[i]);
            for (char *id = strtok(buf, ";"); id; id = strtok(NULL, ";")) {
                DesktopApp *a = app_by_id(id);
                if (a) return a;
            }
        }
        for (int i = 0; i < g_napps; i++)
            if (!g_apps[i].nodisplay && app_handles(&g_apps[i], m) && !app_removed(&g_apps[i], m)) return &g_apps[i];
    }
    return NULL;
}

// Apps for a MIME type: default first, then added associations, then declared handlers.
static int apps_for_mime(const char *mime, DesktopApp **out, int max) {
    apps_load();
    int n = 0;
    DesktopApp *d = app_default_for(mime);
    if (d && n < max) out[n++] = d;
    for (int pass = 0; pass < 2; pass++) {
        const char *m = pass == 0 ? mime : (!strncmp(mime, "text/", 5) && strcmp(mime, "text/plain") ? "text/plain" : NULL);
        if (!m) break;
        for (int i = 0; i < g_nadd; i++) {
            if (strcmp(g_add_mime[i], m)) continue;
            char buf[8192];
            snprintf(buf, sizeof buf, "%s", g_add_apps[i]);
            for (char *id = strtok(buf, ";"); id; id = strtok(NULL, ";")) {
                DesktopApp *a = app_by_id(id);
                bool dup = false;
                for (int k = 0; k < n; k++) dup |= out[k] == a;
                if (a && !dup && n < max) out[n++] = a;
            }
        }
        for (int i = 0; i < g_napps; i++) {
            DesktopApp *a = &g_apps[i];
            if (a->nodisplay || !app_handles(a, m) || app_removed(a, m)) continue;
            bool dup = false;
            for (int k = 0; k < n; k++) dup |= out[k] == a;
            if (!dup && n < max) out[n++] = a;
        }
    }
    return n;
}

// --- recently used apps (per MIME type, $XDG_STATE_HOME/file-explorer/recent-apps) ---

#define RECENT_APPS 5
typedef struct {
    char mime[160];
    char id[RECENT_APPS][256]; // newest first
    int n;
} RecentApps;
static RecentApps *g_rapps;
static int g_nrapps;
static bool g_rapps_loaded;

static void recent_apps_file(char *out, size_t cap, bool dir_only) {
    const char *x = getenv("XDG_STATE_HOME");
    char base[PATH_MAX];
    if (x && x[0] == '/') snprintf(base, sizeof base, "%s/file-explorer", x);
    else snprintf(base, sizeof base, "%s/.local/state/file-explorer", getenv("HOME") ? getenv("HOME") : "/tmp");
    if (dir_only) snprintf(out, cap, "%s", base);
    else snprintf(out, cap, "%s/recent-apps", base);
}

static RecentApps *recent_apps_find(const char *mime, bool add) {
    for (int i = 0; i < g_nrapps; i++)
        if (!strcmp(g_rapps[i].mime, mime)) return &g_rapps[i];
    if (!add) return NULL;
    g_rapps = xrealloc(g_rapps, sizeof *g_rapps * (size_t)(g_nrapps + 1));
    RecentApps *r = &g_rapps[g_nrapps++];
    memset(r, 0, sizeof *r);
    snprintf(r->mime, sizeof r->mime, "%s", mime);
    return r;
}

// One line per type: "mime<TAB>id;id;id".
static void recent_apps_load(void) {
    if (g_rapps_loaded) return;
    g_rapps_loaded = true;
    char path[PATH_MAX], line[2048];
    recent_apps_file(path, sizeof path, false);
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *tab = strchr(line, '\t');
        if (!tab || tab == line) continue;
        *tab = 0;
        RecentApps *r = recent_apps_find(line, true);
        char *save = NULL;
        for (char *id = strtok_r(tab + 1, ";", &save); id && r->n < RECENT_APPS; id = strtok_r(NULL, ";", &save))
            snprintf(r->id[r->n++], sizeof r->id[0], "%s", id);
    }
    fclose(f);
}

static void recent_apps_save(void) {
    char dir[PATH_MAX], path[PATH_MAX], tmp[PATH_MAX + 8];
    recent_apps_file(dir, sizeof dir, true);
    recent_apps_file(path, sizeof path, false);
    mkdir_p(dir, 0700);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < g_nrapps; i++) {
        if (!g_rapps[i].n) continue;
        fprintf(f, "%s\t", g_rapps[i].mime);
        for (int k = 0; k < g_rapps[i].n; k++) fprintf(f, "%s;", g_rapps[i].id[k]);
        fputc('\n', f);
    }
    if (fclose(f) == 0) rename(tmp, path);
    else unlink(tmp);
}

// An app was picked for this type: it goes to the front of its recent list.
static void recent_apps_push(const char *mime, const char *id) {
    if (!mime[0] || !id[0] || strpbrk(id, ";\t\n") || strpbrk(mime, "\t\n")) return;
    recent_apps_load();
    RecentApps *r = recent_apps_find(mime, true);
    int k = 0;
    while (k < r->n && strcmp(r->id[k], id)) k++;
    if (k == r->n && r->n < RECENT_APPS) r->n++;
    if (k == RECENT_APPS) k = RECENT_APPS - 1; // full: the oldest drops off
    memmove(r->id[1], r->id[0], sizeof r->id[0] * (size_t)k);
    snprintf(r->id[0], sizeof r->id[0], "%s", id);
    recent_apps_save();
}

// The installed apps recently used for this type, newest first.
static int recent_apps_for(const char *mime, DesktopApp **out, int max) {
    recent_apps_load();
    apps_load();
    RecentApps *r = recent_apps_find(mime, false);
    int n = 0;
    for (int k = 0; r && k < r->n && n < max; k++) {
        DesktopApp *a = app_by_id(r->id[k]);
        if (a) out[n++] = a;
    }
    return n;
}

static void spawn_terminal(const char *dir, char *const cmd[]); // (app.c)

// Launch an app with files, expanding the Exec field codes.
static bool app_launch(const DesktopApp *a, char **files, int nfiles) {
    char *argv[256];
    int argc = 0;
    char buf[4096];
    snprintf(buf, sizeof buf, "%s", a->exec);
    char *uris[64];
    int nuri = 0;
    for (int i = 0; i < nfiles && i < 64; i++) {
        if (strstr(files[i], "://")) { uris[nuri++] = strdup(files[i]); continue; } // already a URL (a web link)
        char enc[PATH_MAX * 3];
        url_encode_path(files[i], enc, sizeof enc);
        uris[nuri] = xmalloc(strlen(enc) + 8);
        sprintf(uris[nuri++], "file://%s", enc);
    }
    // tokenize with double quotes and backslash escapes
    char *p = buf;
    char *tokens[256];
    int nt = 0;
    while (*p && nt < 255) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char *start = p, *w = p;
        bool q = false;
        while (*p && (q || (*p != ' ' && *p != '\t'))) {
            if (*p == '"') { q = !q; p++; continue; }
            if (*p == '\\' && p[1]) { p++; }
            *w++ = *p++;
        }
        if (*p) p++;
        *w = 0;
        tokens[nt++] = start;
    }
    bool used = false;
    for (int i = 0; i < nt && argc < 250; i++) {
        char *t = tokens[i];
        if (!strcmp(t, "%f") || !strcmp(t, "%u")) {
            if (nfiles) argv[argc++] = !strcmp(t, "%u") ? uris[0] : files[0];
            used = true;
        } else if (!strcmp(t, "%F") || !strcmp(t, "%U")) {
            for (int k = 0; k < nfiles && argc < 250; k++) argv[argc++] = !strcmp(t, "%U") ? uris[k] : files[k];
            used = true;
        } else if (!strcmp(t, "%i")) {
            if (a->icon[0] && argc < 249) { argv[argc++] = "--icon"; argv[argc++] = a->icon; }
        } else if (!strcmp(t, "%c")) {
            argv[argc++] = a->name;
        } else if (!strcmp(t, "%k")) {
            argv[argc++] = a->path;
        } else if (t[0] == '%' && t[1] && !t[2]) {
            // %d %D %n %N %v %m: deprecated, dropped
        } else {
            // "%%" -> "%"
            char *pp;
            while ((pp = strstr(t, "%%"))) memmove(pp, pp + 1, strlen(pp));
            argv[argc++] = t;
        }
    }
    // one folder: the app starts in it (terminals, editors opening a project); one without file codes (a plain
    // terminal) takes no argument then - it would read the folder as a command or a file
    struct stat st;
    const char *dir = nfiles == 1 && !strstr(files[0], "://") && stat(files[0], &st) == 0 && S_ISDIR(st.st_mode) ? files[0] : NULL;
    if (!used && !dir) // app without file codes: append the files
        for (int k = 0; k < nfiles && argc < 250; k++) argv[argc++] = files[k];
    argv[argc] = NULL;
    bool ok = false;
    if (argc && a->terminal) { // a console program (vim, htop...): in a terminal window
        spawn_terminal(dir, argv);
        ok = true;
    } else if (argc) {
        pid_t pid;
        posix_spawn_file_actions_t fa;
        posix_spawn_file_actions_init(&fa);
        if (dir) posix_spawn_file_actions_addchdir_np(&fa, dir);
        ok = posix_spawnp(&pid, argv[0], &fa, spawn_attr(), argv, environ) == 0;
        posix_spawn_file_actions_destroy(&fa);
    }
    for (int i = 0; i < nuri; i++) free(uris[i]);
    return ok;
}

// Set (id) or remove (NULL) "mime=" in a mimeapps.list's [Default Applications]. only_if_listed: leave the file
// alone unless it already names this type there (desktop-specific files). Written to a temp file, then renamed.
static bool mimeapps_edit(const char *path, const char *mime, const char *id, bool only_if_listed) {
    FILE *f = fopen(path, "r");
    if (!f && only_if_listed) return false;
    char *out = NULL;
    size_t olen = 0;
    FILE *o = open_memstream(&out, &olen);
    if (!o) { if (f) fclose(f); return false; }
    char line[8192];
    size_t ml = strlen(mime);
    bool in_def = false, done = false, saw_def = false, listed = false;
    while (f && fgets(line, sizeof line, f)) {
        if (line[0] == '[') {
            if (in_def && !done && id) { fprintf(o, "%s=%s;\n", mime, id); done = true; } // end of the group: add
            in_def = !strncmp(line, "[Default Applications]", 22);
            saw_def |= in_def;
        } else if (in_def && !strncmp(line, mime, ml) && line[ml] == '=') {
            listed = true;
            if (id && !done) { fprintf(o, "%s=%s;\n", mime, id); done = true; }
            continue; // (removed, or replaced above)
        }
        fputs(line, o);
        if (line[0] && line[strlen(line) - 1] != '\n') fputc('\n', o);
    }
    if (f) fclose(f);
    if (id && !done) {
        if (!saw_def) fprintf(o, "%s[Default Applications]\n", olen || ftell(o) ? "\n" : "");
        else if (!in_def) fprintf(o, "\n[Default Applications]\n"); // (another group came last)
        fprintf(o, "%s=%s;\n", mime, id);
    }
    fclose(o);
    bool ok = true;
    if (!only_if_listed || listed) {
        char tmp[PATH_MAX + 16], dir[PATH_MAX];
        snprintf(tmp, sizeof tmp, "%s.fe-tmp", path);
        snprintf(dir, sizeof dir, "%s", path);
        char *sl = strrchr(dir, '/');
        if (sl) { *sl = 0; mkdir_p(dir, 0755); }
        FILE *w = fopen(tmp, "w");
        ok = w && fputs(out, w) >= 0;
        if (w && fclose(w) == 0 && ok) ok = rename(tmp, path) == 0;
        else { ok = false; unlink(tmp); }
    }
    free(out);
    return ok;
}

// The user's choice of default app for a type (NULL: remove ours), written where the spec says: the config home's
// mimeapps.list, and the desktop's own "<desktop>-mimeapps.list" there when it already names the type (it would win).
static bool mimeapps_set_default(const char *mime, const char *id) {
    const char *home = getenv("HOME") ? getenv("HOME") : "/";
    const char *xc = getenv("XDG_CONFIG_HOME");
    char dir[PATH_MAX], p[PATH_MAX + 64];
    if (xc && xc[0] == '/') snprintf(dir, sizeof dir, "%s", xc);
    else snprintf(dir, sizeof dir, "%s/.config", home);
    snprintf(p, sizeof p, "%s/mimeapps.list", dir);
    bool ok = mimeapps_edit(p, mime, id, false);
    const char *cur = getenv("XDG_CURRENT_DESKTOP");
    char desks[256];
    snprintf(desks, sizeof desks, "%s", cur ? cur : "");
    char *save = NULL;
    for (char *d = strtok_r(desks, ":", &save); d; d = strtok_r(NULL, ":", &save)) {
        for (char *c = d; *c; c++) *c = (char)ascii_lower((u8)*c);
        snprintf(p, sizeof p, "%s/%s-mimeapps.list", dir, d);
        mimeapps_edit(p, mime, id, true);
    }
    // our view right away: the first entry for the type is the one that counts
    for (int i = 0; i < g_ndef; i++)
        if (!strcmp(g_def_mime[i], mime)) {
            free(g_def_apps[i]);
            g_def_apps[i] = id ? xmalloc(strlen(id) + 2) : strdup("");
            if (id) sprintf(g_def_apps[i], "%s;", id);
            return ok;
        }
    if (!id) return ok;
    g_def_mime = xrealloc(g_def_mime, (size_t)(g_ndef + 1) * sizeof(char *));
    g_def_apps = xrealloc(g_def_apps, (size_t)(g_ndef + 1) * sizeof(char *));
    memmove(g_def_mime + 1, g_def_mime, (size_t)g_ndef * sizeof(char *)); // first: above the system's defaults
    memmove(g_def_apps + 1, g_def_apps, (size_t)g_ndef * sizeof(char *));
    g_def_mime[0] = strdup(mime);
    g_def_apps[0] = xmalloc(strlen(id) + 2);
    sprintf(g_def_apps[0], "%s;", id);
    g_ndef++;
    return ok;
}

static void app_set_default(const DesktopApp *a, const char *mime) {
    mimeapps_set_default(mime, a->id);
}


// --- SHA-256 (FIPS 180-4) ----------------------------------------------------

typedef struct { u32 h[8]; u64 len; u8 buf[64]; size_t n; } Sha256;

static void sha256_block(Sha256 *s, const u8 *p) {
    static const u32 K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98,
        0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
        0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8,
        0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
        0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
        0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
        0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
        0xc67178f2};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
    u32 w[64];
    for (int i = 0; i < 16; i++) w[i] = (u32)p[i * 4] << 24 | (u32)p[i * 4 + 1] << 16 | (u32)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        u32 s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        u32 s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    u32 a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 64; i++) {
        u32 t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        u32 t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
#undef ROR
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha256_init(Sha256 *s) {
    static const u32 iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, iv, sizeof iv);
    s->len = 0;
    s->n = 0;
}

static void sha256_update(Sha256 *s, const u8 *p, size_t n) {
    s->len += n;
    while (n) {
        size_t k = MIN(n, 64 - s->n);
        memcpy(s->buf + s->n, p, k);
        s->n += k;
        p += k;
        n -= k;
        if (s->n == 64) { sha256_block(s, s->buf); s->n = 0; }
    }
}

static void sha256_final(Sha256 *s, char out[65]) {
    u64 bits = s->len * 8;
    u8 pad = 0x80;
    sha256_update(s, &pad, 1);
    u8 z = 0;
    while (s->n != 56) sha256_update(s, &z, 1);
    u8 lb[8];
    for (int i = 0; i < 8; i++) lb[i] = (u8)(bits >> (56 - i * 8));
    sha256_update(s, lb, 8);
    for (int i = 0; i < 8; i++) sprintf(out + i * 8, "%08x", s->h[i]);
    out[64] = 0;
}

// --- background jobs for Properties: folder statistics and checksums ---------

typedef struct {
    char **paths;
    int n;
    _Atomic u64 size;
    _Atomic u32 files, dirs;
    _Atomic int cancel, done;
    _Atomic int refs;
} StatsJob;

static void stats_release(StatsJob *j) {
    if (atomic_fetch_sub(&j->refs, 1) != 1) return;
    strv_free(j->paths, j->n);
    free(j);
}

static void stats_walk(StatsJob *j, int dfd, const char *name, dev_t dev, char *buf) {
    if (atomic_load_explicit(&j->cancel, memory_order_relaxed)) return;
    struct statx sx;
    if (statx(dfd, name, AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT, STATX_TYPE | STATX_SIZE, &sx)) return;
    if (!S_ISDIR(sx.stx_mode)) {
        atomic_fetch_add(&j->files, 1);
        if (S_ISREG(sx.stx_mode)) atomic_fetch_add(&j->size, sx.stx_size);
        return;
    }
    atomic_fetch_add(&j->dirs, 1);
    if (makedev(sx.stx_dev_major, sx.stx_dev_minor) != dev) return;
    int fd = openat(dfd, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return;
    for (;;) {
        long nread = syscall(SYS_getdents64, fd, buf, 32 * 1024);
        if (nread <= 0) break;
        char *copy = xmalloc((size_t)nread);
        memcpy(copy, buf, (size_t)nread);
        for (long off = 0; off < nread;) {
            struct linux_dirent64_ *d = (struct linux_dirent64_ *)(copy + off);
            off += d->d_reclen;
            if (!is_dot_or_dotdot(d->d_name)) stats_walk(j, fd, d->d_name, dev, buf);
        }
        free(copy);
    }
    close(fd);
}

static void *stats_thread(void *arg) {
    StatsJob *j = arg;
    thread_background_priority();
    char *buf = xmalloc(32 * 1024);
    for (int i = 0; i < j->n && !atomic_load(&j->cancel); i++) {
        struct stat st;
        if (lstat(j->paths[i], &st)) continue;
        stats_walk(j, AT_FDCWD, j->paths[i], st.st_dev, buf);
    }
    free(buf);
    atomic_store(&j->done, 1);
    main_wake();
    stats_release(j);
    return NULL;
}

static StatsJob *stats_start(char **paths, int n) {
    StatsJob *j = xcalloc(1, sizeof *j);
    j->paths = strv_dup(paths, n);
    j->n = n;
    atomic_init(&j->refs, 2); // UI + thread
    pthread_t t;
    pthread_create(&t, NULL, stats_thread, j);
    pthread_setname_np(t, "fe-stats");
    pthread_detach(t);
    return j;
}

// Properties > Media: an image's, a video's, a song's or a PDF's details. stb_image / nanosvg read an image's size
// from the file; ffprobe (when installed) the rest of images, videos and audio (one call: size, length, codecs, rate,
// tags); pdfinfo a PDF's pages. The tools only run when allowed (not in tests: stand-ins).
typedef struct {
    char path[PATH_MAX];
    const char *ffprobe, *pdfinfo; // NULL: don't run it
    bool pdf;
    // the results, written by the worker before done (the UI reads them only after)
    int w, h, channels, sample_rate, pages;
    double duration, fps;
    i64 bit_rate;
    char vcodec[24], acodec[24], title[128], artist[128], album[128], author[128];
    // a photo's EXIF: when it was taken (local time), camera, lens, exposure, where
    i64 taken;
    char camera[96], lens[96], exposure[80];
    bool has_gps;
    double lat, lon;
    _Atomic int done;
    _Atomic int refs;
} MediaJob;

static void media_release(MediaJob *j) {
    if (atomic_fetch_sub(&j->refs, 1) == 1) free(j);
}

static void media_str(char *dst, size_t cap, const char *v) {
    snprintf(dst, cap, "%s", v);
    size_t n = strlen(dst);
    while (n && (dst[n - 1] == '\n' || dst[n - 1] == ' ')) dst[--n] = 0;
}

// ffprobe's "default" output: [STREAM] ... [/STREAM] blocks, then [FORMAT] with TAG:name=value lines.
static void media_parse_ffprobe(MediaJob *j, char *out) {
    char type[16] = "", codec[24] = "";
    int w = 0, h = 0, ch = 0, sr = 0, pic = 0;
    double fps = 0;
    char *sv = NULL;
    for (char *line = strtok_r(out, "\n", &sv); line; line = strtok_r(NULL, "\n", &sv)) {
        char *eq = strchr(line, '=');
        if (!strcmp(line, "[STREAM]")) { type[0] = codec[0] = 0; w = h = ch = sr = pic = 0; fps = 0; continue; }
        if (!strcmp(line, "[/STREAM]")) {
            if (!strcmp(type, "video") && !pic && !j->vcodec[0]) { // (a song's cover picture isn't the video)
                snprintf(j->vcodec, sizeof j->vcodec, "%s", codec);
                if (w > 0 && h > 0) j->w = w, j->h = h;
                j->fps = fps;
            } else if (!strcmp(type, "audio") && !j->acodec[0]) {
                snprintf(j->acodec, sizeof j->acodec, "%s", codec);
                j->channels = ch, j->sample_rate = sr;
            }
            continue;
        }
        if (!eq) continue;
        *eq = 0;
        const char *k = line, *v = eq + 1;
        if (!strcmp(k, "codec_type")) snprintf(type, sizeof type, "%s", v);
        else if (!strcmp(k, "codec_name")) snprintf(codec, sizeof codec, "%s", v);
        else if (!strcmp(k, "width")) w = atoi(v);
        else if (!strcmp(k, "height")) h = atoi(v);
        else if (!strcmp(k, "channels")) ch = atoi(v);
        else if (!strcmp(k, "sample_rate")) sr = atoi(v);
        else if (!strcmp(k, "DISPOSITION:attached_pic")) pic = atoi(v);
        else if (!strcmp(k, "avg_frame_rate")) { int a = 0, b = 0; if (sscanf(v, "%d/%d", &a, &b) == 2 && a > 0 && b > 0) fps = (double)a / b; }
        else if (!strcmp(k, "duration")) j->duration = atof(v);
        else if (!strcmp(k, "bit_rate")) j->bit_rate = atoll(v);
        else if (!strcasecmp(k, "TAG:title")) media_str(j->title, sizeof j->title, v);
        else if (!strcasecmp(k, "TAG:artist")) media_str(j->artist, sizeof j->artist, v);
        else if (!strcasecmp(k, "TAG:album")) media_str(j->album, sizeof j->album, v);
    }
}

// --- a JPEG's EXIF (APP1 "Exif" -> a TIFF: IFD0, its Exif and GPS sub-IFDs). Only the tags Properties shows; every
// offset is checked against what was read. ---
typedef struct { const u8 *p; size_t n; bool le; } Tiff;

static u32 tiff_u16(const Tiff *t, size_t o) { return o + 2 > t->n ? 0 : t->le ? t->p[o] | t->p[o + 1] << 8 : t->p[o] << 8 | t->p[o + 1]; }
static u32 tiff_u32(const Tiff *t, size_t o) {
    return o + 4 > t->n ? 0 : t->le ? (u32)t->p[o] | (u32)t->p[o + 1] << 8 | (u32)t->p[o + 2] << 16 | (u32)t->p[o + 3] << 24
                                    : (u32)t->p[o] << 24 | (u32)t->p[o + 1] << 16 | (u32)t->p[o + 2] << 8 | (u32)t->p[o + 3];
}

// The entry of tag in the IFD at ifd: where its value is (inline or at its offset) and how many values; false: none.
static bool tiff_find(const Tiff *t, u32 ifd, u32 tag, u32 *type, u32 *count, size_t *at) {
    u32 n = tiff_u16(t, ifd);
    for (u32 i = 0; i < n && i < 512; i++) {
        size_t e = ifd + 2 + (size_t)i * 12;
        if (e + 12 > t->n) return false;
        if (tiff_u16(t, e) != tag) continue;
        *type = tiff_u16(t, e + 2);
        *count = tiff_u32(t, e + 4);
        static const u8 sz[13] = {0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8};
        u64 bytes = (u64)(*type < 13 ? sz[*type] : 0) * *count;
        if (!bytes || bytes > t->n) return false;
        *at = bytes <= 4 ? e + 8 : tiff_u32(t, e + 8);
        return *at + bytes <= t->n;
    }
    return false;
}

static void tiff_str(const Tiff *t, u32 ifd, u32 tag, char *out, size_t cap) {
    u32 type, count;
    size_t at;
    out[0] = 0;
    if (!tiff_find(t, ifd, tag, &type, &count, &at) || type != 2) return;
    size_t k = 0;
    for (u32 i = 0; i < count && k + 1 < cap && t->p[at + i]; i++) out[k++] = (char)t->p[at + i];
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
}

static double tiff_num(const Tiff *t, u32 ifd, u32 tag, int idx) { // SHORT / LONG / RATIONAL as a number (-1: none)
    u32 type, count;
    size_t at;
    if (!tiff_find(t, ifd, tag, &type, &count, &at) || (u32)idx >= count) return -1;
    if (type == 3) return tiff_u16(t, at + (size_t)idx * 2);
    if (type == 4) return tiff_u32(t, at + (size_t)idx * 4);
    if (type == 5 || type == 10) {
        u32 a = tiff_u32(t, at + (size_t)idx * 8), b = tiff_u32(t, at + (size_t)idx * 8 + 4);
        return b ? (type == 10 ? (double)(i32)a / (i32)b : (double)a / b) : -1;
    }
    if (type == 11) { u32 u = tiff_u32(t, at + (size_t)idx * 4); float f; memcpy(&f, &u, 4); return f; } // (some writers: FLOAT / DOUBLE)
    if (type == 12) {
        u64 hi = tiff_u32(t, at + (size_t)idx * 8 + (t->le ? 4 : 0)), lo = tiff_u32(t, at + (size_t)idx * 8 + (t->le ? 0 : 4)), u = hi << 32 | lo;
        double d;
        memcpy(&d, &u, 8);
        return d;
    }
    return -1;
}

static void media_exif_tiff(MediaJob *j, const Tiff *t) {
    u32 ifd0 = tiff_u32(t, 4);
    if (tiff_u16(t, 2) != 42 || !ifd0) return;
    char make[48], model[64];
    tiff_str(t, ifd0, 0x010F, make, sizeof make);
    tiff_str(t, ifd0, 0x0110, model, sizeof model);
    if (make[0] && strncasecmp(model, make, strlen(make)) && !(strchr(make, ' ') && !strncasecmp(model, make, (size_t)(strchr(make, ' ') - make))))
        snprintf(j->camera, sizeof j->camera, "%s %s", make, model); // ("Google" + "Pixel 8"; "Canon" + "Canon EOS R6" once)
    else snprintf(j->camera, sizeof j->camera, "%s", model);
    double v = tiff_num(t, ifd0, 0x8769, 0);
    if (v > 0) {
        u32 ex = (u32)v;
        char when[24];
        tiff_str(t, ex, 0x9003, when, sizeof when);
        if (!when[0]) tiff_str(t, ifd0, 0x0132, when, sizeof when);
        struct tm tm = {0};
        if (sscanf(when, "%d:%d:%d %d:%d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec) == 6 && tm.tm_year > 1900) {
            tm.tm_year -= 1900, tm.tm_mon -= 1, tm.tm_isdst = -1;
            j->taken = (i64)mktime(&tm); // (EXIF times are the camera's local time)
        }
        tiff_str(t, ex, 0xA434, j->lens, sizeof j->lens);
        double f = tiff_num(t, ex, 0x829D, 0), et = tiff_num(t, ex, 0x829A, 0), iso = tiff_num(t, ex, 0x8827, 0), fl = tiff_num(t, ex, 0x920A, 0);
        size_t o = 0;
        const char *sep = " \xC2\xB7 ";
        if (f > 0) o += (size_t)snprintf(j->exposure + o, sizeof j->exposure - o, "f/%.3g", f);
        if (et > 0 && o < sizeof j->exposure) {
            if (et < 1) o += (size_t)snprintf(j->exposure + o, sizeof j->exposure - o, "%s1/%.0f s", o ? sep : "", 1 / et);
            else o += (size_t)snprintf(j->exposure + o, sizeof j->exposure - o, "%s%.3g s", o ? sep : "", et);
        }
        if (iso > 0 && o < sizeof j->exposure) o += (size_t)snprintf(j->exposure + o, sizeof j->exposure - o, "%sISO %.0f", o ? sep : "", iso);
        if (fl > 0 && o < sizeof j->exposure) snprintf(j->exposure + o, sizeof j->exposure - o, "%s%.3g mm", o ? sep : "", fl);
    }
    v = tiff_num(t, ifd0, 0x8825, 0);
    if (v > 0) {
        u32 g = (u32)v;
        char ns[4], ew[4];
        tiff_str(t, g, 1, ns, sizeof ns);
        tiff_str(t, g, 3, ew, sizeof ew);
        double la[3], lo[3];
        bool ok = ns[0] && ew[0];
        for (int i = 0; i < 3 && ok; i++) ok = (la[i] = tiff_num(t, g, 2, i)) >= 0 && (lo[i] = tiff_num(t, g, 4, i)) >= 0;
        if (ok) {
            j->lat = (la[0] + la[1] / 60 + la[2] / 3600) * (ns[0] == 'S' ? -1 : 1);
            j->lon = (lo[0] + lo[1] / 60 + lo[2] / 3600) * (ew[0] == 'W' ? -1 : 1);
            j->has_gps = fabs(j->lat) <= 90 && fabs(j->lon) <= 180;
        }
    }
}

static void media_exif(MediaJob *j) {
    int fd = open(j->path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    size_t cap = 128 << 10; // (EXIF sits in the first 64 KB: APP1's size is 16 bits)
    u8 *b = xmalloc(cap);
    ssize_t n = pread(fd, b, cap, 0);
    close(fd);
    for (size_t o = 2; n > 4 && b[0] == 0xFF && b[1] == 0xD8 && o + 4 <= (size_t)n && b[o] == 0xFF;) {
        u8 mk = b[o + 1];
        size_t len = (size_t)b[o + 2] << 8 | b[o + 3];
        if (mk == 0xDA || mk == 0xD9 || len < 2) break; // (the picture data: no headers after it)
        if (mk == 0xE1 && len >= 8 && o + 2 + len <= (size_t)n && !memcmp(b + o + 4, "Exif\0\0", 6)) {
            Tiff t = {b + o + 10, len - 8, b[o + 10] == 'I'};
            media_exif_tiff(j, &t);
            break;
        }
        o += 2 + len;
    }
    free(b);
}

static void *media_thread(void *arg) {
    MediaJob *j = arg;
    thread_background_priority();
    size_t cap = 16384;
    char *out = xmalloc(cap), *sv = NULL;
    if (j->pdf) {
        char *argv[] = {(char *)j->pdfinfo, j->path, NULL};
        if (j->pdfinfo && run_capture(argv, out, cap) == 0)
            for (char *line = strtok_r(out, "\n", &sv); line; line = strtok_r(NULL, "\n", &sv)) {
                char *c = strchr(line, ':');
                if (!c) continue;
                *c++ = 0;
                while (*c == ' ') c++;
                if (!strcmp(line, "Pages")) j->pages = atoi(c);
                else if (!strcmp(line, "Title")) media_str(j->title, sizeof j->title, c);
                else if (!strcmp(line, "Author")) media_str(j->author, sizeof j->author, c);
            }
    } else {
        int n = 0;
        char ext[24];
        path_ext_lower(j->path, ext, sizeof ext);
        if (ext_in(ext, STB_EXTS)) stbi_info(j->path, &j->w, &j->h, &n);
        if (!strcmp(ext, "jpg") || !strcmp(ext, "jpeg") || !strcmp(ext, "jpe")) media_exif(j);
        else if (!strcmp(ext, "svg")) free(svg_preview_pixels(j->path, 16, &n, &n, &j->w, &j->h));
        if (j->w <= 0 && j->ffprobe) {
            char *argv[] = {(char *)j->ffprobe, "-v", "error", "-show_entries",
                            "format=duration,bit_rate:format_tags=title,artist,album:stream=codec_type,codec_name,width,height,"
                            "avg_frame_rate,channels,sample_rate:stream_disposition=attached_pic",
                            "-of", "default", j->path, NULL};
            if (run_capture(argv, out, cap) == 0) media_parse_ffprobe(j, out);
        }
    }
    free(out);
    if (j->w <= 0 || j->h <= 0) j->w = j->h = 0;
    atomic_store(&j->done, 1);
    main_wake();
    media_release(j);
    return NULL;
}

static MediaJob *media_start(const char *path, bool pdf, const char *ffprobe, const char *pdfinfo) {
    MediaJob *j = xcalloc(1, sizeof *j);
    snprintf(j->path, sizeof j->path, "%s", path);
    j->pdf = pdf;
    j->ffprobe = ffprobe;
    j->pdfinfo = pdfinfo;
    atomic_init(&j->refs, 2); // UI + thread
    pthread_t t;
    pthread_create(&t, NULL, media_thread, j);
    pthread_setname_np(t, "fe-media");
    pthread_detach(t);
    return j;
}

// Properties > Archive: what an archive holds, counted on a worker (every entry's header is read; for a compressed
// tar that means decompressing all of it, so the counts show as they grow and closing Properties stops it).
typedef struct {
    char path[PATH_MAX];
    _Atomic u64 size; // unpacked
    _Atomic u32 files, dirs;
    _Atomic int cancel, done, failed;
    _Atomic int refs;
} ArcInfoJob;

static void arcinfo_release(ArcInfoJob *j) {
    if (atomic_fetch_sub(&j->refs, 1) == 1) free(j);
}

static void *arcinfo_thread(void *arg) {
    ArcInfoJob *j = arg;
    thread_background_priority();
    struct archive *a = arc_open(j->path);
    if (!a) atomic_store(&j->failed, 1);
    else {
        locale_t oloc = arc_utf8_begin();
        struct archive_entry *ae;
        int r;
        u32 tick = 0;
        while ((r = arc_next(a, &ae)) == ARCHIVE_OK && !atomic_load_explicit(&j->cancel, memory_order_relaxed)) {
            if (archive_entry_filetype(ae) == AE_IFDIR) atomic_fetch_add(&j->dirs, 1);
            else {
                atomic_fetch_add(&j->files, 1);
                if (archive_entry_size_is_set(ae) && archive_entry_size(ae) > 0) atomic_fetch_add(&j->size, (u64)archive_entry_size(ae));
            }
            if (!(++tick & 1023)) main_wake(); // (a redraw now and then while it counts)
        }
        if (r != ARCHIVE_EOF && !atomic_load(&j->cancel) && !atomic_load(&j->files) && !atomic_load(&j->dirs)) atomic_store(&j->failed, 1);
        arc_utf8_end(oloc);
        archive_read_free(a);
    }
    atomic_store(&j->done, 1);
    main_wake();
    arcinfo_release(j);
    return NULL;
}

static ArcInfoJob *arcinfo_start(const char *path) {
    ArcInfoJob *j = xcalloc(1, sizeof *j);
    snprintf(j->path, sizeof j->path, "%s", path);
    atomic_init(&j->refs, 2); // UI + thread
    pthread_t t;
    pthread_create(&t, NULL, arcinfo_thread, j);
    pthread_setname_np(t, "fe-arcinfo");
    pthread_detach(t);
    return j;
}

typedef struct {
    char path[PATH_MAX];
    char md5[33], sha256[65];
    _Atomic int cancel, done;
    _Atomic u64 progress, total;
    _Atomic int refs;
} SumJob;

static void sum_release(SumJob *j) {
    if (atomic_fetch_sub(&j->refs, 1) == 1) free(j);
}

static void *sum_thread(void *arg) {
    SumJob *j = arg;
    thread_background_priority();
    int fd = open(j->path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        struct stat st;
        fstat(fd, &st);
        atomic_store(&j->total, (u64)st.st_size);
        Sha256 sh;
        sha256_init(&sh);
        // MD5 needs the whole message in our tiny implementation: only for files up to 256 MB
        bool do_md5 = st.st_size <= (256ll << 20);
        u8 *all = do_md5 ? malloc((size_t)MAX(st.st_size, 1)) : NULL;
        size_t got = 0;
        u8 *buf = xmalloc(1 << 20);
        for (;;) {
            if (atomic_load(&j->cancel)) break;
            ssize_t n = read(fd, buf, 1 << 20);
            if (n <= 0) break;
            sha256_update(&sh, buf, (size_t)n);
            if (all && got + (size_t)n <= (size_t)st.st_size) { memcpy(all + got, buf, (size_t)n); got += (size_t)n; }
            atomic_fetch_add(&j->progress, (u64)n);
        }
        free(buf);
        close(fd);
        if (!atomic_load(&j->cancel)) {
            sha256_final(&sh, j->sha256);
            if (all) md5_hex(all, got, j->md5);
            else snprintf(j->md5, sizeof j->md5, "(file too large)");
        }
        free(all);
    } else {
        snprintf(j->sha256, sizeof j->sha256, "%s", strerror(errno));
    }
    atomic_store(&j->done, 1);
    main_wake();
    sum_release(j);
    return NULL;
}

static SumJob *sum_start(const char *path) {
    SumJob *j = xcalloc(1, sizeof *j);
    snprintf(j->path, sizeof j->path, "%s", path);
    atomic_init(&j->refs, 2);
    pthread_t t;
    pthread_create(&t, NULL, sum_thread, j);
    pthread_setname_np(t, "fe-sha256");
    pthread_detach(t);
    return j;
}

// --- hash columns (CRC32 / SHA-256 of the files on screen) ------------------
// Asked for by the list's drawing, row by row, for regular local files; one thread reads them (newest request first,
// so what's on screen now goes before what was scrolled past) and posts the result back. Results are kept by path,
// size and modification time (a set-associative cache), so scrolling back or returning to a folder costs nothing.

#define HC_SETS 2048
#define HC_WAYS 4
#define HC_MAX_SIZE (1ull << 30) // bigger files aren't read (a column isn't worth minutes of disk)
enum { HC_PENDING, HC_DONE, HC_FAILED, HC_TOO_BIG };

typedef struct { char *path; i64 mtime; u64 size; u64 used; u32 crc; char sha[65]; u8 st; } HashEnt;
typedef struct { char *path; i64 mtime; u64 size; u32 crc; char sha[65]; bool ok; } HashReq;

static HashEnt g_hc[HC_SETS][HC_WAYS]; // main thread only
static u64 g_hc_tick;
static bool g_hash_redraw; // a result came in (the frame loop redraws)
static struct {
    pthread_mutex_t mtx;
    pthread_cond_t cv;
    HashReq *q[256]; // a stack: the newest first
    int n;
    bool started;
} g_hq = {.mtx = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER};

static u32 g_crc_table[256];

static u32 crc32_update(u32 crc, const u8 *p, size_t n) {
    if (!g_crc_table[1])
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            g_crc_table[i] = c;
        }
    crc = ~crc;
    while (n--) crc = g_crc_table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

static HashEnt *hash_set(const char *path) {
    u64 h = 1469598103934665603ull;
    for (const char *c = path; *c; c++) h = (h ^ (u8)*c) * 1099511628211ull;
    return g_hc[h % HC_SETS];
}

// A result (dropped: never read, forget it so it's asked for again if it's still on screen).
static void hash_result(HashReq *r, bool dropped) {
    HashEnt *set = hash_set(r->path);
    for (int k = 0; k < HC_WAYS; k++) {
        HashEnt *e = &set[k];
        if (!e->path || strcmp(e->path, r->path) || e->mtime != r->mtime || e->size != r->size || e->st != HC_PENDING) continue;
        if (dropped) {
            free(e->path);
            *e = (HashEnt){0};
        } else {
            e->st = r->ok ? HC_DONE : HC_FAILED;
            e->crc = r->crc;
            memcpy(e->sha, r->sha, sizeof e->sha);
            g_hash_redraw = true;
        }
    }
    free(r->path);
    free(r);
}

static void hash_done_cb(void *arg) { hash_result(arg, false); }
static void hash_drop_cb(void *arg) { hash_result(arg, true); }

static void *hash_thread(void *arg) {
    (void)arg;
    thread_background_priority();
    u8 *buf = xmalloc(1 << 20);
    for (;;) {
        pthread_mutex_lock(&g_hq.mtx);
        while (!g_hq.n) pthread_cond_wait(&g_hq.cv, &g_hq.mtx);
        HashReq *r = g_hq.q[--g_hq.n];
        pthread_mutex_unlock(&g_hq.mtx);
        int fd = open(r->path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
        struct stat st;
        if (fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) { // (never a fifo or a device that would block)
            Sha256 sh;
            sha256_init(&sh);
            u32 crc = 0;
            ssize_t n;
            while ((n = read(fd, buf, 1 << 20)) > 0) {
                sha256_update(&sh, buf, (size_t)n);
                crc = crc32_update(crc, buf, (size_t)n);
            }
            if (n == 0) {
                sha256_final(&sh, r->sha);
                r->crc = crc;
                r->ok = true;
            }
        }
        if (fd >= 0) close(fd);
        main_post(hash_done_cb, r);
    }
    return NULL;
}

// The hashes of a regular file (path, its size and mtime from the listing), asked for when unknown: st is HC_PENDING
// while it's being read, HC_DONE, HC_FAILED (unreadable) or HC_TOO_BIG.
static const HashEnt *hash_get(const char *path, i64 mtime, u64 size) {
    HashEnt *set = hash_set(path), *old = &set[0];
    g_hc_tick++;
    for (int k = 0; k < HC_WAYS; k++) {
        HashEnt *e = &set[k];
        if (e->path && !strcmp(e->path, path) && e->mtime == mtime && e->size == size) {
            e->used = g_hc_tick;
            return e;
        }
        if (!e->path || e->used < old->used) old = e;
    }
    free(old->path); // the least recently drawn of the set makes room
    *old = (HashEnt){.path = strdup(path), .mtime = mtime, .size = size, .used = g_hc_tick, .st = size > HC_MAX_SIZE ? HC_TOO_BIG : HC_PENDING};
    if (old->st == HC_TOO_BIG) return old;
    HashReq *r = xcalloc(1, sizeof *r);
    *r = (HashReq){.path = strdup(path), .mtime = mtime, .size = size};
    pthread_mutex_lock(&g_hq.mtx);
    if (g_hq.n == (int)ARRAY_COUNT(g_hq.q)) { // full: forget the oldest request (scrolled past long ago; asked again if seen)
        HashReq *gone = g_hq.q[0];
        memmove(g_hq.q, g_hq.q + 1, (size_t)(g_hq.n - 1) * sizeof g_hq.q[0]);
        g_hq.n--;
        main_post(hash_drop_cb, gone);
    }
    g_hq.q[g_hq.n++] = r;
    if (!g_hq.started) {
        g_hq.started = true;
        pthread_t t;
        pthread_create(&t, NULL, hash_thread, NULL);
        pthread_setname_np(t, "fe-hash");
        pthread_detach(t);
    }
    pthread_cond_signal(&g_hq.cv);
    pthread_mutex_unlock(&g_hq.mtx);
    return old;
}
