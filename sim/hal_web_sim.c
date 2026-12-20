// HAL web server for the simulator: one thread, one connection at a time, on
// 127.0.0.1:$SIM_WEB_PORT (default 8080). Enough for the setup page.
#include "hal/web_server.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

static int s_listen = -1;
static pthread_t s_thread;
static atomic_bool s_stop;
static hal_web_handler s_handler;
static void *s_user;

static const char *reason(int status)
{
    switch (status) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 409: return "Conflict";
    case 413: return "Payload Too Large";
    case 429: return "Too Many Requests";
    case 503: return "Service Unavailable";
    default:  return "Error";
    }
}

static void serve(int fd)
{
    struct timeval tv = { 5, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    size_t cap = 8192 + HAL_WEB_BODY_MAX, len = 0;
    char *buf = calloc(1, cap + 1);
    char *out = malloc(HAL_WEB_REPLY_MAX);
    if (!buf || !out) goto done;
    char *end = NULL;
    while (!end && len < cap) {                          /* headers */
        ssize_t n = recv(fd, buf + len, cap - len, 0);
        if (n <= 0) goto done;
        len += (size_t)n;
        buf[len] = '\0';
        end = strstr(buf, "\r\n\r\n");
    }
    if (!end) goto done;
    size_t want = 0;
    for (char *h = strstr(buf, "\r\n"); h && h < end; h = strstr(h + 2, "\r\n"))
        if (strncasecmp(h + 2, "Content-Length:", 15) == 0) want = (size_t)strtoul(h + 17, NULL, 10);
    char *body = end + 4;
    int status;
    const char *type = "text/plain";
    out[0] = '\0';
    if (want > HAL_WEB_BODY_MAX) {
        snprintf(out, HAL_WEB_REPLY_MAX, "Too long.");
        status = 413;
    } else {
        while ((size_t)(buf + len - body) < want) {
            ssize_t n = recv(fd, buf + len, cap - len, 0);
            if (n <= 0) goto done;
            len += (size_t)n;
        }
        body[want] = '\0';
        char method[8] = "", path[64] = "";
        sscanf(buf, "%7s %63s", method, path);
        path[strcspn(path, "?")] = '\0';
        status = s_handler(method, path, body, out, HAL_WEB_REPLY_MAX, &type, s_user);
        printf("web: %s %s -> %d\n", method, path, status);
        fflush(stdout);
    }
    char head[256];
    int hn = snprintf(head, sizeof(head),
                      "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                      "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
                      status, reason(status), type, strlen(out));
    send(fd, head, (size_t)hn, MSG_NOSIGNAL);
    send(fd, out, strlen(out), MSG_NOSIGNAL);
done:
    if (buf) memset(buf, 0, cap + 1);                    /* it held the token */
    free(buf);
    free(out);
    close(fd);
}

static void *loop(void *arg)
{
    (void)arg;
    while (!atomic_load(&s_stop)) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(s_listen, &fds);
        struct timeval tv = { 0, 200 * 1000 };
        if (select(s_listen + 1, &fds, NULL, NULL, &tv) <= 0) continue;
        int fd = accept(s_listen, NULL, NULL);
        if (fd >= 0) serve(fd);
    }
    return NULL;
}

int hal_web_start(hal_web_handler handler, void *user)
{
    if (s_listen >= 0) hal_web_stop();
    const char *env = getenv("SIM_WEB_PORT");
    int port = env && *env ? atoi(env) : 8080;
    s_listen = socket(AF_INET, SOCK_STREAM, 0);
    if (s_listen < 0) return -1;
    int one = 1;
    setsockopt(s_listen, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port) };
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s_listen, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(s_listen, 4) != 0) {
        perror("web: bind");
        close(s_listen);
        s_listen = -1;
        return -1;
    }
    s_handler = handler;
    s_user = user;
    atomic_store(&s_stop, false);
    if (pthread_create(&s_thread, NULL, loop, NULL) != 0) {
        close(s_listen);
        s_listen = -1;
        return -1;
    }
    return port;
}

void hal_web_stop(void)
{
    if (s_listen < 0) return;
    atomic_store(&s_stop, true);
    pthread_join(s_thread, NULL);
    close(s_listen);
    s_listen = -1;
}
