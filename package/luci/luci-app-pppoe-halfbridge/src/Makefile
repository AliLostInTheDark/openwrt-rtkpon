CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra

all: nbdhcpd nbdhcp6d
compile: all

nbdhcpd: nbdhcpd.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<

nbdhcp6d: nbdhcp6d.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<

install: all
	install -d -m 0755 $(DESTDIR)/usr/sbin
	install -m 0755 nbdhcpd $(DESTDIR)/usr/sbin/nbdhcpd
	install -m 0755 nbdhcp6d $(DESTDIR)/usr/sbin/nbdhcp6d

clean:
	rm -f nbdhcpd nbdhcp6d
