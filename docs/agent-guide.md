# linux-kernel-samples

Out-of-tree Linux kernel modules for learning the kernel by doing. Each
sample isolates one theme (a struct, function or macro) as a module that
you build, `insmod`, observe in `dmesg` and `rmmod`.

- Read `README.md` first. "Building" lists the make goals and variables.
  "Writing a sample" says where a sample lives and how its directory's
  `Kbuild` registers it; a source that no `Kbuild` names is not built.
  "Coding style" lists the rules that `.clang-format` and `.editorconfig`
  cannot express.
- Build every sample with `make`, or one with `make <theme>/<sample>`.
  Check the formatting with `make format-check`. The top-level `Makefile`
  defines these goals, and `make help` lists the others.
- C sources follow the c-programming coding style with the kernel's
  indentation: hard tabs, 8 columns wide. The kernel API keeps its own
  conventions, and the license lines differ from the kernel's (`README.md`,
  "Coding style").
- The build stops for a target kernel older than 6.12
  (`MIN_KERNEL_VERSION` in `Makefile`). `README.md`, "Other kernels and
  architectures", names the kernels that the samples are checked against.
- Building is harmless, but a loaded module can crash the machine. Load
  a module only in a throwaway VM (`README.md`, "In a VM"), and arm the
  `interrupts/danger/` samples only there.

## 6. Fail fast at dead ends

When a dispatch enumerates a closed set of cases — across preprocessor
branches (`#if`/`#elif`), C control flow (`if`/`else if`, `switch`), build
scripts (CMake, Make), or helper scripts — do not end the chain at
`else if` or omit `default`. Terminate it with an explicit `else` or
`default` branch that logs or prints the diagnostic context (the offending
value, state, or configuration) and fails immediately (`#error`, `abort`,
non-zero exit, or `FATAL_ERROR`). Crashing clearly with the cause is
better than continuing in an undefined or half-working state. Leave
optional filters and binary feature toggles out of this rule when falling
through is the intended normal path.
