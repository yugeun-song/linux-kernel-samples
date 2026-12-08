# SPDX-License-Identifier: 0BSD
HOST_KVER := $(shell uname -r)
KVER_AUTO := $(if $(filter undefined,$(origin KVER)),yes)
KDIR_AUTO := $(if $(filter undefined,$(origin KDIR)),yes)
KVER ?= $(HOST_KVER)
KDIR ?= /lib/modules/$(KVER)/build
ARCH ?=
CROSS_COMPILE ?=
LLVM ?=
VMLINUX ?=
PROFILE ?= debug
BIN_DIR := bin
COLUMN_LIMIT ?= 100
KDIR_SYMLINK_DIRS ?= /usr/src
MIN_KERNEL_VERSION := 6.12

ifneq ($(VMLINUX),)
ifneq ($(words $(filter 0 1,$(VMLINUX))) $(words $(VMLINUX)),1 1)
$(error VMLINUX takes 0 or 1, not '$(VMLINUX)')
endif
endif
ifneq ($(LLVM),)
ifneq ($(words $(filter 0 1 -% %/,$(LLVM))) $(words $(LLVM)),1 1)
$(error LLVM takes 0, 1, -<version>, or <dir>/, not '$(LLVM)')
endif
endif
ifneq ($(words $(filter debug release,$(PROFILE))) $(words $(PROFILE)),1 1)
$(error PROFILE takes debug or release, not '$(PROFILE)')
endif

ifeq ($(filter -j%,$(MAKEFLAGS)),)
MAKEFLAGS += -j$(shell nproc)
endif

KBUILD_FILES := $(wildcard */Kbuild */*/Kbuild)
SAMPLES := $(sort $(foreach k,$(KBUILD_FILES),\
	$(addprefix $(dir $(k)),$(patsubst %.o,%,\
	$(filter %.o,$(shell sed -n 's/^obj-m[[:space:]]*+=//p' '$(k)'))))))
ifeq ($(strip $(SAMPLES)),)
$(error no kernel sample modules found in Kbuild files)
endif

ifneq ($(word 2,$(MAKECMDGOALS)),)

.PHONY: $(MAKECMDGOALS) run-goals-in-order

$(MAKECMDGOALS): run-goals-in-order
	@:

run-goals-in-order:
	@set -e; \
	for goal in $(MAKECMDGOALS); do \
	    $(MAKE) --no-print-directory $$goal; \
	done

else

comma := ,
kinfo = $(patsubst $(1)=%,%,$(filter $(1)=%,$(KDIR_INFO)))

KERNEL_RELEASE := $(KVER)
ifeq ($(KVER_AUTO),yes)
ifeq ($(KDIR_AUTO),)
KERNEL_RELEASE :=
endif
endif
KERNEL_NATIVE := $(and $(KDIR_AUTO),$(KVER_AUTO))
TARGET_ORIGIN := $(if $(KERNEL_NATIVE),running kernel $(HOST_KVER),requested kernel tree)
KTREE := $(abspath $(or $(wildcard $(KDIR)),$(KDIR)))

NO_KTREE_GOALS := \
	clean clean-index distclean format format-check check-column-limit list help \
	sanitize debug release completion-list
ifneq ($(filter-out $(NO_KTREE_GOALS),$(or $(MAKECMDGOALS),all)),)
ifeq ($(wildcard $(KDIR)/Makefile),)
$(error $(TARGET_ORIGIN) has no kernel build tree at $(KDIR). Install the matching kernel headers or name KDIR=)
endif
KDIR_INFO := $(shell \
	python3 scripts/check-kernel-tree.py check --min-version $(MIN_KERNEL_VERSION) \
	    --arch '$(ARCH)' --cross '$(CROSS_COMPILE)' --llvm '$(LLVM)' \
	    --cc '$(if $(filter-out default undefined,$(origin CC)),$(CC))' \
	    --ld '$(if $(filter-out default undefined,$(origin LD)),$(LD))' \
	    --release '$(KERNEL_RELEASE)' $(if $(KERNEL_NATIVE),--native) '$(KTREE)')
ifneq ($(.SHELLSTATUS),0)
$(error $(KDIR_INFO))
endif
endif

ARCH := $(or $(ARCH),$(call kinfo,arch))
ifeq ($(CROSS_COMPILE)$(LLVM)$(filter-out default,$(origin CC)),)
CROSS_COMPILE := $(call kinfo,cross)
LLVM := $(call kinfo,llvm)
endif
KCC := $(or $(if $(filter-out default undefined,$(origin CC)),$(CC)),$(call kinfo,cc))

KBUILD_DIR := $(KTREE)
ifneq ($(KDIR_INFO),)
ifeq ($(call kinfo,symvers),vmlinux)
EXTRA_SYMBOLS := KBUILD_EXTRA_SYMBOLS='$(KTREE)/vmlinux.symvers'
TARGET_ORIGIN := $(TARGET_ORIGIN); exports from vmlinux.symvers
else ifeq ($(call kinfo,symvers),none)
KOBJ := $(CURDIR)/.kbuild/$(call kinfo,id)
ifneq ($(call kinfo,tools),)
$(error $(KTREE) was configured with another toolchain \
	($(subst $(comma), ,$(call kinfo,tools))), \
	so building vmlinux here would rewrite its configuration)
endif
ifeq ($(wildcard $(KOBJ)/obj/vmlinux.symvers),)
ifneq ($(VMLINUX),1)
$(error $(KTREE) has no Module.symvers or vmlinux.symvers, so the modules cannot be checked \
	against it; VMLINUX=1 builds vmlinux out of tree in .kbuild/ from its sources and .config)
endif
ifeq ($(call kinfo,sources),)
$(error $(KTREE) has no kernel sources, so vmlinux cannot be built for it)
endif
VMLINUX_SYMVERS := $(KOBJ)/obj/vmlinux.symvers
else ifneq ($(call kinfo,release),)
ifneq ($(call kinfo,release),$(shell cat '$(KOBJ)/obj/include/config/kernel.release'))
$(error $(KOBJ:$(CURDIR)/%=%) holds a different release than $(KTREE); remove it to rebuild)
endif
endif
KSRC := $(if $(call kinfo,clean),$(call kinfo,src),$(KOBJ)/src)
KBUILD_DIR := $(KOBJ)/obj
EXTRA_SYMBOLS := KBUILD_EXTRA_SYMBOLS='$(KOBJ)/obj/vmlinux.symvers'
TARGET_ORIGIN := $(TARGET_ORIGIN); vmlinux built in $(KOBJ:$(CURDIR)/%=%)
else ifeq ($(call kinfo,symvers),module)
else
$(error unexpected symvers state '$(call kinfo,symvers)' for $(KTREE))
endif
endif
ifneq ($(call kinfo,fallback),)
FALLBACK_NOTE := $(foreach f,$(subst $(comma), ,$(call kinfo,fallback)),\
	; $(firstword $(subst :, ,$(f))) is missing$(comma) using $(lastword $(subst :, ,$(f))))
TARGET_ORIGIN := $(TARGET_ORIGIN)$(FALLBACK_NOTE)
endif
ifneq ($(call kinfo,tools),)
TOOLS_NOTE := $(subst $(comma), ,$(call kinfo,tools))
TARGET_ORIGIN := $(TARGET_ORIGIN); toolchain differs from its config: $(TOOLS_NOTE)
endif
ifeq ($(call kinfo,elf)$(KOBJ),none)
TARGET_ORIGIN := $(TARGET_ORIGIN); no vmlinux or empty.o there to check the modules against
endif
SIGN ?= $(if $(filter $(HOST_KVER),$(call kinfo,release)),1,0)
ifneq ($(words $(filter 0 1,$(SIGN))) $(words $(SIGN)),1 1)
$(error SIGN takes 0 or 1, not '$(SIGN)')
endif

TOOLCHAIN := \
	$(if $(LLVM), LLVM=$(LLVM))$(if $(CROSS_COMPILE), CROSS_COMPILE=$(CROSS_COMPILE))$(if \
	$(KCC), CC=$(KCC))
MODULE_TOOLCHAIN := \
	$(if $(ARCH),ARCH='$(ARCH)') \
	$(if $(CROSS_COMPILE),CROSS_COMPILE='$(CROSS_COMPILE)') \
	$(if $(LLVM),LLVM='$(filter-out 0,$(LLVM))') $(if $(KCC),CC='$(KCC)') \
	$(if $(filter-out default undefined,$(origin LD)),LD='$(LD)')

KBUILD = $(MAKE) -C '$(KBUILD_DIR)' M='$(CURDIR)' $(MODULE_TOOLCHAIN) PROFILE='$(PROFILE)' \
	$(if $(filter debug,$(PROFILE)),W=1) $(EXTRA_SYMBOLS)
LLVM_OBJCOPY = $(filter %/,$(LLVM))llvm-objcopy$(filter -%,$(LLVM))
OBJCOPY = $(if $(filter-out 0,$(LLVM)),$(LLVM_OBJCOPY),$(CROSS_COMPILE)objcopy)
MODULE_TARGET = $(call kinfo,artifactarch)-linux-$(call kinfo,compiler)
MODULE_OUTPUT = $(BIN_DIR)/$(MODULE_TARGET)/$(PROFILE)

define finish_modules
	rel=$$(cat '$(KBUILD_DIR)/include/config/kernel.release') || exit 1; \
	dest='$(MODULE_OUTPUT)'/"$$rel"; \
	for ko in $(1); do \
	    python3 scripts/check-kernel-tree.py elf '$(KBUILD_DIR)' "$$ko" || exit 1; \
	    if [ '$(PROFILE)' = release ]; then \
	        if readelf -S "$$ko" | grep -q '\.debug_info'; then \
	            $(OBJCOPY) --only-keep-debug "$$ko" "$$ko.debug" && \
	            $(OBJCOPY) --strip-debug --add-gnu-debuglink="$$ko.debug" "$$ko" || exit 1; \
	        fi; \
	    else \
	        rm -f "$$ko.debug"; \
	    fi; \
	    if [ '$(SIGN)' = 1 ]; then \
	        sh scripts/sign-module.sh '$(KBUILD_DIR)/scripts/sign-file' \
	            MOK.priv MOK.der "$$ko" || exit 1; \
	    fi; \
	    install -Dm644 "$$ko" "$$dest/$$ko" || exit 1; \
	    if [ -f "$$ko.debug" ]; then \
	        install -Dm644 "$$ko.debug" "$$dest/$$ko.debug" || exit 1; \
	    fi; \
	done
endef

COMPDB = python3 scripts/clang-compdb.py --db compile_commands.json --kdir '$(KBUILD_DIR)' \
	--profile '$(PROFILE)' --headers --cscope cscope.files \
	--symlink-dirs '$(KDIR_SYMLINK_DIRS)' \
	$(if $(filter $(KOBJ)/src,$(KSRC)),--map '$(KSRC)=$(call kinfo,src)')
NO_REFRESH_GOALS := index compdb tags cscope cscope.files
REFRESH = $(if $(and $(wildcard compile_commands.json),\
	$(filter-out $(NO_REFRESH_GOALS),$(or $(MAKECMDGOALS),all))), \
	mv compile_commands.json compile_commands.json.old && \
	$(KBUILD) compile_commands.json > /dev/null && \
	$(COMPDB) --previous compile_commands.json.old,:)

.PHONY: all debug release sanitize index clean-index clean distclean format format-check \
	check-column-limit help list tags cscope cscope.files \
	compdb target $(SAMPLES) completion-list

all: | target $(VMLINUX_SYMVERS)
	$(KBUILD) modules
	@$(call finish_modules,$$(sed 's/\.o$$/.ko/' modules.order))
	@built=$$(wc -l < modules.order); \
	rel=$$(cat '$(KBUILD_DIR)/include/config/kernel.release'); \
	echo "=> $(PROFILE): $$built of $(words $(SAMPLES)) samples in $(MODULE_OUTPUT)/$$rel/"
	@$(REFRESH)

debug:
	@$(MAKE) --no-print-directory PROFILE=debug all

release:
	@$(MAKE) --no-print-directory PROFILE=release all

sanitize:
	@echo "=> sanitize: kernel modules take sanitizers from the target kernel config" \
	    "(CONFIG_KASAN, CONFIG_UBSAN, CONFIG_KCSAN); build against such a tree with KDIR="

index: compdb tags cscope

compdb: all
	@rm -f compile_commands.json
	@$(KBUILD) compile_commands.json > /dev/null
	@$(COMPDB)

target: | $(VMLINUX_SYMVERS)
	@printf '=> target: KVER=%s ARCH=%s PROFILE=%s (%s)\n' \
	    "$$(cat '$(KBUILD_DIR)/include/config/kernel.release')" '$(ARCH)$(TOOLCHAIN)' \
	    '$(PROFILE)' '$(TARGET_ORIGIN)'

$(SAMPLES): | target $(VMLINUX_SYMVERS)
	$(KBUILD) $@.ko
	@$(call finish_modules,$@.ko)
	@echo "=> $(PROFILE): $(MODULE_OUTPUT)/$$(cat '$(KBUILD_DIR)/include/config/kernel.release')/$@.ko"

ifneq ($(VMLINUX_SYMVERS),)
CHECK_VMLINUX = python3 scripts/check-kernel-tree.py check --min-version $(MIN_KERNEL_VERSION) \
	--arch '$(ARCH)' --release '$(call kinfo,release)' --elf '$(call kinfo,elf)' '$(KOBJ)/obj'
$(VMLINUX_SYMVERS):
	@echo "=> vmlinux: building for $(KTREE) in $(KOBJ) from its .config, the tree is only read"
	rm -rf '$(KOBJ)'
	mkdir -p '$(KOBJ)/obj'
ifeq ($(KSRC),$(KOBJ)/src)
	cp -a --reflink=auto '$(call kinfo,src)' '$(KSRC)'
	$(MAKE) -C '$(KSRC)' mrproper
endif
	cp '$(KTREE)/.config' '$(KOBJ)/obj/.config'
	$(MAKE) -C '$(KSRC)' O='$(KOBJ)/obj' $(MODULE_TOOLCHAIN) syncconfig
	@if ! cmp -s '$(KTREE)/.config' '$(KOBJ)/obj/.config'; then \
	    diff '$(KTREE)/.config' '$(KOBJ)/obj/.config' | grep '^[<>]' | head -n 8; \
	    rm -rf '$(KOBJ)'; \
	    echo "the configuration would change with this toolchain; refusing to build"; \
	    exit 1; \
	fi
	$(MAKE) -C '$(KSRC)' O='$(KOBJ)/obj' $(MODULE_TOOLCHAIN) vmlinux modules_prepare
	@if ! $(CHECK_VMLINUX) > /dev/null; then \
	    $(CHECK_VMLINUX); \
	    rm -rf '$(KOBJ)'; \
	    exit 1; \
	fi
endif

clean:
	@find . -path ./.git -prune -o -path ./.kbuild -prune -o -type f \( \
	    -name '*.o' -o -name '*.ko' -o -name '*.ko.debug' -o -name '*.mod' \
	    -o -name '*.mod.c' -o -name '.*.cmd' -o -name '*.order' -o -name Module.symvers \
	    -o -name '*.dwo' -o -name '*.gcno' \
	\) -exec rm -f {} +
	@rm -rf .kbuild .tmp_versions '$(BIN_DIR)'
	@echo "=> clean: removed the objects, modules, .ko.debug files, .kbuild/ and $(BIN_DIR)/"

clean-index:
	@rm -f compile_commands.json compile_commands.json.tmp cscope.files cscope.files.tmp \
	    tags cscope.out cscope.in.out cscope.po.out
	@echo "=> clean-index: removed compile_commands.json, tags and cscope.*"

distclean: clean clean-index
	@rm -rf .cache gmon.out perf.data perf.data.old uftrace.data uftrace.data.old \
	    core core.[0-9]* vgcore.[0-9]*
	@rm -f MOK.der MOK.priv
	@echo "=> distclean: removed .cache/, tool outputs and the signing key (MOK.der, MOK.priv)"

help:
	@printf '%s\n' \
	    'usage: make [goal ...] [VARIABLE=value ...]' \
	    '' \
	    'goals:' \
	    '  all           every registered sample with the PROFILE flags' \
	    '  debug         PROFILE=debug: -DDEBUG -g3, no inlining, stack protectors, gcov/kcov' \
	    '  release       PROFILE=release: kernel flags plus -g, debug info in .ko.debug' \
	    '  sanitize      explain where kernel sanitizers come from' \
	    '  index         compile_commands.json with the PROFILE flags, tags and cscope.out' \
	    '  compdb        compile_commands.json and cscope.files only (tags/cscope separate)' \
	    '  clean-index   remove compile_commands.json, tags and cscope.*' \
	    '  clean         remove the objects, modules, .ko.debug files, .kbuild/ and bin/' \
	    '  distclean     clean, clean-index, .cache/, tool outputs and the signing key' \
	    '  format        clang-format sources in place (format-check only checks)' \
	    '  check-column-limit' \
	    '                lines over $(COLUMN_LIMIT) columns (tab stops from .clang-format)' \
	    '  list          list the registered samples' \
	    '  <dir>/<name>  one sample, for example $(firstword $(SAMPLES))' \
	    '  help          print this help' \
	    '' \
	    'variables:' \
	    '  PROFILE=debug|release         mode for all and index (default debug)' \
	    '  KVER=<release>                kernel release under /lib/modules (default: running)' \
	    '  KDIR=<dir>                    kernel build tree instead of /lib/modules/KVER/build' \
	    '  ARCH=, CROSS_COMPILE=, LLVM=  target and toolchain, as in Kbuild (default: KDIR)' \
	    '  VMLINUX=0|1                   build vmlinux in .kbuild/ for a configured tree' \
	    '  SIGN=0|1                      sign modules with MOK.priv (default: 1 on running)' \
	    '' \
	    'Modules go in bin/<arch>-linux-<cc>/<profile>/<kernel-release>/.' \
	    'Tab completion: source scripts/shell-completion.sh in Bash or Zsh.' \
	    'Goals run in the order given. Variables also come from the environment.'

list:
	@for s in $(SAMPLES); do echo "$$s"; done

completion-list:
	@printf '%s\n' all debug release sanitize index compdb tags cscope clean-index clean \
	    distclean format format-check check-column-limit help list target $(SAMPLES) \
	    PROFILE=debug PROFILE=release KVER= KDIR= ARCH= CROSS_COMPILE= LLVM=0 LLVM=1 \
	    VMLINUX=0 VMLINUX=1 SIGN=0 SIGN=1

FIND_FORMAT_SRCS = $(patsubst ./%,%,$(shell \
	find . -path './.*' -prune -o \( -name '*.[ch]' ! -name '*.mod.c' \) -print 2> /dev/null \
	    | sort))
FORMAT_SRCS = $(or $(shell git ls-files -- '*.c' '*.h' 2> /dev/null),$(FIND_FORMAT_SRCS))

format:
	@clang-format -i $(FORMAT_SRCS)
	@echo "=> format: $(words $(FORMAT_SRCS)) files formatted in place"

format-check:
	@clang-format --dry-run --Werror $(FORMAT_SRCS)
	@echo "=> format-check: $(words $(FORMAT_SRCS)) files already formatted"

check-column-limit:
	@if ! command -v python3 > /dev/null 2>&1; then \
	    echo "=> check-column-limit: skipped, python3 not found"; \
	elif ! command -v clang-format > /dev/null 2>&1; then \
	    echo "=> check-column-limit: skipped, clang-format not found"; \
	else \
	    python3 -I scripts/check-column-limit.py '$(COLUMN_LIMIT)' clang-format \
	        $(FORMAT_SRCS); \
	fi

cscope.files: compdb

tags: cscope.files
	@if command -v ctags > /dev/null 2>&1; then \
	    grep '^/' cscope.files | ctags -R --exclude=.git --exclude=.cache --exclude=.kbuild \
	        --exclude='*.mod.c' --exclude=compile_commands.json -L - . && \
	    echo "=> tags: the repository and $$(grep -c '^/' cscope.files) kernel headers"; \
	else \
	    echo "=> tags: skipped, ctags not found"; \
	fi

cscope: cscope.files
	@if command -v cscope > /dev/null 2>&1; then \
	    cscope -bkqu -i cscope.files && \
	    echo "=> cscope.out: $$(wc -l < cscope.files) files"; \
	else \
	    echo "=> cscope.out: skipped, cscope not found"; \
	fi

endif
