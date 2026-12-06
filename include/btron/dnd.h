/*
 * B-System (BTRON 3.20) Canonical Async Direct-Manipulation Drag-and-Drop Protocol
 *
 * Formal companion:
 *   - verify/models/hypermedia_dnd_model.ml   (OCaml executable oracle)
 *   - verify/models/hypermedia_dnd_properties.v (Coq/Rocq zero-axiom proofs)
 *
 * State Machine (4 states, 5 minimal primitives):
 *   DND_IDLE -> DND_CAPTURED  : btron_dnd_capture()
 *   DND_CAPTURED -> DND_DRAGGING : btron_dnd_drag() or threshold in btron_dnd_move()
 *   DND_DRAGGING <-> DND_HOVERING : btron_dnd_move() + target offer negotiation
 *   ANY -> DND_IDLE           : btron_dnd_release() (emits immutable BTRON_DND_TX)
 *   ANY -> DND_IDLE           : btron_dnd_cancel()  (no transfer emitted)
 */

#ifndef _BTRON_DND_H_
#define _BTRON_DND_H_

#include <btron/types.h>
#include <btron/vobj.h>
#include <btron/dp.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BTRON_DND_THRESHOLD_SQ  25  /* 5px squared drag initiation threshold */
#define BTRON_DND_MAX_BATCH     64  /* Static multi-select DnD batch cap (NASA/JPL Rule 3) */

typedef enum {
    DND_STATE_IDLE = 0,
    DND_STATE_CAPTURED,
    DND_STATE_DRAGGING,
    DND_STATE_HOVERING
} BTRON_DND_STATE;

typedef enum {
    DND_OP_NONE = 0,
    DND_OP_COPY,
    DND_OP_MOVE,
    DND_OP_LINK,
    DND_OP_EMBED
} BTRON_DND_OP;

typedef enum {
    DND_REL_NONE = 0,
    DND_REL_CLICK,
    DND_REL_DROP_CANVAS,
    DND_REL_DROP_TARGET
} BTRON_DND_RELEASE_RESULT;

typedef struct {
    ID        robj_id;
    BOOL      is_dir;
    char      name[64];
    char      path[256];
} BTRON_DND_BATCH_ITEM;

typedef struct {
    ID                   robj_id;
    VOBJ_TYPE            type;
    BOOL                 is_dir;
    char                 name[64];
    char                 path[256];
    char                 source_dir[256];
    int                  batch_count;
    BTRON_DND_BATCH_ITEM batch[BTRON_DND_MAX_BATCH];
} BTRON_DND_PAYLOAD;

/* Immutable async drop transaction envelope handed off on release */
typedef struct {
    UW                tx_id;
    ID                source_wndid;
    ID                target_wndid;
    ID                target_slot;    /* App-defined sub-target (e.g. frame ID or folder index, -1=canvas) */
    BTRON_DND_OP      op;
    H                 drop_x;
    H                 drop_y;
    BTRON_DND_PAYLOAD payload;
} BTRON_DND_TX;

typedef struct {
    BOOL            active;          /* TRUE iff state == DRAGGING || state == HOVERING */
    BTRON_DND_STATE state;
    UW              session_id;
    ID              source_wndid;
    ID              target_wndid;
    ID              target_slot;
    BTRON_DND_OP    requested_op;    /* Modifier-derived intent (default COPY, Shift=MOVE, Ctrl=LINK) */
    BTRON_DND_OP    offered_op;      /* Target-negotiated accepted op (DND_OP_NONE = rejected) */
    ID              robj_id;
    VOBJ_TYPE       type;
    BOOL            is_dir;
    char            name[64];
    char            path[256];
    char            source_dir[256];
    int             batch_count;
    BTRON_DND_BATCH_ITEM batch[BTRON_DND_MAX_BATCH];
    H               drag_x;
    H               drag_y;
    H               start_x;
    H               start_y;
} BTRON_DND;

/* ── Canonical 5-Primitive Async DnD Protocol ─────────────────────────── */

void                     btron_dnd_init(void);

/* 1. CAPTURE: Pointer down on draggable object (IDLE -> CAPTURED) */
void                     btron_dnd_capture(ID source_wndid, const BTRON_DND_PAYLOAD *payload,
                                           H anchor_x, H anchor_y, BTRON_DND_OP requested_op);

/* 2. DRAG: Explicit promotion CAPTURED -> DRAGGING */
void                     btron_dnd_drag(H x, H y);

/* 3. MOVE: Pointer movement with threshold auto-promotion & target tracking.
 *    Returns TRUE if a visible drag (DRAGGING/HOVERING) is now active. */
BOOL                     btron_dnd_move(H x, H y, ID target_wndid, ID target_slot, BTRON_DND_OP offered_op);

/* 4. RELEASE: Atomically returns FSM to IDLE and populates immutable out_tx on drop */
BTRON_DND_RELEASE_RESULT btron_dnd_release(H x, H y, BTRON_DND_TX *out_tx);

/* 5. CANCEL: Abort any active capture/drag/hover back to IDLE */
void                     btron_dnd_cancel(void);
void                     btron_dnd_cancel_if_wnd(ID wndid);

/* Target negotiation helper called by window event handler during EV_DND_OVER */
void                     btron_dnd_set_target_offer(ID target_wndid, ID target_slot, BTRON_DND_OP op);
void                     btron_dnd_set_requested_op(BTRON_DND_OP op);

/* Canonical self-drop & descendant-drop guard for directory targets */
BTRON_DND_OP             btron_dnd_negotiate_dir(const char *src_dir, const char *src_path,
                                                 BOOL src_is_dir, const char *dst_dir,
                                                 BTRON_DND_OP requested);

/* ── State Queries & Rendering ────────────────────────────────────────── */

BTRON_DND_STATE          btron_dnd_get_state(void);
BOOL                     btron_dnd_is_captured(void);
BOOL                     btron_dnd_is_active(void);
const BTRON_DND*         btron_dnd_get(void);
void                     btron_dnd_render_ghost(GDEV *dev);

/* ── Legacy Compatibility Wrappers (Clarity & existing unit tests) ────── */

void                     btron_dnd_begin(ID source_wndid, ID robj_id, VOBJ_TYPE type,
                                         const char *name, const char *path, H start_x, H start_y);
void                     btron_dnd_update(H x, H y);
void                     btron_dnd_end(void);

#ifdef __cplusplus
}
#endif

#endif /* _BTRON_DND_H_ */
