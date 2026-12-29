# SPDX-License-Identifier: GPL-2.0-only
CC ?= cc
TEST_BIN ?= /tmp/omcid-engine-test
LIB := ../../libomci-protocol/src
UAPI := ../../../../../target/linux/generic/files/include/uapi
CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
WARN := -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-pointer-sign -Wno-sign-compare \
	-Wno-unterminated-string-initialization
SOURCES := ../src/agent.c ../src/me-kernel.c ../src/native-platform.c ../src/identity-native.c ../src/int-log-native.c \
	../src/mcast.c
LIB_SOURCES := $(LIB)/me.c $(LIB)/profiles.c $(LIB)/wire.c $(LIB)/attributes.c

.PHONY: test check-sync
test: check-sync
	$(CC) $(CFLAGS) $(WARN) -I../src -I$(LIB) -I$(LIB)/include \
		-o $(TEST_BIN) engine-test.c $(SOURCES) $(LIB_SOURCES)
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)
	$(CC) $(CFLAGS) $(WARN) -I../src -I$(LIB) -I$(LIB)/include \
		-o $(TEST_BIN)-recovery recovery-test.c $(SOURCES) $(LIB_SOURCES) \
		../src/backend.c ../src/control.c ../src/metadata.c ../src/transport.c
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-recovery
	$(CC) $(CFLAGS) $(WARN) -I../src -I$(LIB)/include \
		-o $(TEST_BIN)-transport transport-test.c
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-transport
	$(CC) $(CFLAGS) $(WARN) -I../src -I$(LIB)/include \
		-o $(TEST_BIN)-port-stats port-stats-test.c ../src/transport.c
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-port-stats
	node ownership-test.js | $(CC) $(CFLAGS) $(WARN) -I$(LIB)/include \
		-x c - -o $(TEST_BIN)-ownership
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-ownership
	$(CC) $(CFLAGS) $(WARN) -I../src -I$(LIB) -I$(LIB)/include \
		-o $(TEST_BIN)-lifecycle lifecycle-test.c $(SOURCES) $(LIB_SOURCES) \
		../src/backend-client.c ../src/link-omci.c ../src/checkpoint.c ../src/control.c \
		../src/metadata.c ../src/transport.c ../src/port-stats.c ../src/olt-watch.c
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-lifecycle
	$(CC) $(CFLAGS) $(WARN) -I$(LIB)/include -o $(TEST_BIN)-proxy proxy-test.c
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-proxy
	$(CC) $(CFLAGS) $(WARN) -I../src -I$(LIB) -I$(LIB)/include \
		-o $(TEST_BIN)-client backend-client-test.c $(SOURCES) $(LIB_SOURCES) \
		../src/backend-client.c ../src/link-omci.c ../src/backend.c ../src/checkpoint.c ../src/olt-watch.c
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-client
	$(CC) $(CFLAGS) $(WARN) -I../src -I$(LIB) -I$(LIB)/include -isystem $(UAPI) \
		-o $(TEST_BIN)-link-xpon link-xpon-test.c $(SOURCES) $(LIB_SOURCES)
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-link-xpon

	$(CC) $(CFLAGS) $(WARN) -I../src -I$(LIB) -I$(LIB)/include \
		-o $(TEST_BIN)-seed profile-seed-test.c $(SOURCES) $(LIB_SOURCES)
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-seed
	$(CC) $(CFLAGS) $(WARN) -I../src -I$(LIB) -I$(LIB)/include \
		-o $(TEST_BIN)-qos qos-compat-test.c $(SOURCES) $(LIB_SOURCES)
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-qos
	$(CC) $(CFLAGS) $(WARN) -I../src -I$(LIB) -I$(LIB)/include \
		-o $(TEST_BIN)-mcast mcast-test.c $(SOURCES) $(LIB_SOURCES)
	ASAN_OPTIONS=detect_leaks=0 sh mcast-test.sh $(TEST_BIN)-mcast

	$(CC) $(CFLAGS) $(WARN) -I../src -I$(LIB) -I$(LIB)/include \
		-o $(TEST_BIN)-olt-watch olt-watch-test.c ../src/olt-watch.c
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-olt-watch

	$(CC) $(CFLAGS) $(WARN) -I../src -I$(LIB) -I$(LIB)/include \
		-o $(TEST_BIN)-replay replay-test.c $(SOURCES) $(LIB_SOURCES)
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-replay sessions/genexis-gnxs-boot.txt genexis
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-replay sessions/transparent-vlan.txt generic 8
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-replay sessions/airtel-alcl.txt nokia-alcl
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-replay sessions/jio-alcl.txt nokia-alcl
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-replay sessions/vlan-operation.txt generic
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-replay sessions/vlan-filter-0f.txt generic
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-replay sessions/vlan-filter-01.txt generic
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-replay sessions/vlan-filter-02.txt generic
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-replay sessions/vlan-filter-uni-01.txt generic
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-replay sessions/vlan-default-rows.txt generic
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-replay sessions/vlan-default-drop.txt generic
	ASAN_OPTIONS=detect_leaks=0 $(TEST_BIN)-replay sessions/mapper-default.txt generic

check-sync:
	sh check-sync.sh
