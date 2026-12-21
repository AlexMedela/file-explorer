// Local share roots, not client mounts. Scanned on a worker (app.c: local_shares_tick), looked up while drawing,
// so a lookup is string compares only. Configuration indicates a configured share; it does not prove the server
// is running.
enum { LOCAL_SHARE_SMB = 1, LOCAL_SHARE_NFS = 2, LOCAL_SHARE_OTHER = 4 };
enum { SHARE_PROTOCOL_OTHER, SHARE_PROTOCOL_SMB, SHARE_PROTOCOL_SSH, SHARE_PROTOCOL_FTP, SHARE_PROTOCOL_NFS, SHARE_PROTOCOL_RCLONE, SHARE_PROTOCOL_WEBDAV };
typedef struct {
    char paths[512][PATH_MAX]; unsigned kinds[512]; int count; // every root and alias, for the folder badges
    // The configured roots for the Network rows (indexes into paths): one per real folder, the shorter alias shown.
    short roots[64], root_real[64]; unsigned root_kinds[64]; int nroots;
} LocalShares;
static LocalShares *g_local_shares; // (main thread) the last scan; NULL until the first one is in
static u64 g_local_shares_checked;
static bool g_local_shares_busy;
static bool g_local_shares_again; // a refresh was asked while a scan ran: scan once more after it

static char *share_trim(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    return s;
}

static int share_store(LocalShares *s, const char *path, unsigned kind) { // -> its index, -1 when full
    for (int i = 0; i < s->count; i++)
        if (!strcmp(s->paths[i], path)) { s->kinds[i] |= kind; return i; }
    if (s->count >= (int)ARRAY_COUNT(s->paths)) return -1;
    strcpy(s->paths[s->count], path); s->kinds[s->count] = kind;
    return s->count++;
}

// The target of a symlink as an absolute path, lexically: relative targets are joined to the link's folder.
static bool share_link_target(const char *link, char *out, size_t cap) {
    char target[PATH_MAX];
    ssize_t n = readlink(link, target, sizeof target - 1);
    if (n < 0) return false;
    target[n] = 0;
    if (target[0] == '/') snprintf(out, cap, "%s", target);
    else {
        char dir[PATH_MAX];
        snprintf(dir, sizeof dir, "%s", link);
        char *slash = strrchr(dir, '/');
        if (slash) *slash = 0; else snprintf(dir, sizeof dir, ".");
        snprintf(out, cap, "%s/%s", dir, target);
    }
    path_normalize(out);
    return true;
}

// A root reached through a symlink whose target is the root's prefix: /mnt -> /var/mnt makes /var/mnt/ha-backups
// visible as /mnt/ha-backups too. Scans the system symlinks and the root's last two parent folders.
static void share_add_links_in(LocalShares *s, const char *dir, const char *root, unsigned kind) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' && (!e->d_name[1] || (e->d_name[1] == '.' && !e->d_name[2]))) continue;
        if (e->d_type != DT_LNK && e->d_type != DT_UNKNOWN) continue;
        char link[PATH_MAX], target[PATH_MAX];
        path_join(link, sizeof link, dir, e->d_name);
        struct stat st;
        if (lstat(link, &st) || !S_ISLNK(st.st_mode) || !share_link_target(link, target, sizeof target)) continue;
        size_t n = strlen(target);
        const char *suffix;
        if (n == 1 && target[0] == '/') suffix = root;
        else if (!strncmp(root, target, n) && (root[n] == 0 || root[n] == '/')) suffix = root + n;
        else continue;
        char alias[PATH_MAX];
        int len = snprintf(alias, sizeof alias, "%s%s", link, suffix);
        if (len > 0 && len < (int)sizeof alias) share_store(s, alias, kind);
    }
    closedir(d);
}

// All filesystem work stays on the scanner worker: the configured root, its real path, and aliases through
// symlinked parent folders are stored, so local_share_kind() only compares strings while drawing.
static void share_add_aliases(LocalShares *s, const char *root, unsigned kind) {
    char resolved[PATH_MAX];
    const char *real = root;
    if (realpath(root, resolved)) {
        real = resolved;
        if (strcmp(resolved, root)) share_store(s, resolved, kind);
    }
    share_add_links_in(s, "/", real, kind); // the system-wide links cover the usual roots (/mnt -> var/mnt)
    char parent[PATH_MAX];
    snprintf(parent, sizeof parent, "%s", real);
    for (int i = 0; i < 2; i++) {
        char *slash = strrchr(parent, '/');
        if (!slash || slash == parent) break;
        *slash = 0;
        share_add_links_in(s, parent, real, kind);
    }
}

// (worker) A root configured twice through different aliases (/mnt/x and /var/mnt/x, SMB and NFS) is one row.
static void share_root_add(LocalShares *s, int at, unsigned kind) {
    if (at < 0) return;
    char resolved[PATH_MAX];
    int real = realpath(s->paths[at], resolved) ? share_store(s, resolved, kind) : at;
    if (real < 0) real = at;
    for (int i = 0; i < s->nroots; i++)
        if (s->root_real[i] == real) {
            s->root_kinds[i] |= kind;
            if (strlen(s->paths[at]) < strlen(s->paths[s->roots[i]])) s->roots[i] = (short)at;
            return;
        }
    if (s->nroots >= (int)ARRAY_COUNT(s->roots)) return;
    s->roots[s->nroots] = (short)at;
    s->root_real[s->nroots] = (short)real;
    s->root_kinds[s->nroots++] = kind;
}

// Quoted paths and the octal escapes used by exports/etab are supported.
static void share_add(LocalShares *s, const char *value, unsigned kind) {
    char path[PATH_MAX]; size_t n = 0;
    char quote = (*value == '"' || *value == '\'') ? *value++ : 0;
    while (*value && (!quote || *value != quote) && n + 1 < sizeof path) {
        if (*value == '\\' && value[1] >= '0' && value[1] <= '7' &&
            value[2] >= '0' && value[2] <= '7' && value[3] >= '0' && value[3] <= '7') {
            path[n++] = (char)((value[1] - '0') * 64 + (value[2] - '0') * 8 + value[3] - '0');
            value += 4;
        } else path[n++] = *value++;
    }
    path[n] = 0;
    while (n > 1 && path[n - 1] == '/') path[--n] = 0;
    // Dynamic Samba substitutions cannot identify one fixed local directory.
    if (path[0] != '/' || strchr(path, '%') || strchr(path, '$') || !n) return;
    bool knows_kind = false;
    for (int i = 0; i < s->count; i++)
        if (!strcmp(s->paths[i], path)) { knows_kind = (s->kinds[i] & kind) != 0; break; }
    share_root_add(s, share_store(s, path, kind), kind);
    if (!knows_kind) share_add_aliases(s, path, kind);
}

enum { SHARE_SAMBA, SHARE_USER, SHARE_NFS, SHARE_APACHE };
static void shares_read_dir_at(LocalShares *s, const char *dir, int kind, const char *suffix, const char *root);
static void shares_read_at(LocalShares *s, const char *file, int kind, int depth, const char *root) {
    if (depth > 8) return;
    FILE *f = fopen(file, "re");
    if (!f) return;
    char line[8192], section[256] = "", pending[PATH_MAX] = "";
    bool dav = false;
    while (fgets(line, sizeof line, f)) {
        char *p = share_trim(line);
        if (!*p || *p == '#' || *p == ';') continue;
        if (kind == SHARE_NFS) {
            char *end = p;
            if (*end == '"') { end++; while (*end && *end != '"') end++; if (*end) end++; }
            else while (*end && !isspace((unsigned char)*end)) end++;
            if (!*end) continue; // an export needs a client/options field
            *end = 0; share_add(s, p, LOCAL_SHARE_NFS);
        } else if (kind == SHARE_APACHE) {
            if (!strncasecmp(p, "<Directory ", 11)) {
                char *end = strrchr(p, '>'); if (end) *end = 0;
                snprintf(pending, sizeof pending, "%s", share_trim(p + 11)); dav = false;
            } else if (!strncasecmp(p, "Dav ", 4)) {
                char *v = share_trim(p + 4); dav = !strcasecmp(v, "On");
            } else if (!strcasecmp(p, "</Directory>")) {
                if (dav && !strpbrk(pending, "*?")) share_add(s, pending, LOCAL_SHARE_OTHER);
                pending[0] = 0; dav = false;
            }
        } else {
            if (*p == '[') { snprintf(section, sizeof section, "%s", p); continue; }
            char *eq = strchr(p, '='); if (!eq) continue;
            *eq++ = 0; char *key = share_trim(p), *v = share_trim(eq);
            if (kind == SHARE_SAMBA && !strcasecmp(key, "include") && *v == '/' && !strchr(v, '%')) {
                char included[PATH_MAX];
                snprintf(included, sizeof included, "%s%s", root, v);
                shares_read_at(s, included, kind, depth + 1, root);
            }
            if (kind == SHARE_SAMBA && !strcasecmp(key, "usershare path") && *v == '/') {
                // The directory is scanned after the main configuration below.
                char configured[PATH_MAX];
                snprintf(configured, sizeof configured, "%s%s", root, v);
                shares_read_dir_at(s, configured, SHARE_USER, "", root);
            }
            if (!strcasecmp(key, "path") && (kind == SHARE_USER ||
                (section[0] && strcasecmp(section, "[global]") && strcasecmp(section, "[printers]") && strcasecmp(section, "[print$]"))))
                share_add(s, v, LOCAL_SHARE_SMB);
        }
    }
    fclose(f);
}

static void shares_read_dir_at(LocalShares *s, const char *dir, int kind, const char *suffix, const char *root) {
    DIR *d = opendir(dir); if (!d) return;
    struct dirent *e; int files = 0;
    while ((e = readdir(d)) && files < 512) {
        if (e->d_name[0] == '.') continue;
        size_t n = strlen(e->d_name), z = strlen(suffix);
        if (n < z || strcmp(e->d_name + n - z, suffix)) continue;
        char path[PATH_MAX]; path_join(path, sizeof path, dir, e->d_name);
        struct stat st;
        if (!stat(path, &st) && S_ISREG(st.st_mode)) { shares_read_at(s, path, kind, 0, root); files++; }
    }
    closedir(d);
}

static unsigned local_share_kind(const LocalShares *s, const char *path) {
    if (!s || !path || path[0] != '/') return 0;
    for (int i = 0; i < s->count; i++)
        if (path_identity_matches(path, s->paths[i], true)) return s->kinds[i];
    return 0;
}

static bool local_share_contains(const LocalShares *s, const char *path) {
    return local_share_kind(s, path) != 0;
}

static void shares_read(LocalShares *s, const char *file, int kind, int depth) {
    shares_read_at(s, file, kind, depth, "");
}

static void shares_scan_root(LocalShares *s, const char *root) {
    static const struct { const char *path; int kind; const char *suffix; } sources[] = {
        {"/etc/samba/smb.conf", SHARE_SAMBA, NULL},
        {"/var/lib/samba/usershares", SHARE_USER, ""},
        {"/etc/exports", SHARE_NFS, NULL},
        {"/etc/exports.d", SHARE_NFS, ".exports"},
        {"/var/lib/nfs/etab", SHARE_NFS, NULL},
        {"/etc/httpd/conf/httpd.conf", SHARE_APACHE, NULL},
        {"/etc/httpd/conf.d", SHARE_APACHE, ".conf"},
        {"/etc/apache2/sites-enabled", SHARE_APACHE, ".conf"},
        {"/etc/apache2/conf-enabled", SHARE_APACHE, ".conf"},
    };
    for (size_t i = 0; i < ARRAY_COUNT(sources); i++) {
        char path[PATH_MAX]; snprintf(path, sizeof path, "%s%s", root, sources[i].path);
        if (sources[i].suffix) shares_read_dir_at(s, path, sources[i].kind, sources[i].suffix, root);
        else shares_read_at(s, path, sources[i].kind, 0, root);
    }
}

// (worker) Every configured share root and its symlinked aliases; drawing only compares strings.
static void local_shares_scan(LocalShares *s) {
    s->count = s->nroots = 0;
    shares_scan_root(s, "");
    // Distrobox exposes host configuration here. Share paths themselves
    // remain host paths (the user's home is shared with the container).
    if (!access("/run/host/etc", F_OK)) shares_scan_root(s, "/run/host");
}
