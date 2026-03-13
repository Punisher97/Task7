#include "common.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

char *trim_spaces(char *s)
{
    char *end;

    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') {
        s++;
    }

    if (*s == '\0') {
        return s;
    }

    end = s + strlen(s) - 1;
    while (end > s && (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r')) {
        *end = '\0';
        end--;
    }

    return s;
}

int parse_long_strict(const char *s, long *value)
{
    char *end;
    long x;

    if (s == NULL || *s == '\0') {
        return -1;
    }

    errno = 0;
    x = strtol(s, &end, 10);
    if (errno != 0 || *trim_spaces(end) != '\0') {
        return -1;
    }

    *value = x;
    return 0;
}

int send_text(int fd, const char *text)
{
    size_t left = strlen(text);
    const char *p = text;

    while (left > 0) {
        ssize_t n = send(fd, p, left, 0);
        if (n <= 0) {
            return -1;
        }
        p += n;
        left -= (size_t)n;
    }

    return 0;
}