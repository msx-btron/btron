# Plan: Compiling BTRON with `../c99` (TinyCC)

## 1. Compatibility & Target Matrix

An audit of all **609** `.c`/`.h` files in `src/` and `include/` plus an initial smoke test (`libstr.c`, `dp_core.c`, `forth_vm32.c` all compiled cleanly with `../c99/tcc -c`) shows BTRON is already ~98% C99-clean and well suited to TinyCC.

### Target Support Matrix

| BTRON Target | Architecture | `../c99` Compiler | Linker | Feasibility |
| :--- | :--- | :--- | :--- | :--- |
| **`posix` + Host Unit Tests** | Host (`arm64-osx` / `x86_64` / `arm64`) | `../c99/tcc` | Host `ld` or `tcc` | **Phase 1 (Immediate)** |
| **`uefi` / `pc98` / `qemu` / `sakamura`** | `x86_64` ELF64 | `../c99/x86_64-tcc` | `ld.lld` (with existing linker scripts) | **Phase 2** |
| **`arm64-elf` (`yoko4` / Pi 400)** | `aarch64` ELF64 | `../c99/arm64-tcc` | `ld.lld` (`src/cores/.../linker_arm64.ld`) | **Phase 3** |
| **`arm-elf` (`kernel` / Pi 2B) & `foma`** | `arm` EABI (ARM32) | `../c99/arm-tcc` | `ld.lld` | **Phase 4** |
| **`ps2` / `mips` / `m68k` / `picocalc`** | MIPS R5900 / M68K / Thumb-M0+ | *No TCC backend* | Keep existing `gcc`/`clang` | Out of scope for TCC |

> [!NOTE]
> TinyCC's `arm-gen.c` emits 32-bit ARM instructions (not Cortex-M Thumb-1/Thumb-2), and TinyCC has no MIPS or m68k code generators, so `picocalc`, `ps2`, `mips`, and `m68k` remain on their existing cross-compilers.

---

## 2. Known Compiler / Toolchain Deltas to Address

1. **Compiler Flags (`Makefile`)**
   - TinyCC rejects or ignores several Clang/GCC flags currently in `Makefile`:
     - Unsupported: `-Wextra`, `-std=c99` (TCC is C99 by default; `-std=` is accepted only for some values), `-ffp-contract=off`, `-mstrict-align`, `-mcpu=...`, `-fuse-ld=...`, `-MMD -MP` (TCC uses `-MD -MF` or skip depfiles when `CC_BACKEND=tcc`).
     - Action: Introduce a `TOOLCHAIN=tcc` (or `USE_C99=1`) switch in `Makefile` that sets `TCC_ROOT ?= ../c99`, `TCC_FLAGS = -B$(TCC_ROOT) -I$(TCC_ROOT)/src/include`, and strips Clang/GCC-only warning/codegen flags.

2. **Builtins & Attributes (Only 4 Builtins Across 609 Files)**
   - `__builtin_memcpy`, `__builtin_offsetof`, `__builtin_return_address`: natively supported by `../c99/tcc`.
   - `__builtin_assume_aligned(p, n)`: **not** in TCC — add a 3-line `#ifdef __TINYC__` shim (`#define __builtin_assume_aligned(p, ...) ((void *)(p))`) in `include/btron/types.h`.
   - `__attribute__((weak_import))` & `__attribute__((analyzer_noreturn))`: guard with `#ifndef __TINYC__` (use plain `__attribute__((weak))` and `__attribute__((noreturn))`).
   - `__attribute__((section(".btron.nocache"), aligned(64)))`: supported in TCC ELF output; verify alignment emission in `arm64-tcc` for V3D/DMA buffers.

3. **Inline Assembly & Architecture Startup**
   - **Host (`posix`)**: Almost zero inline asm; the main check is macOS SDK + Homebrew `SDL2` headers (`<SDL2/SDL.h>`) under `tcc` (macOS headers occasionally use Clang blocks `^` or `_Nonnull` qualifiers — guard or link via system `cc` if an Objective-C/Cocoa framework header is pulled in).
   - **x86_64 bare-metal (`uefi`/`pc98`/`qemu`)**: `outb`/`inb`/`outl`/`inl`/`pause` (`"a"`, `"Nd"` constraints) are supported by `i386-asm.c` in `../c99`. Verify 64-bit MSR/CR register asm (`rdmsr`, `wrmsr`, `mov %cr0`) and `.S` assembly startup files (either assemble `.S` with `clang`/`as` and compile `.c` with `x86_64-tcc`, or test `x86_64-tcc -c` on `.S`).
   - **AArch64 bare-metal (`yoko4` / Pi 400)**: `arm64-asm.c` in `../c99` supports standard A64 instructions and barriers (`dmb sy`, `dsb sy`, `isb`, `sev`, `wfe`, `msr`/`mrs`). Audit any exotic system-register encodings (`cntpct_el0`, `tcr_el1`, `mair_el1`, `sctlr_el1`) in `core_arm64.c` and keep `boot_arm64.S` assembled by `clang` or `arm64-tcc`.

4. **Linking & Runtime (`libtcc1.a` vs `src/rt/`)**
   - BTRON already ships its own cleanroom freestanding runtime (`src/rt/common/scalar/`, `math.c`, `mem.c`, `string.c`, `stdio.c`), which minimizes dependence on `libtcc1.a`.
   - For bare-metal ELF targets, compile `.c` -> `.o` with `$(ARCH)-tcc -c` and link with `ld.lld` using the existing `.ld` linker scripts (TCC's internal linker does not support custom bare-metal linker scripts with `ENTRY`, `AT(...)`, `.btron.nocache`, or `PHDRS`).
   - On macOS (`arm64-osx`), `tcc` can compile `.c` -> `.o` and link with `cc` (or `tcc` directly) for `-lSDL2 -framework Cocoa`.

---

## 3. Phased Execution Plan

### Phase 1: Host `posix` Build & `make test` with `../c99/tcc`
1. Add `USE_C99=1` (or `make CC=../c99/tcc`) support to `Makefile`:
   - Configure `TCC_ROOT ?= ../c99`, `-B$(TCC_ROOT) -I$(TCC_ROOT)/src/include`.
   - Filter out unsupported flags (`-Wextra`, `-ffp-contract=off`, `-MMD -MP`).
2. Add `#ifdef __TINYC__` compatibility shims in `include/btron/types.h` (`__builtin_assume_aligned`, `weak_import`).
3. Compile and run the standalone C99 test suites first (`test-forth-compiler`, `test-forth-ackermann`, `test-mx`, `test-fs`, `test-tad`, `test-mozc`, `test-wylie`, `test-tracker`, `test-deskclip`, `test-global-menu`, `test-gl-context`, `test-compositor`).
4. Compile all `COMMON_SRCS` + `core_posix.c` with `../c99/tcc -c`, link `btron-posix` (with SDL2/Cocoa), and verify headless + GUI boot.

### Phase 2: Bare-Metal `x86_64` (`qemu`, `sakamura`, `uefi`, `pc98`) with `../c99/x86_64-tcc`
1. Build cross-compiler in `../c99`: `make -C ../c99 cross-x86_64`.
2. Add `TCC_X86_64 = $(TCC_ROOT)/x86_64-tcc` option in BTRON `Makefile` for `.c` -> `.o`, keeping `ld.lld` and `.S` assembly intact.
3. Audit x86_64 inline asm (`inb`/`outb`/`lgdt`/`lidt`/`cpuid`/`rdtsc`) and `__attribute__((packed))` structs (ACPI/UEFI/VirtIO descriptors).
4. Verify boot in QEMU via `make run-qemu` / `make run-uefi` / `make run-pc98`.

### Phase 3: Bare-Metal `aarch64` (`arm64-elf` / `yoko4` / Pi 400) with `../c99/arm64-tcc`
1. Build cross-compiler in `../c99`: `make -C ../c99 cross-arm64`.
2. Add `TCC_ARM64 = $(TCC_ROOT)/arm64-tcc` option in `Makefile` for `ARM64_SRCS` -> `.arm64.o`, linking with `ld.lld` and `linker_arm64.ld`.
3. Verify `.btron.nocache` section placement, 64-byte alignment for V3D/DMA buffers, and AArch64 `mrs`/`msr`/`dmb` inline asm in `core_arm64.c` & `src/drivers/broadcom/`.
4. Verify end-to-end headless QEMU Pi 4B boot via `make test-yoko4` (all 15/15 markers).

### Phase 4: Bare-Metal `arm` (`arm-elf` / Pi 2B) with `../c99/arm-tcc`
1. Build cross-compiler in `../c99`: `make -C ../c99 cross-arm`.
2. Wire `TCC_ARM = $(TCC_ROOT)/arm-tcc` for `ARM32_SRCS` -> `.arm32.o`, linking with `ld.lld` and verifying `make test-kernel`.

### Phase 5: In-OS Self-Hosting Integration (Optional Stretch)
- Because `../c99/src/` is now cleanly organized with no `win32/` clutter and `libtcc` is ~200 KiB of pure C99, `../c99` can later be embedded or packaged onto `/SYS` as BTRON's native `c99` / `tcc` compiler alongside Forth and Mathematica.

---

## 4. Verification Criteria
- **Phase 1:** `make USE_C99=1 posix` and `make USE_C99=1 test` pass with 0 failures.
- **Phase 2:** `make USE_C99=1 qemu uefi pc98` link cleanly with `ld.lld` and boot in QEMU.
- **Phase 3:** `make USE_C99=1 test-yoko4` passes 15/15 Pi 4B serial boot markers.
- **Phase 4:** `make USE_C99=1 test-kernel` passes Pi 2B serial boot markers.

