#include "cloudbox.h"
#include <signal.h>
#ifdef _WIN32
#include <shellapi.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <poll.h>
#include <sys/time.h>
#ifdef __linux__
#include <sys/epoll.h>
#endif
#endif

// The listener owns each socket until dispatch; exactly one worker closes it.
static struct {
    pthread_mutex_t mu;
    pthread_cond_t ready;
    Sock items[QUEUE];
    int first, count;
    bool stop;
} pool = {.mu = PTHREAD_MUTEX_INITIALIZER, .ready = PTHREAD_COND_INITIALIZER};
static volatile sig_atomic_t running = 1;
const char *db_path = "cloudbox.db";
static int port = 8787;

static void interrupt(int sig) {
    (void)sig;
    running = 0;
}
static void dispatch(Sock s) {
    pthread_mutex_lock(&pool.mu);
    if (pool.count < QUEUE) {
        pool.items[(pool.first + pool.count++) % QUEUE] = s;
        pthread_cond_signal(&pool.ready);
        pthread_mutex_unlock(&pool.mu);
        return;
    }
    pthread_mutex_unlock(&pool.mu);
    // Never perform network I/O while holding the queue lock.
    const char busy[] = "HTTP/1.1 503 Busy\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
    send(s, busy, sizeof busy - 1, 0);
    close_socket(s);
}
static void *worker(void *arg) {
    sqlite3 *db = arg;
    for (;;) {
        pthread_mutex_lock(&pool.mu);
        while (!pool.stop && !pool.count)
            pthread_cond_wait(&pool.ready, &pool.mu);
        if (pool.stop && !pool.count) {
            pthread_mutex_unlock(&pool.mu);
            break;
        }
        Sock s = pool.items[pool.first];
        pool.first = (pool.first + 1) % QUEUE;
        pool.count--;
        pthread_mutex_unlock(&pool.mu);
        Request r = {.fd = s, .port = port, .db = db};
        serve(&r);
        if (!sqlite3_get_autocommit(db))
            sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        free(r.body);
        close_socket(s);
    }
    sqlite3_close(db);
    return NULL;
}
static Sock accept_one(Sock listener) {
    Sock s = accept(listener, NULL, NULL);
    if (s == INVALID_SOCKET)
        return s;
#ifdef _WIN32
    DWORD timeout = 12000;
#else
    struct timeval timeout = {12, 0};
#endif
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof timeout);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&timeout, sizeof timeout);
    return s;
}
#ifdef __linux__
// Keep idle clients off the blocking worker queue until their first byte.
#define WAITING 256
static void run(Sock server) {
    int ep = epoll_create1(EPOLL_CLOEXEC);
    struct epoll_event ev = {.events = EPOLLIN, .data.u32 = WAITING}, events[64];
    if (ep < 0 || epoll_ctl(ep, EPOLL_CTL_ADD, server, &ev) < 0) {
        perror("epoll");
        exit(1);
    }
    int clients[WAITING];
    time_t expires[WAITING];
    for (int i = 0; i < WAITING; i++)
        clients[i] = -1;
    while (running) {
        int ready = epoll_wait(ep, events, 64, 250);
        if (ready < 0 && errno != EINTR) {
            perror("epoll_wait");
            break;
        }
        for (int k = 0; k < ready; k++) {
            int i = (int)events[k].data.u32;
            if (i == WAITING) {
                int s = accept_one(server);
                if (s < 0)
                    continue;
                for (i = 0; i < WAITING && clients[i] >= 0; i++) {
                }
                ev.data.u32 = (uint32_t)i;
                if (i == WAITING || epoll_ctl(ep, EPOLL_CTL_ADD, s, &ev) < 0) {
                    close(s);
                    continue;
                }
                clients[i] = s;
                expires[i] = time(NULL) + 10;
            } else if (clients[i] >= 0) {
                int s = clients[i];
                clients[i] = -1;
                epoll_ctl(ep, EPOLL_CTL_DEL, s, NULL);
                dispatch(s);
            }
        }
        time_t now = time(NULL);
        for (int i = 0; i < WAITING; i++)
            if (clients[i] >= 0 && now >= expires[i]) {
                close(clients[i]);
                clients[i] = -1;
            }
    }
    for (int i = 0; i < WAITING; i++)
        if (clients[i] >= 0)
            close(clients[i]);
    close(ep);
}
#else
static void run(Sock server) {
#ifdef _WIN32
    WSAPOLLFD fds[257];
#else
    struct pollfd fds[257];
#endif
    time_t expires[257];
    int n = 1;
    fds[0].fd = server;
    fds[0].events = POLLRDNORM;
    while (running) {
#ifdef _WIN32
        int rc = WSAPoll(fds, (ULONG)n, 250);
#else
        int rc = poll(fds, n, 250);
#endif
        if (rc < 0)
            break;
        for (int i = n - 1; i >= 1; i--) {
            if (fds[i].revents)
                dispatch(fds[i].fd);
            else if (time(NULL) >= expires[i])
                close_socket(fds[i].fd);
            else
                continue;
            --n;
            fds[i] = fds[n];
            expires[i] = expires[n];
        }
        if (fds[0].revents & POLLRDNORM) {
            Sock s = accept_one(server);
            if (s == INVALID_SOCKET)
                continue;
            if (n == 257) {
                close_socket(s);
                continue;
            }
            fds[n].fd = s;
            fds[n].events = POLLRDNORM;
            expires[n++] = time(NULL) + 10;
        }
    }
    while (n > 1)
        close_socket(fds[--n].fd);
}
#endif
int main(int argc, char **argv) {
    bool launch = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--port") && i + 1 < argc)
            port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--db") && i + 1 < argc)
            db_path = argv[++i];
        else if (!strcmp(argv[i], "--open"))
            launch = true;
        else {
            puts("cloudbox [--port 8787] [--db cloudbox.db] [--open]");
            return 1;
        }
    }
    if (port < 1024 || port > 65535)
        return 1;
#ifdef _WIN32
    WSADATA w;
    if (WSAStartup(MAKEWORD(2, 2), &w))
        return 1;
#else
    signal(SIGPIPE, SIG_IGN);
#endif
    signal(SIGINT, interrupt);
    signal(SIGTERM, interrupt);
    Sock s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET)
        return 1;
    int on = 1;
#ifdef _WIN32
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&on, sizeof on);
#else
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
#endif
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons((unsigned short)port)};
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, (struct sockaddr *)&addr, sizeof addr) || listen(s, 128)) {
        fprintf(stderr, "Cannot listen on 127.0.0.1:%d. Try --port %d\n", port, port + 1);
        return 1;
    }
    sqlite3 *first = open_database(true);
    if (!first)
        return 1;
    pthread_t threads[THREADS];
    for (int i = 0; i < THREADS; i++) {
        sqlite3 *db = i ? open_database(false) : first;
        if (!db || pthread_create(&threads[i], NULL, worker, db))
            return 1;
    }
    printf("CloudBox | http://127.0.0.1:%d/ | %d workers | Ctrl+C to stop\n", port, THREADS);
    fflush(stdout);
#ifdef _WIN32
    if (launch) {
        char url[80];
        snprintf(url, sizeof url, "http://127.0.0.1:%d/", port);
        ShellExecuteA(NULL, "open", url, NULL, NULL, SW_SHOWNORMAL);
    }
#else
    (void)launch;
#endif
    run(s);
    close_socket(s);
    pthread_mutex_lock(&pool.mu);
    pool.stop = true;
    pthread_cond_broadcast(&pool.ready);
    pthread_mutex_unlock(&pool.mu);
    for (int i = 0; i < THREADS; i++)
        pthread_join(threads[i], NULL);
#ifdef _WIN32
    WSACleanup();
#endif
    return 0;
}
