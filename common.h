#ifndef COMMON_H
#define COMMON_H

#include <stddef.h>

#define MAX_LINE_LENGTH 1024
#define IO_BUFFER_SIZE 1024
#define MAX_CLIENTS 16
#define SERVER_BACKLOG 8
#define SHUTDOWN_MESSAGE "### server is shutting down, thanks to everyone\n"

char *trim_spaces(char *s);
int parse_long_strict(const char *s, long *value);
int send_text(int fd, const char *text);

#endif