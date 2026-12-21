# Shared build used by each command. Compilers are supplied by the caller.
.DEFAULT_GOAL := all
.DELETE_ON_ERROR:
OUT ?= build
REPAIR ?= $(abspath ../repair-lang/build/langc)
ERRAND ?= $(HOME)/.local/bin/langc
RUSTC ?= $(shell command -v rustc)
BINDIR ?= $(HOME)/.local/bin
CC ?= cc
CFLAGS ?= -O2
FLAGS = -std=c99 -Wall -Wextra -Wswitch-enum -Icore/src -Icore -Isrc -I$(OUT)
CORE = $(wildcard core/src/workflows/*.c) core/src/mcp_json.c core/src/store/hash.c
HEADERS = core/src/workflows/workflow.h core/src/mcp.h core/src/store/hash.h
POLICIES = core/workflows/mutation.lang core/workflows/review.lang core/workflows/proposal.lang
RULES = round-zero symmetric-limit inclusive-range checked-add
EMBEDDED = $(OUT)/workflow-policy.inc $(addprefix $(OUT)/wf-rule-,$(addsuffix .inc,$(RULES)))
TEST_SRC = test/check.c core/src/workflows/io.c core/src/mcp_json.c core/src/store/hash.c

.PHONY: all check check-sanitize check-compilers install
all: $(OUT)/$(TOOL)

$(OUT):
	mkdir -p "$@"

check-compilers: | $(OUT)
	test -x "$(REPAIR)"
	test -x "$(ERRAND)"
	ln -sf "$(abspath $(REPAIR))" "$(OUT)/langc"

$(OUT)/repair-runner: core/workflows/runner.lang $(ERRAND) | check-compilers
	"$(ERRAND)" check --json "$<"
	"$(ERRAND)" fmt --check "$<"
	"$(ERRAND)" build "$<" main -o "$@"

$(OUT)/embed: core/gen/embed.c | $(OUT)
	$(CC) $(CFLAGS) -std=c99 -Wall -o $@ $<

$(OUT)/wf-rule-%.inc: core/workflows/library/%.lang $(OUT)/embed $(REPAIR) | check-compilers
	"$(REPAIR)" check --json "$<"
	$(OUT)/embed $< $@

$(OUT)/workflow-policy.inc: $(POLICIES) $(OUT)/embed $(REPAIR) | check-compilers
	cat $(POLICIES) > $(OUT)/workflow-policy.lang
	"$(REPAIR)" check --json $(OUT)/workflow-policy.lang
	$(OUT)/embed $(OUT)/workflow-policy.lang $@

$(OUT)/$(TOOL): $(CORE) $(HEADERS) $(wildcard src/*.c src/*.h src/*.inc) $(EMBEDDED) core/tool.mk Makefile | $(OUT)/repair-runner
	$(CC) $(FLAGS) $(CFLAGS) -o $@ $(CORE) $(wildcard src/*.c) $(LDFLAGS)

$(OUT)/check: $(TEST_SRC) $(HEADERS) core/test.h $(wildcard test/*.inc) core/tool.mk Makefile | $(OUT)
	$(CC) $(FLAGS) $(CFLAGS) -o $@ $(TEST_SRC) $(LDFLAGS)

check: all $(OUT)/check
	$(OUT)/check $(CHECK_ARGS)
	env PATH="$(abspath $(OUT)):$(PATH)" $(TOOL) --help > /dev/null

check-sanitize:
	$(MAKE) OUT=build/ubsan CFLAGS="-O1 -g -fsanitize=undefined -fno-sanitize-recover=undefined" check

# Only create a new link. Keep the build directory in place after install.
install: all
	mkdir -p "$(BINDIR)"
	ln -s "$(abspath $(OUT)/$(TOOL))" "$(BINDIR)/$(TOOL)"
