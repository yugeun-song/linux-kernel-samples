# linux-kernel-samples

> **Disclaimer.** These are out-of-tree Linux kernel modules written for learning. A kernel-space bug can hang or panic the machine. Load them only in a throwaway VM or on a spare kernel you can afford to crash. Provided "as is" under 0BSD ([`LICENSE`](LICENSE)) with no warranty; you build, load, and run these modules at your own risk.

Runnable Linux kernel modules that each isolate one kernel mechanism (data structures, per-CPU kthreads, hardirqs, softirqs, workqueues, locking, atomic-context hazards, and debugfs) and explain their behavior through `dmesg` or debugfs files.

## Targets

- **Kernel**: Linux `>= 6.12` (tested against 6.18.63 LTS, 7.3, and 7.4-rc2).
- **Architectures**: `x86_64`, `arm64`, and `riscv64`.
- **Prerequisites**: target kernel headers (`linux-headers` on Arch, `linux-headers-$(uname -r)` on Debian/Ubuntu, `kernel-devel` on Fedora), C toolchain (GCC or Clang matching `KDIR`), `python3`, and root in a VM to load modules.

`scripts/check-kernel-tree.py` inspects `KDIR` before building, reads its architecture and toolchain from kbuild metadata (never writing to `KDIR`), and stops early if the tree is unusable or older than 6.12.

## Layout

Each sample lives at `<theme>/[<group>/]<name>.c` and uses an explicit
`obj-m` entry in its directory's `Kbuild`. The build copies finished modules
and separate debug files to `bin/<arch>-linux-<cc>/<profile>/<kernel-release>/`
with their original topic directories. Kbuild keeps its working files beside
the sources.

| Path | Contents |
|---|---|
| `data_structure/` | `container_of`, `list` (`list_head` operations) |
| `debug/` | `debugfs_demo` (enable or disable access to a stored message from the shell) |
| `smp/percpu/` | `percpu_parallel` (per-CPU counters + hotplug-safe smpboot kthreads) |
| `interrupts/hardirq/` | `hardirq`, `irq_none`, `disable_irq` |
| `interrupts/deferred/` | `tasklet`, `bh_workqueue` (6.9+), `workqueue_sample`, `threaded_irq`, `timer_softirq`, `net_rx_softirq` |
| `interrupts/concurrency/` | `interrupt_competition` (shared IRQ counter protected by `spin_lock_irqsave`) |
| `interrupts/danger/` | `sleep_in_hardirq_danger`, `sleep_in_softirq_danger` (deliberate atomic-context sleep demos, gated by debugfs) |
| `Kbuild`, `Makefile` | top-level kbuild dispatch and Make interface |
| `scripts/` | `profile.mk`, `check-kernel-tree.py`, `clang-compdb.py`, `check-column-limit.py`, `sign-module.sh` |

## Build and run

By default, the module uses the running kernel's exact release and build tree.
Install matching headers if the build reports that this tree is missing. Name a
different kernel with `KVER=` or `KDIR=`. The build checks the requested release,
architecture and toolchain before invoking Kbuild and reports incompatibilities.

`LLVM=1` or `CC=` may name another compiler than the one that built `KDIR`, for
example clang for a running kernel built with GCC. The samples then build against
a copy of `KDIR` reconfigured for that compiler in `.kbuild/`, and the build notes
that the modules assume a kernel built with it. Load them in a VM that runs that
kernel. With `VMLINUX=1`, a tree without `Module.symvers` may also have been
configured with another toolchain: vmlinux is then built in `.kbuild/` with the
toolchain in use, from a copy of the tree's `.config` adjusted to it.

Run `source scripts/shell-completion.sh` in Bash or Zsh from the repository,
then use Tab after `make` for goals, build targets and options such as
`PROFILE=`. Use `make help` for command descriptions.

With `argcomplete` installed, the same Bash or Zsh script enables Tab completion
for `./scripts/tools.py` when run from the checkout.


```bash
make                                     # build and sign all samples (debug profile, one job per CPU)
make release                             # release profile (.ko.debug split)
make <theme>/<sample>                    # build one sample, e.g. make data_structure/container_of
make KDIR=~/kernels/v6.18-arm64          # cross-build against another kernel tree (ARCH/toolchain auto-detected)
make LLVM=1                              # clang modules against a copy of KDIR reconfigured for clang
make KDIR=~/bsp/out VMLINUX=1            # build vmlinux out of tree in .kbuild/ when symvers are missing
make compdb                               # export compiler commands for editor tools
make help                                # all goals and variables
```

### Build types

`PROFILE` selects `debug` (default) or `release` via `scripts/profile.mk`. Both keep the target kernel's optimization level, tracing hooks (ftrace/kprobes/BTF/dynamic debug), and kernel sanitizers (`KASAN`/`UBSAN`/`KCSAN`). `-Wshadow` is omitted because kernel headers trigger it.

| Aspect | `debug` | `release` |
|---|---|---|
| `pr_debug()` / `dev_dbg()` | enabled (`-DDEBUG`) | off (switchable via dynamic debug) |
| DWARF | `-g3`, unused types kept, switches recorded | split into `<mod>.ko.debug` via `.gnu_debuglink` |
| Code shape | `-fno-inline -fno-optimize-sibling-calls -fno-builtin`, frame pointers | kernel defaults |
| Stack / sanitizers / coverage | `-fstack-protector-all`, pattern auto-init, `KASAN`/`KCSAN`/`KMSAN`/`UBSAN`, `GCOV`/`KCOV`, `W=1` | kernel defaults |

### Goals and variables

Goals: `all`, `debug`, `release`, `sanitize` (prints how kernel sanitizers work), `<dir>/<name>`, `index`, `compdb`, `tags`, `cscope`, `clean-index`, `clean`, `distclean`, `format`, `format-check`, `check-column-limit`, `list`, `help`.

Variables: `PROFILE=debug|release`, `KVER=<release>`, `KDIR=<dir>`, `ARCH=`, `CROSS_COMPILE=`, `LLVM=`, `VMLINUX=0|1`, `SIGN=0|1` (default `1` for the running kernel, `0` otherwise), `KDIR_SYMLINK_DIRS` (default `/usr/src`).

Modules for the running kernel are signed with a local `MOK.priv`/`MOK.der` key pair generated on first build (`make clean` and `make distclean` preserve the key). Under Secure Boot, enroll once with `sudo mokutil --import MOK.der`.

### Loading in a VM

Containers share the host kernel and do not isolate kernel modules. Test inside a throwaway VM or `virtme-ng` (`vng -r`):

```bash
sudo insmod "bin/x86_64-linux-gcc/debug/$(uname -r)/data_structure/container_of.ko"
dmesg | tail
sudo rmmod container_of
```

- `interrupts/danger/` modules load safely unarmed; arming them via debugfs (`danger_enabled=1`, `trigger=1`) intentionally sleeps in atomic context and will panic/hang the guest.
- `net_rx_softirq` logs every 16th inbound IPv4 TCP packet (e.g. repeated `curl http://127.0.0.1/`).
- Live module section addresses for `gdb` (`add-symbol-file`) are in `/proc/kallsyms`, `/proc/modules`, and `/sys/module/<name>/sections/.text`.

### Control access to a debugfs message

`debugfs_demo` needs `CONFIG_DEBUG_FS`. It creates two files under `/sys/kernel/debug/debugfs_demo`.

| File | Behavior |
|---|---|
| `message` | Read or replace the stored line of up to 62 bytes while enabled. The 64-byte capacity reserves one byte each for the trailing newline and NUL. Write a newline by itself to clear the message. It starts empty. |
| `enabled` | Read or write the enable state. It starts at `0`. Write `1` to allow message reads and writes or `0` to block them. |

`enabled` accepts exactly `0` or `1`, with an optional trailing newline. An invalid write leaves the enable state unchanged. Disabling access keeps the stored message.

```bash
make debug/debugfs_demo
mountpoint -q /sys/kernel/debug || sudo mount -t debugfs none /sys/kernel/debug
sudo insmod "bin/x86_64-linux-gcc/debug/$(uname -r)/debug/debugfs_demo.ko"
controls=/sys/kernel/debug/debugfs_demo
sudo cat "$controls/enabled"
sudo cat "$controls/message"              # EACCES, logged as action=disabled
printf '1\n' | sudo tee "$controls/enabled" >/dev/null
printf 'hello debugfs\n' | sudo tee "$controls/message" >/dev/null
sudo cat "$controls/message"
printf '0\n' | sudo tee "$controls/enabled" >/dev/null
sudo cat "$controls/message"              # EACCES, logged as action=disabled

sudo rmmod debugfs_demo
```

`sudo tee` opens the file with root permissions. Unloading `debugfs_demo` removes the files and discards their values.

Run `sudo dmesg -w` in a second terminal to watch the file operations. Each write logs one result. Reads log their result except when a nonzero request returns zero bytes at EOF. This skips the extra EOF check that `cat` makes after reading a value.

`ret` reports the transferred byte count or a negative kernel error code. The requested byte count appears last as `count`. Successful writes log the input as `data` with control characters escaped. A blocked message read or write returns `EACCES` and logs `action=disabled`. A missing path fails lookup with `ENOENT` before any file callback runs.

## Verification

- Use `python3 scripts/tools.py format-check` for formatting and `python3 scripts/tools.py check-column-limit` for the 100-column limit.
- Every built `.ko` is checked against the target kernel tree's ELF class, endianness, and machine by `scripts/check-kernel-tree.py elf`.
- `make compdb` builds `compile_commands.json` via `scripts/clang-compdb.py` (dropping GCC-only flags clang rejects and normalizing `/usr/src/linux` symlinks), and writes the header paths to `cscope.files`. Use `python3 scripts/tools.py index` to build `tags` and `cscope.out`. `.clangd` disables `UnusedIncludes` for kernel internal header false positives.

## Writing a sample

Create `<theme>/[<group>/]<name>.c` starting with `/* SPDX-License-Identifier: 0BSD */` and `#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt`, use `MODULE_LICENSE("Dual BSD/GPL")` for GPL-compatible exports, and register `obj-m += <name>.o` in the directory's `Kbuild` (which begins with `include $(KBUILD_EXTMOD)/scripts/profile.mk`). Gate optional configs with `ifdef CONFIG_...` in `Kbuild`.

## Coding style

Follows [`c-programming/docs/coding-style.en.md`](https://github.com/yugeun-song/c-programming/blob/main/docs/coding-style.en.md) ([Korean edition](https://github.com/yugeun-song/c-programming/blob/main/docs/coding-style.ko.md)) with Linux kernel 8-column hard tabs and kernel API conventions (`pr_fmt`, `module_init`, `MODULE_*`, `u64`, `atomic_t`, `-errno`). The two modules in `interrupts/danger/` deliberately sleep in atomic context and carry comments warning humans and AI agents not to fix them.

## License

[0BSD](LICENSE). Every source and build file carries `SPDX-License-Identifier: 0BSD`.
