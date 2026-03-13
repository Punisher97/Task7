#define _POSIX_C_SOURCE 200809L
#include "common.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

struct client {
    int fd;
    int active;
    int overflow;
    size_t len;
    char buf[MAX_LINE_LENGTH + 1];
};

struct pending {
    int active;
    int client_index;
    long value;
};

static volatile sig_atomic_t stop_requested = 0;

static void on_signal(int sig)
{
    (void)sig;
    stop_requested = 1;
}

static void install_signals(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;

    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGTSTP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
}

static int create_listen_socket(const char *port)
{
    struct addrinfo hints, *res, *p;
    int fd = -1;
    int yes = 1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    if (getaddrinfo(NULL, port, &hints, &res) != 0) {
        return -1;
    }

    for (p = res; p != NULL; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) {
            continue;
        }

        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

        if (bind(fd, p->ai_addr, p->ai_addrlen) == 0) {
            break;
        }

        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);

    if (fd < 0) {
        return -1;
    }

    if (listen(fd, SERVER_BACKLOG) < 0) {
        close(fd);
        return -1;
    }

    return fd;
}

static void init_clients(struct client clients[])
{
    for (int i = 0; i < MAX_CLIENTS; i++) {
        clients[i].fd = -1;
        clients[i].active = 0;
        clients[i].overflow = 0;
        clients[i].len = 0;
        clients[i].buf[0] = '\0';
    }
}

static int add_client(struct client clients[], int fd)
{
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (!clients[i].active) {
            clients[i].fd = fd;
            clients[i].active = 1;
            clients[i].overflow = 0;
            clients[i].len = 0;
            clients[i].buf[0] = '\0';
            return i;
        }
    }
    return -1;
}

static void remove_client(struct client clients[], int i, struct pending *p)
{
    if (p->active && p->client_index == i) {
        p->active = 0;
    }

    close(clients[i].fd);
    clients[i].fd = -1;
    clients[i].active = 0;
    clients[i].overflow = 0;
    clients[i].len = 0;
    clients[i].buf[0] = '\0';
}

static void send_result(struct client clients[], int a, int b, long value)
{
    char msg[64];
    snprintf(msg, sizeof(msg), "%ld\n", value);

    send_text(clients[a].fd, msg);
    if (a != b) {
        send_text(clients[b].fd, msg);
    }
}

static int handle_line(struct client clients[], int i, struct pending *p,
                       long *global_inc, char *raw)
{
    char *line = trim_spaces(raw);
    long x;
    char msg[64];

    if (*line == '\0') {
        return 0;
    }

    if (strcmp(line, "\\?") == 0) {
        snprintf(msg, sizeof(msg), "%ld\n", *global_inc);
        send_text(clients[i].fd, msg);
        return 0;
    }

    if (strcmp(line, "\\-") == 0) {
        send_text(clients[i].fd, "### bye\n");
        remove_client(clients, i, p);
        return 1;
    }

    if (line[0] == '+' || (line[0] == '\\' && line[1] == '+')) {
        char *arg = (line[0] == '\\') ? line + 2 : line + 1;
        arg = trim_spaces(arg);

        if (parse_long_strict(arg, &x) != 0) {
            send_text(clients[i].fd, "### error: expected integer after plus\n");
            return 0;
        }

        *global_inc = x;
        send_text(clients[i].fd, "Ok\n");
        return 0;
    }

    if (parse_long_strict(line, &x) == 0) {
        if (!p->active) {
            p->active = 1;
            p->client_index = i;
            p->value = x;
            send_text(clients[i].fd, "### waiting for second number\n");
        } else {
            send_result(clients, p->client_index, i, p->value + x + *global_inc);
            p->active = 0;
        }
        return 0;
    }

    send_text(clients[i].fd, "### error: unknown command\n");
    return 0;
}

static int process_client(struct client clients[], int i, struct pending *p,
                          long *global_inc)
{
    char tmp[IO_BUFFER_SIZE];
    ssize_t n = recv(clients[i].fd, tmp, sizeof(tmp), 0);

    if (n <= 0) {
        if (n < 0 && errno == EINTR) {
            return 0;
        }
        remove_client(clients, i, p);
        return 1;
    }

    for (ssize_t k = 0; k < n; k++) {
        char c = tmp[k];

        if (c == '\n' || c == '\r') {
            if (clients[i].overflow) {
                send_text(clients[i].fd, "### error: line too long\n");
                clients[i].overflow = 0;
                clients[i].len = 0;
                clients[i].buf[0] = '\0';
                continue;
            }

            clients[i].buf[clients[i].len] = '\0';
            if (clients[i].len > 0) {
                if (handle_line(clients, i, p, global_inc, clients[i].buf)) {
                    return 1;
                }
            }

            clients[i].len = 0;
            clients[i].buf[0] = '\0';
            continue;
        }

        if (clients[i].overflow) {
            continue;
        }

        if (clients[i].len >= MAX_LINE_LENGTH) {
            clients[i].overflow = 1;
            continue;
        }

        clients[i].buf[clients[i].len++] = c;
    }

    return 0;
}

static int handle_server_command(char *line)
{
    line = trim_spaces(line);

    if (*line == '\0') {
        return 0;
    }
    if (strcmp(line, "\\exit") == 0) {
        return 1;
    }
    if (strcmp(line, "\\help") == 0) {
        printf("Commands: \\help, \\exit\n");
        fflush(stdout);
        return 0;
    }

    printf("Unknown command\n");
    fflush(stdout);
    return 0;
}

static void shutdown_all(struct client clients[])
{
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].active) {
            send_text(clients[i].fd, SHUTDOWN_MESSAGE);
            close(clients[i].fd);
        }
    }
}

int main(int argc, char *argv[])
{
    int listen_fd;
    struct client clients[MAX_CLIENTS];
    struct pending p = {0, -1, 0};
    long global_inc = 0;
    int stop = 0;

    if (argc != 2) {
        fprintf(stderr, "Usage: %s <port>\n", argv[0]);
        return 1;
    }

    install_signals();

    listen_fd = create_listen_socket(argv[1]);
    if (listen_fd < 0) {
        perror("server");
        return 1;
    }

    init_clients(clients);

    printf("Server listening on port %s\n", argv[1]);
    printf("Type \\help for commands\n");

    while (!stop && !stop_requested) {
        fd_set rfds;
        int maxfd = listen_fd;

        FD_ZERO(&rfds);
        FD_SET(listen_fd, &rfds);
        FD_SET(STDIN_FILENO, &rfds);
        if (STDIN_FILENO > maxfd) {
            maxfd = STDIN_FILENO;
        }

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].active) {
                FD_SET(clients[i].fd, &rfds);
                if (clients[i].fd > maxfd) {
                    maxfd = clients[i].fd;
                }
            }
        }

        if (select(maxfd + 1, &rfds, NULL, NULL, NULL) < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("select");
            break;
        }

        if (FD_ISSET(STDIN_FILENO, &rfds)) {
            char cmd[256];
            if (fgets(cmd, sizeof(cmd), stdin) == NULL || handle_server_command(cmd)) {
                stop = 1;
            }
        }

        if (FD_ISSET(listen_fd, &rfds)) {
            struct sockaddr_in addr;
            socklen_t len = sizeof(addr);
            int fd = accept(listen_fd, (struct sockaddr *)&addr, &len);

            if (fd >= 0) {
                int idx = add_client(clients, fd);
                if (idx < 0) {
                    send_text(fd, "### error: server is full\n");
                    close(fd);
                } else {
                    send_text(fd, "### connected\n");
                }
            }
        }

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].active && FD_ISSET(clients[i].fd, &rfds)) {
                process_client(clients, i, &p, &global_inc);
            }
        }
    }

    shutdown_all(clients);
    close(listen_fd);
    printf("Server stopped\n");
    return 0;
}