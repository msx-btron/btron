====================
DND Cabinet
====================

# B-System Cabinet Per-Instance Context, Async Drag-and-Drop Protocol & Haiku-Style Stacked File Copy Operations

## Goal

1. Give every **Cabinet (`vobj_manager`) window instance** its own isolated context (no shared global state), enabling multiple side-by-side Cabinet windows with independent directories, scrollbars, selections, menus, and drag-and-drop targets.
2. Upgrade B-System's **Drag-and-Drop (DnD) protocol** into a canonical, minimal-primitive, async-capable OS protocol with a formal state machine (`capture`, `drag`, `move`, `release`, `cancel`), aligned 1:1 with the OCaml oracle ([hypermedia_dnd_model.ml](file:///Users/tonpa/depot/msx-btron/btron/verify/models/hypermedia_dnd_model.ml)) and Coq/Rocq proofs ([hypermedia_dnd_properties.v](file:///Users/tonpa/depot/msx-btron/btron/verify/models/hypermedia_dnd_properties.v)).
3. Extract and unify the **Async File Copying Engine & Progress Bar** from [b_installer.c](file:///Users/tonpa/depot/msx-btron/btron/src/apps/volumes/b_installer.c) into a reusable B-System OS service (`BTRON_COPY_MGR`) with its own low-priority preemptive copying task (`file_copy_task`) and cooperative fallback.
4. Build the **File Operations Status Dialog** in the look and feel of **Haiku OS Stacked File Copy Operations**, dynamically stacking concurrent/queued copy & move operations with per-row glossy progress bars, live throughput/ETA, Pause/Resume, and Cancel controls.

All C code strictly adheres to **NASA/JPL Rule 3** (100% static fixed-capacity pools, zero dynamic heap allocation).

---

## 1. Canonical Async Drag-and-Drop Protocol & Formal Verification

### 1.1 Minimal Primitive Base & State Machine

To cover all B-System OS use cases (Cabinet↔Cabinet copy/move/link, Cabinet→Clarity frame/canvas embedding, Cabinet→Editor/Paint/Browser open, Desktop→Cabinet, Window→Volume) with a minimal orthogonal base, we decouple the **Pointer/Gesture FSM** from **Async Transfer Execution**:

```mermaid
stateDiagram-v2
    [*] --> DND_IDLE
    DND_IDLE --> DND_CAPTURED : capture(src_wnd, payload, anchor)
    DND_CAPTURED --> DND_IDLE : release() [Click, no transfer]
    DND_CAPTURED --> DND_IDLE : cancel() [ESC / destroy]
    DND_CAPTURED --> DND_DRAGGING : drag() / move(dist >= threshold)
    DND_DRAGGING --> DND_HOVERING : move(pos) [target accepts op]
    DND_HOVERING --> DND_HOVERING : move(pos) [same or new target]
    DND_HOVERING --> DND_DRAGGING : move(pos) [no target / rejected]
    DND_DRAGGING --> DND_IDLE : release() [Drop on canvas -> DND_TX]
    DND_HOVERING --> DND_IDLE : release() [Drop on target -> DND_TX]
    DND_DRAGGING --> DND_IDLE : cancel()
    DND_HOVERING --> DND_IDLE : cancel()
```

#### Five Canonical Primitives (`include/btron/dnd.h`, `src/desktop/window/dnd.c`)
1. `btron_dnd_capture(ID src_wnd, const BTRON_DND_PAYLOAD *payload, H anchor_x, H anchor_y)`
   Transitions `IDLE -> CAPTURED` without showing a ghost badge yet. Eliminates ad-hoc `s_cab_mouse_down` tracking in applications.
2. `btron_dnd_drag(H x, H y)` *(also auto-promoted inside `btron_dnd_move` once `dx² + dy² >= DND_DRAG_THRESHOLD_SQ`)*
   Transitions `CAPTURED -> DRAGGING`. Existing `btron_dnd_begin(...)` is preserved as a convenience wrapper (`capture` + immediate `drag`) so all existing callers and tests (`test_clarity_hypermedia.c`) remain 100% compatible.
3. `btron_dnd_move(H x, H y, ID target_wndid, ID target_slot, BTRON_DND_OP op)`
   Updates pointer coordinates, handles threshold promotion from `CAPTURED`, emits target enter/leave transitions when `target_wndid` changes, and transitions between `DRAGGING` and `HOVERING`.
4. `btron_dnd_release(H x, H y, BTRON_DND_TX *out_tx)`
   Atomically transitions **any** state back to `DND_IDLE` (guaranteeing no stranded capture or hover) and returns `BTRON_DND_RELEASE_RESULT`:
   - `DND_REL_NONE` (from `IDLE`)
   - `DND_REL_CLICK` (from `CAPTURED` — pointer released before threshold; no transfer emitted)
   - `DND_REL_DROP_CANVAS` (from `DRAGGING` — fills immutable `BTRON_DND_TX`)
   - `DND_REL_DROP_TARGET` (from `HOVERING` — fills immutable `BTRON_DND_TX` with `tx_id`, `source_wndid`, `target_wndid`, `target_slot`, `op`, `payload`, `drop_pos`)
5. `btron_dnd_cancel(void)` / `btron_dnd_cancel_if_wnd(ID wndid)`
   Transitions any state to `DND_IDLE` and notifies the previously hovered target via `EV_DND_LEAVE`. Automatically called on `BTRON_KEY_ESCAPE`, right-click, or `cls_wnd()` of the source/target window.

#### Event Protocol Integration (`include/btron/event.h`, `src/desktop/window/wnd.c`, `src/apps/workbench/main.c`, `src/apps/workbench/workbench.c`)
- Add 4 non-breaking event types to `EV_TYPE` in [event.h](file:///Users/tonpa/depot/msx-btron/btron/include/btron/event.h):
  - `EV_DND_OVER`: dispatched to `find_wnd_at(x, y)` during `DRAGGING`/`HOVERING`. Target inspects `btron_dnd_get()`, highlights its drop zone, and calls `btron_dnd_set_target_offer(wnd->id, slot, op)`.
  - `EV_DND_LEAVE`: dispatched to the previous `target_wndid` when the cursor leaves it or drag is cancelled, clearing any hover highlight.
  - `EV_DND_DROP`: dispatched to the drop target on `release` with `evt->data = (VW)&tx`. Synchronous targets (e.g., Clarity) commit inline; asynchronous targets (e.g., Cabinet) hand `tx` to `btron_file_copy_enqueue(...)` and return immediately.
- Route DnD uniformly in **both** `wnd_mgr_handle_event()` ([wnd.c](file:///Users/tonpa/depot/msx-btron/btron/src/desktop/window/wnd.c)) for bare-metal/UEFI/PS2/ARM64/m68k and `posix_comp_drain()` ([main.c](file:///Users/tonpa/depot/msx-btron/btron/src/apps/workbench/main.c)) for POSIX SDL.
- Render the ghost badge (including action pill `+ Copy` / `→ Move` / `~ Link` / `×`) in **both** `workbench_render()` ([workbench.c](file:///Users/tonpa/depot/msx-btron/btron/src/apps/workbench/workbench.c)) and `posix_comp_render()` ([main.c](file:///Users/tonpa/depot/msx-btron/btron/src/apps/workbench/main.c)).

### 1.2 Formal Verification Alignment (`hypermedia_dnd_model.ml` & `hypermedia_dnd_properties.v`)

- **[MODIFY] [verify/models/hypermedia_dnd_model.ml](file:///Users/tonpa/depot/msx-btron/btron/verify/models/hypermedia_dnd_model.ml)**
  - Extend `dnd_state` with `Captured of robj * (int * int)` and add `dnd_op = OpNone | OpCopy | OpMove | OpLink | OpEmbed`.
  - Add `dnd_capture`, `dnd_drag`, `dnd_move` (with threshold check & target negotiation), `dnd_release` (returning `release_result * dnd_state`), and `dnd_cancel`, while keeping `dnd_begin` and `dnd_drop` as verified projections over them.
  - Add executable oracle invariants (7..10): capture-release click is a no-op, threshold promotion, self-drop rejection (same dir / self-ancestor), and async `DND_TX` handoff leaves FSM in `Idle`.
- **[MODIFY] [verify/models/hypermedia_dnd_properties.v](file:///Users/tonpa/depot/msx-btron/btron/verify/models/hypermedia_dnd_properties.v)**
  - Mirror `DND_Captured`, `dnd_op`, `dnd_capture`, `dnd_drag`, `dnd_move`, `dnd_release`, and `dnd_cancel` in Coq/Rocq with **zero axioms and zero `Admitted`**.
  - Prove new theorems alongside all existing theorems:
    - `dnd_capture_preserves_inv`
    - `dnd_captured_release_is_noop` (click without drag never mutates state or emits a transfer)
    - `dnd_release_returns_idle` (all 4 states land in `DND_Idle`)
    - `dnd_no_stranded_capture_or_hover`
    - `dnd_cancel_returns_idle`
    - `dnd_self_drop_rejected` (target equal to source rejects destructive copy/move)
  - Verify with `coqc` / `rocq` and `ocamlc` via `verify/models/verify_models.sh`.

---

## 2. Per-Instance Cabinet Context (`src/apps/cabinet/vobj_manager.c`)

- **[MODIFY] [src/apps/cabinet/vobj_manager.c](file:///Users/tonpa/depot/msx-btron/btron/src/apps/cabinet/vobj_manager.c)**
  - Move all static mouse/scrollbar globals (`s_cab_mouse_down`, `s_cab_down_x`, `s_cab_down_y`, `s_sbar_dragging`, `s_sbar_drag_y`, `s_sbar_drag_off`) into `CABINET_EXPLORER`, plus per-instance fields:
    - `BOOL in_use;`
    - `WND *wnd;`
    - `BOOL dnd_hover_wnd;` (highlight drop border when another Cabinet or item hovers over this window)
    - `int dnd_hover_folder_idx;` (highlight specific subfolder row/tile when hovering directly over a folder)
  - Replace `static CABINET_EXPLORER g_cabinet;` with a static pool `static CABINET_EXPLORER s_cab_pool[CAB_MAX_INSTANCES];` (`CAB_MAX_INSTANCES = 8`).
  - Bind each window via `wnd->user_data = (VW)cab;` and attach `wnd->destroy = destroy_vobj_manager;` which clears `cab->in_use = FALSE` and calls `btron_dnd_cancel_if_wnd(wnd->id)`.
  - Thread `CABINET_EXPLORER *cab` through all internal Cabinet functions (`paint_vobj_manager`, `handle_vobj_manager_event`, `vobj_menu_open`, `cab_scroll_get`, `cab_sbar_layout`, `cab_set_offset_clamped`, `cab_grid_keep_visible`, `cab_grid_navigate`, `cab_sync_menu_state`, `cabinet_go_back`, `cabinet_go_forward`, `cabinet_go_home`).
  - Maintain `s_cab_default` (first active slot, falling back to slot 0) so existing test hooks (`cabinet_handle_click`, `cabinet_go_home`, `cabinet_current_dir`) in `verify/tests/test_tad_browser.c` continue to work without modification.
  - Cascade newly opened Cabinet windows (`+28px, +24px` per open instance) and update each window's title dynamically with its current folder/volume label.
  - **Native B-System DnD in Cabinet**:
    - **Drag Source**: On `EV_BUT_DOWN` on a non-`..` item, call `btron_dnd_capture(wnd->id, &payload, evt->pos.x, evt->pos.y)` (carrying `robj_id`, `type`, `is_dir`, `name`, `path`, `source_dir`).
    - **Drop Target**:
      - On `EV_DND_OVER`: hit-test whether cursor is over a subfolder item or the window's current directory body; resolve destination directory; reject self-drops (`src_dir == dst_dir` or `dst_dir` inside `src_path`); offer `DND_OP_COPY` (or `DND_OP_MOVE` if Shift held) via `btron_dnd_set_target_offer(...)` and invalidate window to draw Haiku/BTRON drop-target highlight ring.
      - On `EV_DND_LEAVE`: clear `cab->dnd_hover_wnd` and `cab->dnd_hover_folder_idx`, invalidate window.
      - On `EV_DND_DROP`: enqueue an async copy/move job into `btron_file_copy_enqueue(...)`, passing destination directory and source path/FID.
  - Expose `cabinet_refresh_dir(const char *dir_path)` to automatically reload and invalidate every open Cabinet instance currently displaying `dir_path` (or source dir on Move) when an async copy job completes.

---

## 3. Unified Async File Copy Engine & Haiku OS Stacked Copy Operations Dialog

### 3.1 Unified Async File Copy Engine (`include/btron/file_copy.h`, `src/desktop/window/file_copy.c`)

- **[NEW] `include/btron/file_copy.h`** & **[NEW] `src/desktop/window/file_copy.c`**
  - **Shared Data Model (NASA/JPL Rule 3 static pool)**:
    - `BTRON_COPY_MAX_JOBS = 8` concurrent/stacked jobs in `BTRON_COPY_MGR`.
    - `BTRON_COPY_MAX_ITEMS = 512` items per job (`BTRON_COPY_ITEM`: `src_path`, `dst_path`, `src_fid`, `size_bytes`, `work_weight`, `is_dir`, `name`).
    - `BTRON_COPY_JOB` embeds `BTRON_PROGRESS_BAR progress_bar` directly from [progress_bar.h](file:///Users/tonpa/depot/msx-btron/btron/include/btron/progress_bar.h).
    - Per-job state: `COPY_JOB_FREE | COPY_JOB_SCANNING | COPY_JOB_RUNNING | COPY_JOB_PAUSED | COPY_JOB_DONE | COPY_JOB_CANCELLED | COPY_JOB_ERROR`.
    - Per-job metrics: `total_files`, `copied_files`, `total_bytes`, `copied_bytes`, `total_work`, `done_work`, `start_ms`, `bytes_per_sec`, `eta_sec`, `volatile BOOL pause_requested`, `volatile BOOL cancel_requested`, `volatile BOOL ui_dirty`.
  - **Unified Transfer Backends**:
    - **Native B-System Volumes (`Volume *` / BFS)**: uses `fs_copy_file_vol`, `fs_add_vobj_link_vol`, `vol_sync` (unified with `b_installer.c`).
    - **Hosted POSIX (`BTRON_HOSTED`)**: recursive directory scanner + chunked 16 KB incremental `fread`/`fwrite` copy per step (so large files smoothly advance the progress bar and respond immediately to Pause/Cancel).
    - **Move semantics**: when `op == COPY_OP_MOVE`, removes source only after verified copy completion.
  - **Async Preemptive Task + Cooperative Fallback**:
    - `btron_file_copy_spawn_task()` spawns a single low-priority worker task (`"file_copy"`, `itskpri = 24`, `stksz = 16384`) via `cre_tsk` / `sta_tsk` that round-robins across active `RUNNING` jobs (giving true concurrent Haiku-style stacked progress!) and yields `dly_tsk(20)` per slice.
    - `btron_file_copy_ui_tick()` repaints the Status window when `ui_dirty` is set, steps jobs cooperatively when `cre_tsk` is unavailable, and auto-compacts completed rows after a brief grace period.
    - Wired into `btron_desktop_step()` ([main.c](file:///Users/tonpa/depot/msx-btron/btron/src/apps/workbench/main.c)) and bare-metal loop ([core_boot.c](file:///Users/tonpa/depot/msx-btron/btron/src/cores/core_boot.c)).
  - **Installer Unification ([b_installer.c](file:///Users/tonpa/depot/msx-btron/btron/src/apps/volumes/b_installer.c))**:
    - Share `btron_copy_calc_work_weight()` and `btron_copy_format_metrics()` from `file_copy.h` so Installer and Cabinet File Copy use the exact same linear work-weight and progress-bar formatting logic while preserving `test_b_installer.c`.

### 3.2 Haiku OS Stacked File Copy Operations Dialog

- Implemented in `src/desktop/window/file_copy.c` (window `"File Operations — Status"`, auto-opened on first enqueue):
  - **Haiku OS Tracker Status Look & Feel** adapted to BTRON Meishi 3D bevels (`#E8E5DC` warm card face, `#FBF9F5` ivory inset bar well, Haiku glossy steel-blue fill `#2B608A` / `#6EAEE8` specular, `#C89B3C` amber when paused):
    - Fixed width `440px`, dynamic height `N * 78px + 12px` (clamped to max 6 visible rows) that grows and shrinks cleanly via `rsz_wnd()` as jobs are stacked and completed.
    - Each stacked row renders:
      1. **Top Row**: Action label (`"Copying 'b-system' to '/ANDERS'"` / `"Moving 4 items..."`) + right-aligned item count (`"12 / 48 items"`).
      2. **Middle Row**: Unified `BTRON_PROGRESS_BAR` (barber-pole stripes while scanning, glossy steel-blue fill while copying) flanked on the right by two crisp 24×22 3D bevel icon buttons:
         - **Pause / Resume** (`||` / `▶`)
         - **Cancel / Stop** (`×`)
      3. **Bottom Row**: Current file path (left, truncated with leading `...`) + live speed & ETA (`"2.4 MB/s — 2s left"` or `"Paused"` / `"Done"` / `"Error: ..."`).
      4. **Row Divider**: 1px shadow + 1px highlight horizontal rule between stacked operations.
  - Auto-closes when all stacked operations complete cleanly; stays open if any operation ends in `COPY_JOB_ERROR` so the user can inspect and dismiss it.

---

## 4. Build System & Verification Plan

### Build Updates
- **[MODIFY] [Makefile](file:///Users/tonpa/depot/msx-btron/btron/Makefile)**: Add `src/desktop/window/file_copy.c` to all desktop/workbench/test target lists alongside `src/desktop/window/dnd.c`.

### Automated Verification
1. **Formal Verification (OCaml + Coq/Rocq)**:
   - Run `verify/models/verify_models.sh` (or directly `ocamlc` on `hypermedia_dnd_model.ml` and `coqc` on `hypermedia_dnd_properties.v`) — verify 0 axioms, 0 `Admitted`, all invariants pass.
2. **Existing Regression Tests**:
   - Build & run `test_tad_browser`, `test_clarity_hypermedia`, and `test_b_installer` to confirm 100% backwards compatibility.
3. **New Unit & Integration Tests (`verify/tests/test_cabinet_dnd_copy.c`)**:
   - **Per-Instance Cabinet Isolation**: Open 2 Cabinet instances, navigate each to different directories, verify independent `current_dir`, `selected_idx`, `scroll_offset`, and clean slot release on `cls_wnd()`.
   - **DnD State Machine & Protocol**: Test `capture -> release` (click, no drop), `capture -> drag -> move -> leave -> hover -> release` (emits `DND_TX`, returns `DND_IDLE`), `ESC` cancel, window-destroy cancel, and self-drop rejection.
   - **Stacked Async File Copy**: Enqueue 2 concurrent file/directory copy jobs (including Pause/Resume and Cancel on one while the other finishes), step to completion, verify destination file contents match byte-for-byte, verify `Move` removes source only on success, and verify Cabinet refresh hook fires.
4. **Full POSIX Workbench Build**:
   - Compile the POSIX workbench binary to ensure zero warnings/errors across `main.c`, `workbench.c`, `wnd.c`, `dnd.c`, `file_copy.c`, `vobj_manager.c`, `clarity.c`, and `b_installer.c`.

====================
DND Automation
====================

# Automated Forth File Copy & Cabinet Demo Plan (`dnd.fth`)

## Goal
Adjust `/SYS` and `/ANDERS` volume sizes for live multi-megabyte File Copy testing, extend B-System A-Forth (`forthc` / `forth_vm32` / `forth_verifier` / `forth_disassembler`) with a minimal, canonical set of Cabinet, Multi-Selection, Async File Copy, and Filesystem Integrity bytecodes, and deliver a compact, self-contained automated demo script [dnd.fth](file:///Users/tonpa/depot/msx-btron/btron/assets/forth/dnd.fth) runnable as:

```sh
$ forthc dnd.fth
$ forth dnd.fbc
```

The script works identically across **`posix`**, **`yoko4` (ARM64 Pi 4B/400)**, and **`uefi` (x86_64 SMP)** builds, relying only on `/SYS` and `/ANDERS` (plus `/MSX` automatically if mounted), placing Cabinet windows according to the **Golden Section ($\varphi \approx 1.618$)**, balancing **big** and **small** files in multi-selection copies so stacked Haiku File Operations dialogs stay visibly active, and periodically cleaning up & verifying filesystem integrity in the console.

---

## 1. Volume Size Adjustments (`posix`, `yoko4`, `uefi`)

| Volume | Current Size | New Size | Free Space | ARM64 RAM Slot (`arm64_mem.h`) | UEFI Partition (`mk_uefi_storage.py`) |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `/SYS` (`btron_sys.vol`) | 12 MiB (`-b 12288`) | **16 MiB** (`-b 16384`) | ~12.5 MiB | `0x03000000` (16 MiB — exact fit) | Partition 2 (24 MiB — fits) |
| `/ANDERS` (`btron_anders.vol`) | 1 MiB (`-b 1024`) | **12 MiB** (`-b 12288`) | ~11.8 MiB | `0x07400000` (expand `BTRON_RAM_ANDERS_SIZE` 1 MiB → **12 MiB**, ends at `0x08000000` before `BTRON_RAM_QUAKE_HUNK`) | Partition 3 (24 MiB — fits) |
| `/MSX` (`btron_msx.vol`) | 32 MiB (`-b 32768`) | **32 MiB** (unchanged) | ~11.6 MiB | `0x05400000` (32 MiB — exact fit) | Optional (auto-detected if present) |

### Files to Update
- [Makefile](file:///Users/tonpa/depot/msx-btron/btron/Makefile):
  - `btron_sys.vol`: `-n 512 -b 16384` (16 MiB)
  - `btron_anders.vol`: `-n 512 -b 12288` (12 MiB)
- [arm64_mem.h](file:///Users/tonpa/depot/msx-btron/btron/include/btron/arm64_mem.h):
  - Update `BTRON_RAM_ANDERS_SIZE` from `(1024UL * 1024UL)` to `(12288UL * 1024UL)` (`0x07400000..0x07FFFFFF`, zero overlap with `BTRON_RAM_QUAKE_HUNK` at `0x08000000`).
- [tool_mk_pi400_payload.py](file:///Users/tonpa/depot/msx-btron/btron/scripts/tool_mk_pi400_payload.py):
  - Update `/ANDERS` slot size comment/cap from 1 MiB to 12 MiB so Pi 400 payload images match.
- [core_posix.c](file:///Users/tonpa/depot/msx-btron/btron/src/cores/core_posix.c):
  - Keep `/SYS` and `/ANDERS` mounted; optionally mount `downloads/btron_msx.vol` if present so `posix` can also exercise `/MSX` when available.
- [manifest.txt](file:///Users/tonpa/depot/msx-btron/btron/tools/manifest.txt) & [manifest_ps2.txt](file:///Users/tonpa/depot/msx-btron/btron/tools/manifest_ps2.txt):
  - Package `assets/forth/dnd.fth` as `/SYS/dnd.fth` alongside `mars.fth`.

---

## 2. Minimal A-Forth Automation Bytecode Extension

Extend the existing `FORTH_TOK_PFX_VENDOR` (`0x06`) table in the clean `0x40..0x4A` range — keeping the opcode base minimal (11 primitives), stack-verified by `forth_verifier.c`, and readable in `forth_disassembler.c`:

| Sub-Token | Forth Word | Stack Effect | Semantics |
| :--- | :--- | :--- | :--- |
| `0x40` | `CAB-OPEN` | `( addr u -- wnd )` | Open a new Cabinet instance at directory `(addr, u)` (e.g. `"/SYS"`, `"/ANDERS"`, `"/MSX/msx"`); returns `WND*` handle (or `0`). |
| `0x41` | `CAB-PLACE` | `( wnd x y w h -- )` | Move & resize Cabinet window (`mov_wnd` + `rsz_wnd` + `top_wnd` + `inval_wnd`) to Golden-Section coordinates. |
| `0x42` | `CAB-COUNT` | `( wnd -- n )` | Return number of selectable items in Cabinet instance `wnd`. |
| `0x43` | `CAB-ITEM-SIZE` | `( wnd idx -- bytes )` | Return byte size of item `idx` (`-1` if directory or `".."`) so Forth can balance **big** (`>= 32 KiB`) and **small** (`< 32 KiB`) files. |
| `0x44` | `CAB-SEL-CLEAR` | `( wnd -- )` | Clear multi-selection in Cabinet instance `wnd`. |
| `0x45` | `CAB-SEL-ADD` | `( wnd idx -- )` | Add item `idx` to Cabinet instance `wnd`'s multi-selection and repaint highlight. |
| `0x46` | `CAB-COPY-SEL` | `( src-wnd dst-addr dst-u -- job-id )` | Enqueue an async multi-selection batch copy of all selected items in `src-wnd` into destination directory `(dst-addr, dst-u)` via `btron_file_copy_enqueue_batch()`, popping up the stacked Haiku File Operations dialog. |
| `0x47` | `COPY-STATUS` | `( -- active errors )` | Return count of active copy jobs and count of error jobs across the copy pool. |
| `0x48` | `VOL-INFO` | `( addr u -- free-kb total-kb )` | Return `(free_blocks, total_blocks)` in KiB for mounted volume `(addr, u)`, or `(0, 0)` if not mounted (used to detect `/MSX` and trigger cleanup). |
| `0x49` | `VOL-CHECK` | `( addr u -- errs )` | Run read-only B-System filesystem integrity check on volume `(addr, u)`: validates volume header magic, FID table bounds, used-block bitmap consistency, and root/staging directory link readability; returns `0` if clean. |
| `0x4A` | `VOL-CLEAN` | `( addr u -- removed )` | Clean copied test files inside a staging subdirectory (e.g. `"/SYS/dnd_tmp"`, `"/ANDERS/dnd_tmp"`) using `del_fil` / link removal + `vol_sync` to reclaim space safely without touching system files. |

> [!NOTE]
> Closing a Cabinet window reuses the existing `WND-CLOSE` (`0x21`) opcode! And yielding while keeping the compositor & Haiku progress bars animating smoothly reuses the existing `MS` (`0x2B`) opcode (`dly_tsk`).

### Files to Update for Forth Extension
- [forth_def.h](file:///Users/tonpa/depot/msx-btron/btron/include/btron/forth_def.h): Add `FORTH_VEND_CAB_*`, `FORTH_VEND_COPY_STATUS`, `FORTH_VEND_VOL_*` (`0x40..0x4A`).
- [forth_vm32.h](file:///Users/tonpa/depot/msx-btron/btron/include/btron/forth_vm32.h) & [forth_vm32.c](file:///Users/tonpa/depot/msx-btron/btron/src/languages/forth/forth_vm32.c): Add callback pointers on `ForthVM`, dispatch `0x40..0x4A`, and register primitive words via `dict_create_prim2`.
- [forth_verifier.c](file:///Users/tonpa/depot/msx-btron/btron/src/languages/forth/forth_verifier.c): Add exact stack-effect entries for `0x40..0x4A` so `forthc dnd.fth` passes strict static verification.
- [forth_disassembler.c](file:///Users/tonpa/depot/msx-btron/btron/src/languages/forth/forth_disassembler.c): Add mnemonic names for `0x40..0x4A`.
- [vobj_manager.c](file:///Users/tonpa/depot/msx-btron/btron/src/apps/cabinet/vobj_manager.c): Export clean C helpers (`open_vobj_manager_window_at(dir)`, `cabinet_wnd_item_count`, `cabinet_wnd_item_size`, `cabinet_wnd_sel_clear`, `cabinet_wnd_sel_add`, `cabinet_wnd_copy_sel_to`).
- [file.c](file:///Users/tonpa/depot/msx-btron/btron/src/fs/file.c): Add `fs_vol_check_integrity(Volume *v)` and `fs_clean_staging_dir_vol(Volume *v, const char *dir_name)` (reclaims data blocks, header blocks, FIDs, and `RT_LINK` records cleanly inside a dedicated staging folder).
- [forth_compiler.c](file:///Users/tonpa/depot/msx-btron/btron/src/languages/forth/forth_compiler.c): Wire the `ForthVM` callbacks with weak fallbacks (so standalone CLI `forthc` still builds cleanly without desktop).

---

## 3. Golden Section ($\varphi$) Layout & `assets/forth/dnd.fth` Design

### Golden Section ($\varphi \approx 1.618$) Window Placement
On the standard `1024×768` desktop (usable area `x: 96..1008`, `y: 34..748`, `W=912`, `H=714`):
- Using integer $\varphi$ ratio `618 / 1000` and `382 / 1000`:
  - **Slot 0 (Primary Source Cabinet — Left Golden Major)**: `(96, 36, 548, 434)` ($W \approx 912 \times 0.60$, $H \approx 714 \times 0.61$)
  - **Slot 1 (Secondary Source / Staging Cabinet — Right Golden Minor)**: `(656, 36, 352, 434)` ($W \approx 912 \times 0.386$)
  - **Slot 2 (Destination Cabinet — Bottom Golden Strip)**: `(96, 482, 548, 266)` ($H \approx 714 \times 0.373$)
  - **Slot 3 (Extra / `/MSX` Cabinet — Bottom-Right Golden Cell)**: `(656, 482, 352, 266)`
  - The Haiku **File Operations — Status** dialog floats cleanly at `(180, 120)` / top-most over the Golden intersection without hiding all Cabinet viewports.

### Automated Demo Loop in `assets/forth/dnd.fth`
1. **Volume Discovery**: Probes `/SYS`, `/ANDERS`, and `/MSX` via `VOL-INFO` and logs mounted sizes + free space to console.
2. **PRNG (`RAND`)**: Compact 32-bit LCG (`seed * 1103515245 + 12345`).
3. **Golden-Section Cabinet Choreography**:
   - Opens 2–3 Cabinet instances pointing to randomly chosen source/destination locations (`/SYS`, `/ANDERS/foundations/logic`, `/ANDERS/foundations/mltt`, `/MSX/msx`, `/MSX/tbios`, plus staging folders `/SYS/dnd_tmp`, `/ANDERS/dnd_tmp`, `/MSX/dnd_tmp`) and places them in Golden-Section slots.
4. **Balanced Multi-Selection (Big + Small Files)**:
   - Scans `0 .. CAB-COUNT - 1` using `CAB-ITEM-SIZE`:
     - Picks 1–2 **big files** (`>= 32768` bytes, e.g. `mars_height.bin`, `MARS.ROM`, `AUREL_VAULT.rom`) and 2–3 **small files** (`1..32767` bytes, e.g. `.fth`, `.txt`, `.anders.txt`, `MSX_LOGO.rom`).
     - Highlights them visibly in the Cabinet via `CAB-SEL-CLEAR` + `CAB-SEL-ADD`, pauses briefly (`250 MS`) so humans see the multi-selection highlight, then triggers `CAB-COPY-SEL` to enqueue stacked operations!
5. **Stacked Dialog Visibility & Periodic Space Reclamation + FS Integrity Check**:
   - Launches 2 overlapping multi-selection copy batches across different Cabinet pairs so multiple stacked Haiku progress bars animate simultaneously.
   - Polls `COPY-STATUS` with `120 MS` yields until active count drains (checking `KEY?` for `q`/`ESC` early exit).
   - Whenever any volume's free space drops below `3072 KiB` (or every 3 rounds), runs `VOL-CLEAN` on its `dnd_tmp` staging folder, prints reclaimed KiB, and runs `VOL-CHECK` on every mounted volume, printing `[OK]` / `[ERR]` integrity status to console.
   - Closes old Cabinets cleanly (`WND-CLOSE`) and opens fresh ones at rotated Golden-Section slots on the next round.

---

## 4. Cross-Target Coverage & Verification

| Target | Build Command | Verification |
| :--- | :--- | :--- |
| **Standalone Forth Compiler** | `make forthc` | `./forthc assets/forth/dnd.fth -o /tmp/dnd.fbc` compiles & passes static stack verifier with 0 errors |
| **POSIX Desktop** | `make posix` / `make all` | Boots with `/SYS` (16 MiB), `/ANDERS` (12 MiB), and optional `/MSX`; `forthc dnd.fth` + `forth dnd.fbc` runs live |
| **yoko4 (ARM64 Pi 4B/400)** | `make arm64-elf` | `.bss` stays strictly below `.nocache` (`0x2490000`); `/SYS` (16 MiB), `/MSX` (32 MiB), `/ANDERS` (12 MiB) all fit in RAM map |
| **UEFI (x86_64 SMP)** | `make uefi` | `/SYS` (16 MiB) and `/ANDERS` (12 MiB) fit in 24 MiB partitions; `forthc`/`forth` run cleanly in GTerm |
| **Automated Test Suites** | `make test` | Add Forth `dnd.fth` compile + VM verification + `fs_vol_check_integrity` + `fs_clean_staging_dir_vol` unit tests; 100% pass |

