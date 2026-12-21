CC := clang
HOMEBREW_PREFIX := $(shell brew --prefix)

CFLAGS_COMMON := -std=c23 -Wall -Wextra -Werror -Wpedantic -Wno-unused-parameter \
	-D_DARWIN_C_SOURCE \
	-Isrc -Ibuild \
	-I$(HOMEBREW_PREFIX)/include

LDFLAGS_COMMON := -L$(HOMEBREW_PREFIX)/lib \
	-lllhttp -lyyjson -lpcre2-8 -lsqlite3 -lcurl -lpthread

CFLAGS_DEBUG := $(CFLAGS_COMMON) -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer
LDFLAGS_DEBUG := $(LDFLAGS_COMMON) -fsanitize=address,undefined

CFLAGS_RELEASE := $(CFLAGS_COMMON) -O2 -DNDEBUG
LDFLAGS_RELEASE := $(LDFLAGS_COMMON)

CORE_SRCS := \
	src/core/arena.c \
	src/core/strbuf.c \
	src/core/crypto.c \
	src/core/log.c \
	src/core/config.c \
	src/state/db.c \
	src/net/http.c \
	src/net/server.c \
	src/auth/oauth.c \
	src/exec/registry.c \
	src/exec/sandbox.c \
	src/exec/jobs.c \
	src/exec/builtins.c \
	src/mcp/schema.c \
	src/mcp/discovery.c \
	src/mcp/kernel.c \
	src/provider/provider.c

MAIN_SRC := src/main.c
BUILD_INFO := build/build_info.h

DEBUG_OBJS := $(patsubst src/%.c,build/debug/%.o,$(CORE_SRCS) $(MAIN_SRC))
RELEASE_OBJS := $(patsubst src/%.c,build/release/%.o,$(CORE_SRCS) $(MAIN_SRC))
TEST_CORE_OBJS := $(patsubst src/%.c,build/debug/%.o,$(CORE_SRCS))

.PHONY: all debug release test clean

all: debug

debug: bin/mcpd-debug

release: bin/mcpd

bin/mcpd-debug: $(DEBUG_OBJS)
	@mkdir -p bin
	$(CC) $(DEBUG_OBJS) -o $@ $(LDFLAGS_DEBUG)

bin/mcpd: $(RELEASE_OBJS)
	@mkdir -p bin
	$(CC) $(RELEASE_OBJS) -o $@ $(LDFLAGS_RELEASE)

# Keep the health endpoint useful when the source version is unchanged.  Only
# main.c includes this generated header, so rebuilding does not invalidate the
# rest of the object files.
.PHONY: force-build-info
force-build-info:

$(BUILD_INFO): force-build-info
	@mkdir -p $(dir $@)
	@printf '#ifndef MCP_BUILD_INFO_H\n#define MCP_BUILD_INFO_H\n#define MCP_VERSION "0.1.0-c-%s"\n#endif\n' "$$(date -u '+%Y%m%d%H%M%S')" > $@

build/debug/main.o: $(BUILD_INFO)
build/release/main.o: $(BUILD_INFO)

build/debug/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS_DEBUG) -MMD -MP -c $< -o $@

build/release/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS_RELEASE) -MMD -MP -c $< -o $@

bin/test_phase1: $(TEST_CORE_OBJS) tests/test_phase1.c
	@mkdir -p bin
	$(CC) $(CFLAGS_DEBUG) tests/test_phase1.c $(TEST_CORE_OBJS) -o $@ $(LDFLAGS_DEBUG)

bin/test_full: $(TEST_CORE_OBJS) tests/test_full.c
	@mkdir -p bin
	$(CC) $(CFLAGS_DEBUG) tests/test_full.c $(TEST_CORE_OBJS) -o $@ $(LDFLAGS_DEBUG)

test: bin/test_phase1 bin/test_full
	./bin/test_phase1
	./bin/test_full

clean:
	rm -rf build bin

-include $(DEBUG_OBJS:.o=.d)
-include $(RELEASE_OBJS:.o=.d)
