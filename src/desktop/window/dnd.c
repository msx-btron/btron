/*
 * B-System (BTRON 3.20) Canonical Async Direct-Manipulation Drag-and-Drop Implementation
 *
 * Matches verify/models/hypermedia_dnd_model.ml and hypermedia_dnd_properties.v.
 * NASA/JPL Rule 3: 100% static state, zero heap allocation.
 */

#include <btron/dnd.h>
#include <btron/troncode.h>
#include <btron/libc_shim.h>

static BTRON_DND g_dnd;
static UW        g_dnd_next_tx = 1;

static void dnd_strlcpy(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t i = 0;
    while (src[i] && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int dnd_dist_sq(H x1, H y1, H x2, H y2) {
    int dx = (int)x1 - (int)x2;
    int dy = (int)y1 - (int)y2;
    return dx * dx + dy * dy;
}

static void dnd_reset_to_idle(void) {
    g_dnd.active       = FALSE;
    g_dnd.state        = DND_STATE_IDLE;
    g_dnd.source_wndid = 0;
    g_dnd.target_wndid = 0;
    g_dnd.target_slot  = -1;
    g_dnd.requested_op = DND_OP_NONE;
    g_dnd.offered_op   = DND_OP_NONE;
    g_dnd.robj_id      = 0;
    g_dnd.is_dir       = FALSE;
    g_dnd.name[0]      = '\0';
    g_dnd.path[0]      = '\0';
    g_dnd.source_dir[0]= '\0';
    g_dnd.batch_count  = 0;
}

void btron_dnd_init(void) {
    memset(&g_dnd, 0, sizeof(BTRON_DND));
    g_dnd.state       = DND_STATE_IDLE;
    g_dnd.target_slot = -1;
    g_dnd_next_tx     = 1;
}

void btron_dnd_capture(ID source_wndid, const BTRON_DND_PAYLOAD *payload,
                       H anchor_x, H anchor_y, BTRON_DND_OP requested_op) {
    if (!payload) return;
    dnd_reset_to_idle();
    g_dnd.state        = DND_STATE_CAPTURED;
    g_dnd.active       = FALSE;
    g_dnd.session_id   = g_dnd_next_tx++;
    if (g_dnd_next_tx == 0) g_dnd_next_tx = 1;
    g_dnd.source_wndid = source_wndid;
    g_dnd.target_wndid = 0;
    g_dnd.target_slot  = -1;
    g_dnd.requested_op = (requested_op == DND_OP_NONE) ? DND_OP_COPY : requested_op;
    g_dnd.offered_op   = DND_OP_NONE;
    g_dnd.robj_id      = payload->robj_id;
    g_dnd.type         = payload->type;
    g_dnd.is_dir       = payload->is_dir;
    dnd_strlcpy(g_dnd.name, sizeof(g_dnd.name), payload->name);
    dnd_strlcpy(g_dnd.path, sizeof(g_dnd.path), payload->path);
    dnd_strlcpy(g_dnd.source_dir, sizeof(g_dnd.source_dir), payload->source_dir);
    int bc = payload->batch_count;
    if (bc < 0) bc = 0;
    if (bc > BTRON_DND_MAX_BATCH) bc = BTRON_DND_MAX_BATCH;
    g_dnd.batch_count = bc;
    for (int i = 0; i < bc; i++) {
        g_dnd.batch[i].robj_id = payload->batch[i].robj_id;
        g_dnd.batch[i].is_dir  = payload->batch[i].is_dir;
        dnd_strlcpy(g_dnd.batch[i].name, sizeof(g_dnd.batch[i].name), payload->batch[i].name);
        dnd_strlcpy(g_dnd.batch[i].path, sizeof(g_dnd.batch[i].path), payload->batch[i].path);
    }
    g_dnd.start_x      = anchor_x;
    g_dnd.start_y      = anchor_y;
    g_dnd.drag_x       = anchor_x;
    g_dnd.drag_y       = anchor_y;
}

void btron_dnd_drag(H x, H y) {
    if (g_dnd.state == DND_STATE_CAPTURED) {
        g_dnd.state  = DND_STATE_DRAGGING;
        g_dnd.active = TRUE;
        g_dnd.drag_x = x;
        g_dnd.drag_y = y;
    }
}

BOOL btron_dnd_move(H x, H y, ID target_wndid, ID target_slot, BTRON_DND_OP offered_op) {
    if (g_dnd.state == DND_STATE_IDLE) return FALSE;

    if (g_dnd.state == DND_STATE_CAPTURED) {
        if (dnd_dist_sq(x, y, g_dnd.start_x, g_dnd.start_y) < BTRON_DND_THRESHOLD_SQ) {
            return FALSE;
        }
        g_dnd.state  = DND_STATE_DRAGGING;
        g_dnd.active = TRUE;
    }

    g_dnd.drag_x = x;
    g_dnd.drag_y = y;
    if (target_wndid != 0 && offered_op != DND_OP_NONE) {
        g_dnd.state        = DND_STATE_HOVERING;
        g_dnd.target_wndid = target_wndid;
        g_dnd.target_slot  = target_slot;
        g_dnd.offered_op   = offered_op;
    } else {
        g_dnd.state        = DND_STATE_DRAGGING;
        g_dnd.target_wndid = target_wndid;
        g_dnd.target_slot  = -1;
        g_dnd.offered_op   = DND_OP_NONE;
    }
    return TRUE;
}

void btron_dnd_set_target_offer(ID target_wndid, ID target_slot, BTRON_DND_OP op) {
    if (g_dnd.state != DND_STATE_DRAGGING && g_dnd.state != DND_STATE_HOVERING) return;
    if (target_wndid != 0 && op != DND_OP_NONE) {
        g_dnd.state        = DND_STATE_HOVERING;
        g_dnd.target_wndid = target_wndid;
        g_dnd.target_slot  = target_slot;
        g_dnd.offered_op   = op;
    } else {
        g_dnd.state        = DND_STATE_DRAGGING;
        g_dnd.target_wndid = target_wndid;
        g_dnd.target_slot  = -1;
        g_dnd.offered_op   = DND_OP_NONE;
    }
}

void btron_dnd_set_requested_op(BTRON_DND_OP op) {
    if (g_dnd.state != DND_STATE_IDLE && op != DND_OP_NONE) {
        g_dnd.requested_op = op;
    }
}

BTRON_DND_RELEASE_RESULT btron_dnd_release(H x, H y, BTRON_DND_TX *out_tx) {
    BTRON_DND_STATE prev = g_dnd.state;
    BTRON_DND_RELEASE_RESULT res = DND_REL_NONE;

    if (out_tx) memset(out_tx, 0, sizeof(*out_tx));

    if (prev == DND_STATE_IDLE) {
        return DND_REL_NONE;
    }
    if (prev == DND_STATE_CAPTURED) {
        dnd_reset_to_idle();
        return DND_REL_CLICK;
    }

    res = (prev == DND_STATE_HOVERING) ? DND_REL_DROP_TARGET : DND_REL_DROP_CANVAS;
    if (out_tx) {
        out_tx->tx_id           = g_dnd.session_id;
        out_tx->source_wndid    = g_dnd.source_wndid;
        out_tx->target_wndid    = g_dnd.target_wndid;
        out_tx->target_slot     = g_dnd.target_slot;
        out_tx->op              = (prev == DND_STATE_HOVERING) ? g_dnd.offered_op : g_dnd.requested_op;
        out_tx->drop_x          = x;
        out_tx->drop_y          = y;
        out_tx->payload.robj_id = g_dnd.robj_id;
        out_tx->payload.type    = g_dnd.type;
        out_tx->payload.is_dir  = g_dnd.is_dir;
        dnd_strlcpy(out_tx->payload.name, sizeof(out_tx->payload.name), g_dnd.name);
        dnd_strlcpy(out_tx->payload.path, sizeof(out_tx->payload.path), g_dnd.path);
        dnd_strlcpy(out_tx->payload.source_dir, sizeof(out_tx->payload.source_dir), g_dnd.source_dir);
        out_tx->payload.batch_count = g_dnd.batch_count;
        for (int i = 0; i < g_dnd.batch_count && i < BTRON_DND_MAX_BATCH; i++) {
            out_tx->payload.batch[i] = g_dnd.batch[i];
        }
    }

    /* Theorem dnd_release_returns_idle: FSM unconditionally lands in DND_STATE_IDLE */
    dnd_reset_to_idle();
    return res;
}

void btron_dnd_cancel(void) {
    dnd_reset_to_idle();
}

void btron_dnd_cancel_if_wnd(ID wndid) {
    if (wndid == 0 || g_dnd.state == DND_STATE_IDLE) return;
    if (g_dnd.source_wndid == wndid || g_dnd.target_wndid == wndid) {
        dnd_reset_to_idle();
    }
}

BTRON_DND_OP btron_dnd_negotiate_dir(const char *src_dir, const char *src_path,
                                     BOOL src_is_dir, const char *dst_dir,
                                     BTRON_DND_OP requested) {
    if (!dst_dir || requested == DND_OP_NONE) return DND_OP_NONE;
    if (src_dir && strcmp(src_dir, dst_dir) == 0) {
        return DND_OP_NONE;
    }
    if (src_is_dir && src_path && src_path[0]) {
        size_t slen = strlen(src_path);
        if (strcmp(src_path, dst_dir) == 0) return DND_OP_NONE;
        if (strncmp(dst_dir, src_path, slen) == 0 && dst_dir[slen] == '/') {
            return DND_OP_NONE;
        }
    }
    return requested;
}

BTRON_DND_STATE btron_dnd_get_state(void) {
    return g_dnd.state;
}

BOOL btron_dnd_is_captured(void) {
    return (g_dnd.state == DND_STATE_CAPTURED) ? TRUE : FALSE;
}

BOOL btron_dnd_is_active(void) {
    return g_dnd.active;
}

const BTRON_DND* btron_dnd_get(void) {
    return &g_dnd;
}

/* ── Legacy Compatibility Wrappers ────────────────────────────────────── */

void btron_dnd_begin(ID source_wndid, ID robj_id, VOBJ_TYPE type,
                     const char *name, const char *path, H start_x, H start_y) {
    BTRON_DND_PAYLOAD p;
    memset(&p, 0, sizeof(p));
    p.robj_id = robj_id;
    p.type    = type;
    p.is_dir  = FALSE;
    dnd_strlcpy(p.name, sizeof(p.name), name);
    dnd_strlcpy(p.path, sizeof(p.path), path);
    btron_dnd_capture(source_wndid, &p, start_x, start_y, DND_OP_COPY);
    btron_dnd_drag(start_x, start_y);
}

void btron_dnd_update(H x, H y) {
    if (g_dnd.active) {
        g_dnd.drag_x = x;
        g_dnd.drag_y = y;
    }
}

void btron_dnd_end(void) {
    dnd_reset_to_idle();
}

/* ── Ghost Badge Rendering with Action Pill ───────────────────────────── */

void btron_dnd_render_ghost(GDEV *dev) {
    if (!dev || !g_dnd.active) return;

    const char *op_tag = "";
    COLOR op_col = (COLOR)0xFF2B608A;
    if (g_dnd.state == DND_STATE_HOVERING) {
        switch (g_dnd.offered_op) {
            case DND_OP_COPY:  op_tag = " +Copy";  op_col = (COLOR)0xFF167C3B; break;
            case DND_OP_MOVE:  op_tag = " ->Move"; op_col = (COLOR)0xFF2B608A; break;
            case DND_OP_LINK:  op_tag = " ~Link";  op_col = (COLOR)0xFF7A4B9E; break;
            case DND_OP_EMBED: op_tag = " +Embed"; op_col = (COLOR)0xFF0055AA; break;
            default:           op_tag = "";        break;
        }
    }

    char label[112];
    if (g_dnd.batch_count > 1) {
        snprintf(label, sizeof(label), "%s (+%d)%s", g_dnd.name, g_dnd.batch_count - 1, op_tag);
    } else {
        snprintf(label, sizeof(label), "%s%s", g_dnd.name, op_tag);
    }
    int text_len = (int)strlen(label);
    int badge_w  = 34 + text_len * 8;
    if (badge_w < 88) badge_w = 88;
    if (badge_w > 320) badge_w = 320;
    int badge_h = 24;

    int gx = g_dnd.drag_x + 14;
    int gy = g_dnd.drag_y + 14;

    if (gx + badge_w >= (int)dev->width) gx = (int)dev->width - badge_w - 4;
    if (gy + badge_h >= (int)dev->height) gy = (int)dev->height - badge_h - 4;
    if (gx < 2) gx = 2;
    if (gy < 2) gy = 2;

    /* Shadow */
    RECT shadow = { (H)(gx + 2), (H)(gy + 2), (H)(gx + badge_w + 2), (H)(gy + badge_h + 2) };
    fill_rec(dev, &shadow, (COLOR)0x40000000);

    /* Badge Background (Warm Ivory / Ice Blue) */
    RECT bg = { (H)gx, (H)gy, (H)(gx + badge_w), (H)(gy + badge_h) };
    COLOR bg_col = g_dnd.is_dir ? (COLOR)0xFFFFF4DC
                 : (g_dnd.type == VOBJ_TYPE_DRAW) ? (COLOR)0xFFFFF6E8
                 : (COLOR)0xFFEDF5FF;
    fill_rec(dev, &bg, bg_col);

    /* Outline */
    COLOR border_col = (g_dnd.state == DND_STATE_HOVERING) ? op_col : (COLOR)0xFF003366;
    set_col(dev, border_col, COLOR_WHITE);
    drw_rec(dev, &bg);

    /* Icon prefix badge */
    RECT icon_box = { (H)(gx + 3), (H)(gy + 3), (H)(gx + 18), (H)(gy + badge_h - 3) };
    COLOR icon_bg = g_dnd.is_dir ? (COLOR)0xFFD08C2E
                  : (g_dnd.type == VOBJ_TYPE_DRAW) ? (COLOR)0xFFCC6600
                  : (COLOR)0xFF0055AA;
    fill_rec(dev, &icon_box, icon_bg);

    /* Title + optional batch count & action pill */
    drw_tc_string(dev, (H)(gx + 22), (H)(gy + 4), label, (COLOR)0xFF001133, bg_col);
}
