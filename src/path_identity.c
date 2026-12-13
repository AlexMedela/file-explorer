// path_identity.c - worker-resolved aliases for non-blocking path classification

enum { PATH_IDENTITY_CAP = 1024 };
typedef struct {
    char *path, *real;
    u64 used;
} PathIdentity;
static struct {
    pthread_mutex_t mtx;
    PathIdentity v[PATH_IDENTITY_CAP];
    size_t count;
    u64 clock;
} g_path_identity = {.mtx = PTHREAD_MUTEX_INITIALIZER};

static size_t path_identity_len(const char *path) {
    size_t n = strlen(path);
    while (n > 1 && path[n - 1] == '/') n--;
    return n;
}

static bool path_identity_same(const char *a, const char *b) {
    size_t an = path_identity_len(a), bn = path_identity_len(b);
    return an == bn && !strncmp(a, b, an);
}

static void path_identity_remove(const char *path) {
    size_t path_len = path_identity_len(path);
    pthread_mutex_lock(&g_path_identity.mtx);
    for (size_t i = 0; i < g_path_identity.count;) {
        PathIdentity *p = &g_path_identity.v[i];
        size_t cached_len = path_identity_len(p->path);
        bool same = cached_len == path_len && !strncmp(p->path, path, path_len);
        bool descendant = cached_len > path_len && !strncmp(p->path, path, path_len)
                       && (path_len == 1 ? p->path[0] == '/' : p->path[path_len] == '/');
        if (!same && !descendant) { i++; continue; }
        free(p->path);
        free(p->real);
        g_path_identity.count--;
        *p = g_path_identity.v[g_path_identity.count];
        g_path_identity.v[g_path_identity.count] = (PathIdentity){0};
    }
    pthread_mutex_unlock(&g_path_identity.mtx);
}

// True when a cached ancestor already maps this visible path to the freshly resolved identity.
static bool path_identity_redundant(const char *path, const char *real) {
    size_t path_len = path_identity_len(path);
    pthread_mutex_lock(&g_path_identity.mtx);
    bool redundant = false;
    for (size_t i = 0; i < g_path_identity.count; i++) {
        PathIdentity *p = &g_path_identity.v[i];
        if (!p->path) continue;
        size_t n = path_identity_len(p->path);
        if (n >= path_len || strncmp(path, p->path, n) || path[n] != '/') continue;
        size_t rn = strlen(p->real), suffix = strlen(path + n);
        if (rn + suffix == strlen(real) && !strncmp(p->real, real, rn) &&
            !strcmp(path + n, real + rn)) {
            p->used = ++g_path_identity.clock;
            redundant = true;
            break;
        }
    }
    pthread_mutex_unlock(&g_path_identity.mtx);
    return redundant;
}

static void path_identity_store(const char *path, const char *real) {
    pthread_mutex_lock(&g_path_identity.mtx);
    int slot = -1;
    for (size_t i = 0; i < g_path_identity.count; i++) {
        if (!strcmp(g_path_identity.v[i].path, path)) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        if (g_path_identity.count < PATH_IDENTITY_CAP) {
            slot = (int)g_path_identity.count++;
        } else {
            slot = 0;
            for (int i = 1; i < PATH_IDENTITY_CAP; i++)
                if (g_path_identity.v[i].used < g_path_identity.v[slot].used) slot = i;
        }
    }
    if (g_path_identity.v[slot].path) {
        free(g_path_identity.v[slot].path);
        free(g_path_identity.v[slot].real);
        g_path_identity.v[slot].path = NULL;
        g_path_identity.v[slot].real = NULL;
    }
    if (!g_path_identity.v[slot].path) {
        size_t n = strlen(path) + 1;
        g_path_identity.v[slot].path = xmalloc(n);
        memcpy(g_path_identity.v[slot].path, path, n);
    }
    size_t n = strlen(real) + 1;
    g_path_identity.v[slot].real = xmalloc(n);
    memcpy(g_path_identity.v[slot].real, real, n);
    g_path_identity.v[slot].used = ++g_path_identity.clock;
    pthread_mutex_unlock(&g_path_identity.mtx);
}

// Worker-only: resolve an existing path and remember only identities that add information.
static bool path_identity_resolve(const char *path, char *out, size_t cap) {
    if (!out || !cap) return false;
    out[0] = 0;
    if (!path || !path[0]) return false;
    char real[PATH_MAX];
    if (!realpath(path, real)) {
        path_identity_remove(path);
        return false;
    }
    size_t n = strlen(real);
    if (n >= cap) return false;
    memcpy(out, real, n + 1);
    if (path_identity_same(path, real)) {
        path_identity_remove(path);
        return true;
    }
    if (path_identity_redundant(path, real)) {
        path_identity_remove(path);
        return true;
    }
    path_identity_remove(path); // a refreshed identity invalidates any cached descendants below it
    path_identity_store(path, real);
    return true;
}

// Cache-only lookup; no filesystem access.
static bool path_identity_lookup(const char *path, char *out, size_t cap) {
    if (!out || !cap) return false;
    out[0] = 0;
    if (!path || !path[0]) return false;
    pthread_mutex_lock(&g_path_identity.mtx);
    bool found = false;
    for (size_t i = 0; i < g_path_identity.count; i++) {
        PathIdentity *p = &g_path_identity.v[i];
        if (!p->path || strcmp(p->path, path)) continue;
        size_t n = strlen(p->real);
        if (n < cap) {
            memcpy(out, p->real, n + 1);
            p->used = ++g_path_identity.clock;
            found = true;
        }
        break;
    }
    pthread_mutex_unlock(&g_path_identity.mtx);
    return found;
}

// Expand a path through the longest cached ancestor, retaining its visible suffix.
static bool path_identity_expand(const char *path, char *out, size_t cap) {
    if (path_identity_lookup(path, out, cap)) return true;
    if (!path || path[0] != '/') return false;
    pthread_mutex_lock(&g_path_identity.mtx);
    int best = -1;
    size_t best_len = 0;
    for (size_t i = 0; i < g_path_identity.count; i++) {
        PathIdentity *p = &g_path_identity.v[i];
        if (!p->path) continue;
        size_t n = path_identity_len(p->path);
        if (n <= best_len || strncmp(path, p->path, n) || path[n] != '/') continue;
        best = i;
        best_len = n;
    }
    bool found = false;
    if (best >= 0) {
        PathIdentity *p = &g_path_identity.v[best];
        size_t rn = strlen(p->real), suffix = strlen(path + best_len);
        if (rn + suffix < cap) {
            memcpy(out, p->real, rn);
            memcpy(out + rn, path + best_len, suffix + 1);
            p->used = ++g_path_identity.clock;
            found = true;
        }
    }
    pthread_mutex_unlock(&g_path_identity.mtx);
    return found;
}

static bool path_identity_component_match(const char *path, const char *root, bool exact) {
    size_t pn = path_identity_len(path), rn = path_identity_len(root);
    if (exact) return pn == rn && !strncmp(path, root, pn);
    if (rn == 1 && root[0] == '/') return path[0] == '/';
    return pn >= rn && !strncmp(path, root, rn) && (pn == rn || path[rn] == '/');
}

// Check visible spellings first, then compare any cached canonical identities. No filesystem I/O.
static bool path_identity_matches(const char *path, const char *root, bool exact) {
    if (!path || !root || path[0] != '/' || root[0] != '/') return false;
    if (path_identity_component_match(path, root, exact)) return true;
    char path_real[PATH_MAX], root_real[PATH_MAX];
    const char *p = path_identity_expand(path, path_real, sizeof path_real) ? path_real : path;
    const char *r = path_identity_expand(root, root_real, sizeof root_real) ? root_real : root;
    return path_identity_component_match(p, r, exact);
}
