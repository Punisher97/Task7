CC = gcc
CFLAGS = -Wall -Wextra -Werror -std=c11 -pedantic
OBJ = common.o

all: server client

server: server.o $(OBJ)
	$(CC) $(CFLAGS) -o server server.o $(OBJ)

client: client.o $(OBJ)
	$(CC) $(CFLAGS) -o client client.o $(OBJ)

server.o: server.c common.h
	$(CC) $(CFLAGS) -c server.c

client.o: client.c common.h
	$(CC) $(CFLAGS) -c client.c

common.o: common.c common.h
	$(CC) $(CFLAGS) -c common.c

clean:
	rm -f *.o server client