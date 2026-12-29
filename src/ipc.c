// ipc.c - single instance: the first window listens on a Unix socket in $XDG_RUNTIME_DIR; later launches
// connect, hand over their (already resolved) arguments as text lines and exit.
//
// Message: lines of "<verb>\t<argument>", e.g. "open\t/home/me/Downloads", "split\t/tmp", "token\t<xdg token>".
// The server answers "ok\n" once its main thread takes the message. A window that hangs doesn't answer, and the later
// launch opens its own.

#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>

#define IPC_CLIENT_MS 3000 // a launch waits this long for the answer
#define IPC_TAKE_MS 2000   // the main thread has this long to take a message (less: the launch hears "no", not nothing)

static int g_ipc_fd = -1;
static char g_ipc_path[108];
static void (*g_ipc_handler)(char *msg); // runs on the main thread, owns msg

static void ipc_socket_path(char *out, size_t cap) {
    const char *ov = getenv("FE_IPC_SOCKET"); // tests: a private instance
    if (ov && ov[0] == '/') { snprintf(out, cap, "%s", ov); return; }
    const char *rt = getenv("XDG_RUNTIME_DIR");
    if (rt && rt[0] == '/') snprintf(out, cap, "%s/file-explorer.sock", rt);
    else snprintf(out, cap, "/tmp/file-explorer-%u.sock", (unsigned)getuid());
}

static bool ipc_write_all(int fd, const char *p, size_t n) {
    while (n) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL); // a client that went away must not SIGPIPE us
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return false;
        p += w;
        n -= (size_t)w;
    }
    return true;
}

static int ipc_connect(void) {
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    ipc_socket_path(a.sun_path, sizeof a.sun_path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

// Client: deliver msg to a running instance. True when it accepted it (the caller can exit).
static bool ipc_send(const char *msg) {
    int fd = ipc_connect();
    if (fd < 0) return false;
    bool ok = ipc_write_all(fd, msg, strlen(msg));
    shutdown(fd, SHUT_WR);
    char ack[8] = {0};
    struct pollfd pf = {fd, POLLIN, 0};
    if (ok && poll(&pf, 1, IPC_CLIENT_MS) == 1) ok = read(fd, ack, sizeof ack - 1) >= 2 && !strncmp(ack, "ok", 2);
    else ok = false;
    close(fd);
    return ok;
}

// A message on its way to the main thread. Whoever comes second frees it: the main thread when the listener gave up.
typedef struct {
    pthread_mutex_t mtx;
    pthread_cond_t cv;
    char *msg;
    int fd;             // the client, answered by the main thread
    bool taken, given_up;
} IpcMsg;

static void ipc_msg_free(IpcMsg *m) {
    pthread_mutex_destroy(&m->mtx);
    pthread_cond_destroy(&m->cv);
    free(m->msg);
    free(m);
}

static void ipc_deliver(void *arg) {
    IpcMsg *m = arg;
    pthread_mutex_lock(&m->mtx);
    if (m->given_up) { // too late: that launch has its own window by now
        pthread_mutex_unlock(&m->mtx);
        ipc_msg_free(m);
        return;
    }
    char *msg = m->msg;
    m->msg = NULL;
    ipc_write_all(m->fd, "ok\n", 3); // (before the handler: it may restart the app)
    m->taken = true;
    pthread_cond_signal(&m->cv);
    pthread_mutex_unlock(&m->mtx); // (the listener frees m)
    if (g_ipc_handler) g_ipc_handler(msg);
    else free(msg);
}

// Listener: hand msg (owned) to the main thread, which answers on fd. Returns when it did, or didn't in time.
static void ipc_hand_over(char *msg, int fd) {
    IpcMsg *m = xcalloc(1, sizeof *m);
    pthread_mutex_init(&m->mtx, NULL);
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&m->cv, &ca);
    pthread_condattr_destroy(&ca);
    m->msg = msg;
    m->fd = fd;
    struct timespec dl;
    clock_gettime(CLOCK_MONOTONIC, &dl);
    dl.tv_sec += IPC_TAKE_MS / 1000;
    main_post(ipc_deliver, m);
    pthread_mutex_lock(&m->mtx);
    while (!m->taken) if (pthread_cond_timedwait(&m->cv, &m->mtx, &dl) == ETIMEDOUT) break;
    bool taken = m->taken;
    m->given_up = !taken;
    pthread_mutex_unlock(&m->mtx);
    if (taken) ipc_msg_free(m);
}

static void *ipc_thread(void *arg) {
    (void)arg;
    for (;;) {
        int c = accept4(g_ipc_fd, NULL, NULL, SOCK_CLOEXEC);
        if (c < 0) {
            if (errno == EINTR || errno == ECONNABORTED) continue;
            break;
        }
        size_t cap = 4096, n = 0;
        char *buf = xmalloc(cap);
        for (;;) {
            struct pollfd pf = {c, POLLIN, 0};
            if (poll(&pf, 1, 2000) != 1) break; // a client that never finishes doesn't block us
            if (n + 1024 > cap) {
                if (cap >= (1u << 20)) break;
                cap *= 2;
                buf = xrealloc(buf, cap);
            }
            ssize_t r = read(c, buf + n, cap - n - 1);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;
            n += (size_t)r;
        }
        buf[n] = 0;
        struct pollfd gone = {c, 0, 0}; // POLLHUP: it stopped waiting (behind another one a hung window kept) and opened a window
        if (n && !(poll(&gone, 1, 0) == 1 && (gone.revents & POLLHUP))) ipc_hand_over(buf, c);
        else free(buf); // (empty: just a probe, "is anyone serving?")
        close(c);
    }
    return NULL;
}

// Server: become the instance others talk to. Replaces a stale socket left by a crashed instance.
static bool ipc_listen(void (*handler)(char *msg)) {
    g_ipc_handler = handler;
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    ipc_socket_path(a.sun_path, sizeof a.sun_path);
    int probe = ipc_connect();
    if (probe >= 0) { close(probe); return false; } // someone else is serving (raced us)
    unlink(a.sun_path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    mode_t old = umask(0077);
    bool ok = bind(fd, (struct sockaddr *)&a, sizeof a) == 0 && listen(fd, 8) == 0;
    umask(old);
    if (!ok) { close(fd); return false; }
    g_ipc_fd = fd;
    snprintf(g_ipc_path, sizeof g_ipc_path, "%s", a.sun_path);
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_create(&t, &at, ipc_thread, NULL);
    pthread_setname_np(t, "fe-ipc");
    pthread_attr_destroy(&at);
    return true;
}

static void ipc_shutdown(void) {
    if (g_ipc_fd < 0) return;
    unlink(g_ipc_path); // the listener thread ends with the process
    g_ipc_path[0] = 0;
}
