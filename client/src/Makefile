CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra
CPPFLAGS ?= -I.
LDFLAGS ?=
LDLIBS ?=
LDLIBS += -ljson-c

TARGET := fssrl-client
SOURCES := main.c communication.c limit.c log.c packet-handler.c status-socket.c system.c
OBJECTS := $(SOURCES:.c=.o)
STATUS_QUERY_TARGET := status-query
STATUS_QUERY_OBJECT := status-query.o

.PHONY: all clean

all: $(TARGET) $(STATUS_QUERY_TARGET)

$(TARGET): $(OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(STATUS_QUERY_TARGET): $(STATUS_QUERY_OBJECT)
	$(CC) $(LDFLAGS) -o fssrl-status $^

%.o: %.c server-side-ratelimit.h packet.h log.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

clean:
	rm -f $(OBJECTS) $(TARGET) $(STATUS_QUERY_OBJECT) $(STATUS_QUERY_TARGET)
