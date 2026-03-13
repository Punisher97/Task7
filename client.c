#define _POSIX_C_SOURCE 200809L
#include "common.h"

#include <errno.h>
#include <netdb.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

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

static int connect_to_server(const char *host, const char *port)
{
    struct addrinfo hints, *res, *p;
    int fd = -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(host, port, &hints, &res) != 0) {
        return -1;
    }

    for (p = res; p != NULL; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) {
            continue;
        }
        if (connect(fd, p->ai_addr, p->ai_addrlen) == 0) {
            break;
        }
        close(fd);
        fd = -1;
    }

    freeaddrinfo(res);
    return fd;
}

static void print_help(void)
{
    printf(":help  - show help\n");
    printf(":exit  - disconnect and exit\n");
    printf("\\?     - get global increment\n");
    printf("\\-     - disconnect from server\n");
    printf("\\+ n   - set global increment\n");
    printf("number - send operand\n");
    fflush(stdout);
}

static int handle_input(int fd)
{
    char line[MAX_LINE_LENGTH + 2];
    char *s;
    size_t len;

    if (fgets(line, sizeof(line), stdin) == NULL) {
        send_text(fd, "\\-\n");
        return 1;
    }

    s = trim_spaces(line);

    if (strcmp(s, ":help") == 0) {
        print_help();
        return 0;
    }

    if (strcmp(s, ":exit") == 0) {
        send_text(fd, "\\-\n");
        return 1;
    }

    if (*s == '\0') {
        return 0;
    }

    len = strlen(s);
    if (s[len - 1] != '\n') {
        s[len] = '\n';
        s[len + 1] = '\0';
    }

    if (send_text(fd, s) != 0) {
        perror("send");
        return 1;
    }

    return 0;
}

static int handle_server(int fd)
{
    char buf[IO_BUFFER_SIZE + 1];
    ssize_t n = recv(fd, buf, IO_BUFFER_SIZE, 0);

    if (n < 0) {
        if (errno == EINTR) {
            return 0;
        }
        perror("recv");
        return 1;
    }

    if (n == 0) {
        printf("### server closed connection\n");
        return 1;
    }

    buf[n] = '\0';
    fputs(buf, stdout);
    fflush(stdout);
    return 0;
}

int main(int argc, char *argv[])
{
    int fd, stop = 0;

    if (argc != 3) {
        fprintf(stderr, "Usage: %s <host> <port>\n", argv[0]);
        return 1;
    }

    install_signals();

    fd = connect_to_server(argv[1], argv[2]);
    if (fd < 0) {
        fprintf(stderr, "cannot connect to %s:%s\n", argv[1], argv[2]);
        return 1;
    }

    printf("Connected to %s:%s\n", argv[1], argv[2]);
    printf("Type :help for help\n");

    while (!stop && !stop_requested) {
        fd_set rfds;
        int maxfd = fd;

        FD_ZERO(&rfds);
        FD_SET(STDIN_FILENO, &rfds);
        FD_SET(fd, &rfds);
        if (STDIN_FILENO > maxfd) {
            maxfd = STDIN_FILENO;
        }

        if (select(maxfd + 1, &rfds, NULL, NULL, NULL) < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("select");
            break;
        }

        if (FD_ISSET(STDIN_FILENO, &rfds)) {
            stop = handle_input(fd);
        }
        if (!stop && FD_ISSET(fd, &rfds)) {
            stop = handle_server(fd);
        }
    }

    close(fd);
    printf("Client stopped\n");
    return 0;
}