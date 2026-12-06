/*
 * B-System (BTRON 3.20) Chat Application (Haiku Chat): src/apps/chat.c
 * Conforming to BTRON3 SPEC 3.20, TRON HMI, and CHAT.md
 */

#include <btron/chat.h>
#include <btron/wnd.h>
#include <btron/dp.h>
#include <btron/troncode.h>
#include <btron/event.h>
#include <btron/app_menu.h>
#include <btron/ui_button.h>
#include <btron/ui_scrollbar.h>
#include <btron/ui_separator.h>
#include <btron/libc_shim.h>
#if BTRON_HOSTED
#include <time.h>
#endif

/* Forward Declarations for XML Helpers in chat_xml.c */
extern int chat_xml_build_presence(const char *from, const char *to, const char *show, const char *status, char *out_xml, int max_len);
extern int chat_xml_build_message(const char *from, const char *to, const char *type, const char *body, const char *stamp, char *out_xml, int max_len);
extern BOOL chat_xml_parse_message(const char *xml_str, char *out_from, char *out_to, char *out_type, char *out_body, char *out_stamp);
extern BOOL chat_xml_parse_presence(const char *xml_str, char *out_from, char *out_to, char *out_show, char *out_status);

/* Global State */
static ChatClient *g_chat_clients = NULL;
static ID g_next_client_id = 1;
static unsigned int g_nick_counter = 0;

/* Component-Based Word-Nick Dictionaries */
static const char *k_nick_prefixes[] = {
    "Cyber", "Retro", "Neon", "Matrix", "Tron", "Bit",
    "Quantum", "Pixel", "Solar", "Hyper", "Silicon", "Vector",
    "Micro", "B-Free", "T-Kernel", "Alpha", "Voxel", "Shadow", "Data"
};
#define NUM_NICK_PREFIXES (sizeof(k_nick_prefixes) / sizeof(k_nick_prefixes[0]))

static const char *k_nick_roles[] = {
    "Samurai", "Hacker", "Pilot", "Monk", "Ninja", "Walker",
    "Ronin", "Knight", "Wizard", "Courier", "Guru", "Sensei",
    "Daemon", "Crafter", "Operator", "Agent", "Runner", "Voyager"
};
#define NUM_NICK_ROLES (sizeof(k_nick_roles) / sizeof(k_nick_roles[0]))

/* ── 1. Deterministic Nick Generator ── */
void chat_generate_random_nick(char *out_nick, int max_len) {
    if (!out_nick || max_len <= 0) return;
    if (g_nick_counter == 0) {
#if BTRON_HOSTED
        g_nick_counter = (unsigned int)time(NULL) ^ 0x5A5A;
#else
        g_nick_counter = 0x5A5A;
#endif
    }
    int p_idx = (g_nick_counter + 7) % NUM_NICK_PREFIXES;
    int r_idx = (g_nick_counter + 13) % NUM_NICK_ROLES;
    g_nick_counter += 19;

    snprintf(out_nick, max_len, "%s-%s", k_nick_prefixes[p_idx], k_nick_roles[r_idx]);
}

/* Helper to get current timestamp "HH:MM:SS" */
static void get_current_time_str(char *out_time, int max_len) {
#if BTRON_HOSTED
    time_t t = time(NULL);
    struct tm *tm_info = localtime(&t);
    if (tm_info) {
        strftime(out_time, max_len, "%H:%M:%S", tm_info);
    } else {
        snprintf(out_time, max_len, "12:00:00");
    }
#else
    snprintf(out_time, max_len, "12:00:00");
#endif
}

/* ── 2. TRON IPC Pub/Sub Message Bus ── */
void chat_ipc_init(void) {
    /* Ready in-memory broker */
}

static void chat_client_init_defaults(ChatClient *client) {
    client->roster_count = 0;

    /* Default Dengon / Gossip Roster Items across Online, Pending, Conferences, Offline */
    ChatRosterItem *r1 = &client->roster[client->roster_count++];
    strncpy(r1->jid, "Sakamura-Sensei@btron.org", sizeof(r1->jid) - 1);
    strncpy(r1->nick, "Sakamura-Sensei", sizeof(r1->nick) - 1);
    strncpy(r1->group, "Online", sizeof(r1->group) - 1);
    r1->status = CHAT_STATUS_ONLINE;
    strncpy(r1->status_text, "Designing TRON 3.20 HMI", sizeof(r1->status_text) - 1);

    ChatRosterItem *r2 = &client->roster[client->roster_count++];
    strncpy(r2->jid, "Tron-Daemon@btron.org", sizeof(r2->jid) - 1);
    strncpy(r2->nick, "Tron-Daemon", sizeof(r2->nick) - 1);
    strncpy(r2->group, "Online", sizeof(r2->group) - 1);
    r2->status = CHAT_STATUS_ONLINE;
    strncpy(r2->status_text, "TRON IPC Kernel Service", sizeof(r2->status_text) - 1);

    ChatRosterItem *r3 = &client->roster[client->roster_count++];
    strncpy(r3->jid, "maxim.sokhatsky@btron.org", sizeof(r3->jid) - 1);
    strncpy(r3->nick, "Maxim Sokhatsky", sizeof(r3->nick) - 1);
    strncpy(r3->group, "Online", sizeof(r3->group) - 1);
    r3->status = CHAT_STATUS_ONLINE;
    strncpy(r3->status_text, "B-System 3.20", sizeof(r3->status_text) - 1);

    ChatRosterItem *r4 = &client->roster[client->roster_count++];
    strncpy(r4->jid, "#btron-hall@conference.btron.org", sizeof(r4->jid) - 1);
    strncpy(r4->nick, "#btron-hall", sizeof(r4->nick) - 1);
    strncpy(r4->group, "Conferences", sizeof(r4->group) - 1);
    r4->status = CHAT_STATUS_ONLINE;
    strncpy(r4->status_text, "B-System Public Townhall", sizeof(r4->status_text) - 1);

    ChatRosterItem *r5 = &client->roster[client->roster_count++];
    strncpy(r5->jid, "haiku-os@conference.btron.org", sizeof(r5->jid) - 1);
    strncpy(r5->nick, "haiku-os@conference", sizeof(r5->nick) - 1);
    strncpy(r5->group, "Conferences", sizeof(r5->group) - 1);
    r5->status = CHAT_STATUS_ONLINE;
    strncpy(r5->status_text, "Haiku / BeOS Discussion", sizeof(r5->status_text) - 1);

    ChatRosterItem *r6 = &client->roster[client->roster_count++];
    strncpy(r6->jid, "dengon@conference.btron.org", sizeof(r6->jid) - 1);
    strncpy(r6->nick, "dengon@conference", sizeof(r6->nick) - 1);
    strncpy(r6->group, "Conferences", sizeof(r6->group) - 1);
    r6->status = CHAT_STATUS_ONLINE;
    strncpy(r6->status_text, "Dengon XMPP Client", sizeof(r6->status_text) - 1);

    ChatRosterItem *r7 = &client->roster[client->roster_count++];
    strncpy(r7->jid, "guest@btron.org", sizeof(r7->jid) - 1);
    strncpy(r7->nick, "Guest-User", sizeof(r7->nick) - 1);
    strncpy(r7->group, "Offline", sizeof(r7->group) - 1);
    r7->status = CHAT_STATUS_OFFLINE;
    strncpy(r7->status_text, "", sizeof(r7->status_text) - 1);
}

ChatClient* chat_ipc_register_client(const char *preferred_nick) {
    ChatClient *client = (ChatClient*)calloc(1, sizeof(ChatClient));
    if (!client) return NULL;

    client->client_id = g_next_client_id++;
    if (preferred_nick && strlen(preferred_nick) > 0) {
        strncpy(client->nick, preferred_nick, sizeof(client->nick) - 1);
    } else {
        chat_generate_random_nick(client->nick, sizeof(client->nick));
    }

    snprintf(client->server, sizeof(client->server), CHAT_DEFAULT_SERVER);
    snprintf(client->jid, sizeof(client->jid), "%s@%s", client->nick, client->server);
    client->status = CHAT_STATUS_ONLINE;
    snprintf(client->status_msg, sizeof(client->status_msg), "Online in B-System 3.20");
    client->connected = TRUE;

    chat_client_init_defaults(client);

    /* Insert into global client list */
    client->next = g_chat_clients;
    g_chat_clients = client;

    /* Broadcast initial presence */
    chat_ipc_broadcast_presence(client);

    /* Broadcast MUC join announcement */
    char join_announcement[128];
    snprintf(join_announcement, sizeof(join_announcement), "--> %s has entered the room.", client->nick);
    chat_ipc_broadcast_system(CHAT_DEFAULT_ROOM, join_announcement);

    return client;
}

void chat_ipc_unregister_client(ChatClient *client) {
    if (!client) return;

    /* Broadcast part announcement */
    char part_announcement[128];
    snprintf(part_announcement, sizeof(part_announcement), "<-- %s has left the room.", client->nick);
    chat_ipc_broadcast_system(CHAT_DEFAULT_ROOM, part_announcement);

    client->status = CHAT_STATUS_OFFLINE;
    chat_ipc_broadcast_presence(client);

    /* Remove from client list */
    if (g_chat_clients == client) {
        g_chat_clients = client->next;
    } else {
        ChatClient *curr = g_chat_clients;
        while (curr && curr->next != client) {
            curr = curr->next;
        }
        if (curr) curr->next = client->next;
    }

    free(client);
}

static void append_message_to_wnd(WND *wnd, const char *sender, const char *text, ChatMsgType type, COLOR col) {
    if (!wnd || !wnd->user_data) return;
    ChatWndContext *ctx = (ChatWndContext*)wnd->user_data;
    if (ctx->history_count >= CHAT_MAX_MSG_HISTORY) {
        /* Shift history buffer up */
        for (int i = 0; i < CHAT_MAX_MSG_HISTORY - 1; i++) {
            ctx->history[i] = ctx->history[i + 1];
        }
        ctx->history_count = CHAT_MAX_MSG_HISTORY - 1;
    }

    ChatMessage *msg = &ctx->history[ctx->history_count++];
    strncpy(msg->sender_nick, sender ? sender : "System", sizeof(msg->sender_nick) - 1);
    strncpy(msg->text, text ? text : "", sizeof(msg->text) - 1);
    get_current_time_str(msg->timestamp, sizeof(msg->timestamp));
    msg->type = type;
    msg->color = col;

    /* Auto-scroll to bottom */
    ctx->scroll_y = ctx->history_count > 12 ? (ctx->history_count - 12) * 18 : 0;
}

void chat_ipc_broadcast_presence(ChatClient *client) {
    if (!client) return;

    char xml[512];
    const char *show_str = (client->status == CHAT_STATUS_ONLINE) ? "online" :
                           (client->status == CHAT_STATUS_AWAY)   ? "away" :
                           (client->status == CHAT_STATUS_DND)    ? "dnd" : "offline";
    chat_xml_build_presence(client->jid, NULL, show_str, client->status_msg, xml, sizeof(xml));

    /* Update all other clients' rosters */
    ChatClient *c = g_chat_clients;
    while (c) {
        if (c != client) {
            /* Find or add client to c's roster */
            BOOL found = FALSE;
            for (int i = 0; i < c->roster_count; i++) {
                if (strcmp(c->roster[i].nick, client->nick) == 0) {
                    c->roster[i].status = client->status;
                    strncpy(c->roster[i].status_text, client->status_msg, sizeof(c->roster[i].status_text) - 1);
                    found = TRUE;
                    break;
                }
            }
            if (!found && c->roster_count < CHAT_MAX_ROSTER) {
                ChatRosterItem *item = &c->roster[c->roster_count++];
                strncpy(item->jid, client->jid, sizeof(item->jid) - 1);
                strncpy(item->nick, client->nick, sizeof(item->nick) - 1);
                strncpy(item->group, "General", sizeof(item->group) - 1);
                item->status = client->status;
                strncpy(item->status_text, client->status_msg, sizeof(item->status_text) - 1);
            }
        }
        c = c->next;
    }
}

void chat_ipc_send_muc_message(ChatClient *sender, const char *room, const char *text) {
    if (!sender || !text || strlen(text) == 0) return;

    char xml[512];
    char stamp[16];
    get_current_time_str(stamp, sizeof(stamp));
    chat_xml_build_message(sender->jid, room ? room : CHAT_DEFAULT_ROOM, "groupchat", text, stamp, xml, sizeof(xml));

    /* Multiplex message to all open MUC windows across all clients */
    ChatClient *c = g_chat_clients;
    while (c) {
        if (c->muc_wnd) {
            COLOR col = (c == sender) ? COLOR_BLUE : COLOR_BLACK;
            append_message_to_wnd(c->muc_wnd, sender->nick, text, CHAT_MSG_GROUPCHAT, col);
        }
        c = c->next;
    }

    /* Interactive Virtual Bot Replies */
    if (strstr(text, "hello") || strstr(text, "Hello") || strstr(text, "hi") || strstr(text, "Hi") || strstr(text, "spec")) {
        char reply[128];
        if (strstr(text, "spec")) {
            snprintf(reply, sizeof(reply), "Conforming strictly to BTRON3 SPEC 3.20 & TRON HMI guidelines!");
        } else {
            snprintf(reply, sizeof(reply), "Greetings @%s! Welcome to the B-System Chat Network.", sender->nick);
        }
        ChatClient *c2 = g_chat_clients;
        while (c2) {
            if (c2->muc_wnd) {
                append_message_to_wnd(c2->muc_wnd, "Sakamura-Sensei", reply, CHAT_MSG_GROUPCHAT, COLOR_NAVY);
            }
            c2 = c2->next;
        }
    }
}

void chat_ipc_send_private_message(ChatClient *sender, const char *target_nick, const char *text) {
    if (!sender || !target_nick || !text) return;

    char xml[512];
    char stamp[16];
    get_current_time_str(stamp, sizeof(stamp));
    char target_jid[64];
    snprintf(target_jid, sizeof(target_jid), "%s@%s", target_nick, CHAT_DEFAULT_SERVER);
    chat_xml_build_message(sender->jid, target_jid, "chat", text, stamp, xml, sizeof(xml));

    /* 1. Append to sender's private chat window */
    for (int i = 0; i < sender->private_wnd_count; i++) {
        WND *w = sender->private_wnds[i];
        if (w && w->user_data) {
            ChatWndContext *ctx = (ChatWndContext*)w->user_data;
            if (strcmp(ctx->target_room_or_nick, target_nick) == 0) {
                append_message_to_wnd(w, sender->nick, text, CHAT_MSG_CHAT, COLOR_BLUE);
                break;
            }
        }
    }

    /* 2. Dispatch to recipient client if active */
    ChatClient *recip = g_chat_clients;
    while (recip) {
        if (strcmp(recip->nick, target_nick) == 0) {
            /* Open private window for recipient if not open */
            WND *pw = NULL;
            for (int i = 0; i < recip->private_wnd_count; i++) {
                WND *w = recip->private_wnds[i];
                if (w && w->user_data) {
                    ChatWndContext *ctx = (ChatWndContext*)w->user_data;
                    if (strcmp(ctx->target_room_or_nick, sender->nick) == 0) {
                        pw = w;
                        break;
                    }
                }
            }
            if (!pw) {
                pw = open_chat_private_window(recip, sender->nick);
            }
            if (pw) {
                append_message_to_wnd(pw, sender->nick, text, CHAT_MSG_CHAT, COLOR_BLACK);
            }
            break;
        }
        recip = recip->next;
    }
}

void chat_ipc_broadcast_system(const char *room, const char *text) {
    (void)room;
    if (!text) return;
    ChatClient *c = g_chat_clients;
    while (c) {
        if (c->muc_wnd) {
            append_message_to_wnd(c->muc_wnd, "System", text, CHAT_MSG_SYSTEM, COLOR_DKGRAY);
        }
        c = c->next;
    }
}

void chat_ipc_poll(void) {
    /* Polling hook for background IPC task pump */
}

/* ── 3. Dengon / Gossip 1:1 UI Helpers & Renderers ── */

#define DENGON_COL_BG        0xFFD8D8D8   /* Haiku panel gray */
#define DENGON_COL_BORDER_LO 0xFF8C8C8C   /* 1px sunken frame shadow */
#define DENGON_COL_BORDER_HI 0xFFFFFFFF   /* 1px bevel highlight */
#define DENGON_COL_FOCUS     0xFF1A5FB4   /* Haiku active text-box blue focus */
#define DENGON_COL_ONLINE    0xFF007A1F   /* Dengon Online green */
#define DENGON_COL_SEL_BG    0xFFB8F5B8   /* Dengon mint-green roster selection */
#define DENGON_COL_BLUE      0xFF0000D0   /* Dengon Pending / Conference / Self blue */
#define DENGON_COL_OFFLINE   0xFFD01010   /* Dengon Offline / Remote red */
#define DENGON_COL_AMBER     0xFFD07000   /* Conference admin accent */
#define DENGON_COL_SB_TRACK  0xFFE6E6E6   /* Scrollbar track */
#define DENGON_COL_SB_THUMB  0xFFC8C8C8   /* Scrollbar elevator */

/* Menu Command IDs (1:1 with third_party/chat/src/MainWindow.cpp & ChatWindow.cpp) */
enum {
    CHAT_CMD_SIGN_TOGGLE  = 101,
    CHAT_CMD_ABOUT        = 102,
    CHAT_CMD_QUIT         = 103,
    CHAT_CMD_ADD_ITEM     = 201,
    CHAT_CMD_JOIN_CONF    = 202,
    CHAT_CMD_PREFS        = 203,
    CHAT_CMD_CLOSE_CHAT   = 301,
    CHAT_CMD_ROOM_OPTIONS = 302,
    CHAT_CMD_AFFILIATIONS = 303,
    CHAT_CMD_CLEAR_LOG    = 304
};

static const char *const k_roster_groups[5] = {
    "Online", "Pending Presence", "No Presence", "Conferences", "Offline"
};

static void chat_draw_sunken_well(GDEV *dev, const RECT *r, BOOL focused) {
    fill_rec(dev, r, COLOR_WHITE);
    if (focused) {
        set_col(dev, DENGON_COL_FOCUS, COLOR_WHITE);
        drw_rec(dev, r);
    } else {
        set_col(dev, DENGON_COL_BORDER_LO, COLOR_WHITE);
        drw_lin(dev, r->left, r->top, r->right - 1, r->top);
        drw_lin(dev, r->left, r->top, r->left, r->bottom - 1);
        set_col(dev, DENGON_COL_BORDER_HI, COLOR_WHITE);
        drw_lin(dev, r->left + 1, r->bottom - 1, r->right - 1, r->bottom - 1);
        drw_lin(dev, r->right - 1, r->top + 1, r->right - 1, r->bottom - 1);
    }
    set_col(dev, COLOR_BLACK, COLOR_WHITE);
}

/* System-wide Scrollbar wrapper (include/btron/ui_scrollbar.h) */
static void chat_draw_scrollbar(GDEV *dev, H x, H y, H w, H h, int total, int visible, int offset) {
    RECT r = { x, y, (H)(x + w), (H)(y + h) };
    UI_SB_PAL pal = ui_sb_pal_light();
    ui_scrollbar_draw_v(dev, &r, total, visible, offset, UI_SB_HIT_NONE, &pal);
}

static void chat_draw_checkbox(GDEV *dev, H x, H y, const char *label, BOOL checked) {
    RECT bx = { x, y, (H)(x + 14), (H)(y + 14) };
    fill_rec(dev, &bx, COLOR_WHITE);
    set_col(dev, DENGON_COL_BORDER_LO, COLOR_WHITE);
    drw_rec(dev, &bx);
    if (checked) {
        set_col(dev, DENGON_COL_FOCUS, COLOR_WHITE);
        drw_lin(dev, (H)(x + 3), (H)(y + 3), (H)(x + 11), (H)(y + 11));
        drw_lin(dev, (H)(x + 11), (H)(y + 3), (H)(x + 3), (H)(y + 11));
        drw_lin(dev, (H)(x + 4), (H)(y + 3), (H)(x + 11), (H)(y + 10));
        drw_lin(dev, (H)(x + 10), (H)(y + 3), (H)(x + 3), (H)(y + 10));
    }
    set_col(dev, COLOR_BLACK, DENGON_COL_BG);
    if (label) drw_tc_string(dev, (H)(x + 20), (H)(y - 1), label, COLOR_BLACK, 0);
}

static void chat_draw_disclosure(GDEV *dev, H x, H y, BOOL expanded) {
    set_col(dev, COLOR_DKGRAY, COLOR_WHITE);
    if (expanded) {
        for (int r = 0; r < 5; r++) {
            drw_lin(dev, (H)(x + r), (H)(y + 4 + r), (H)(x + 8 - r), (H)(y + 4 + r));
        }
    } else {
        for (int r = 0; r < 5; r++) {
            drw_lin(dev, (H)(x + 2 + r), (H)(y + 2 + r), (H)(x + 2 + r), (H)(y + 10 - r));
        }
    }
    set_col(dev, COLOR_BLACK, COLOR_WHITE);
}

/* Shared Chat panel geometry constants (zero-margin edge-to-edge layout) */
#define CHAT_SB_W       UI_SB_THICKNESS
#define CHAT_STATUS_H   22
#define CHAT_FRAME_SEP  UI_SEP_FRAME_THICK
#define CHAT_INPUT_H    40

static void chat_draw_status_bar(GDEV *dev, const char *text) {
    H sb_y = (H)(dev->height - CHAT_STATUS_H);
    RECT sb = { 0, sb_y, dev->width, dev->height };
    fill_rec(dev, &sb, COLOR_LTGRAY);
    /* Crisp 2px separation: 1px pure black line + 1px white highlight bevel */
    set_col(dev, COLOR_BLACK, COLOR_LTGRAY);
    drw_lin(dev, 0, sb_y, (H)(dev->width - 1), sb_y);
    set_col(dev, COLOR_WHITE, COLOR_LTGRAY);
    drw_lin(dev, 0, (H)(sb_y + 1), (H)(dev->width - 1), (H)(sb_y + 1));
    set_col(dev, COLOR_BLACK, COLOR_LTGRAY);
    if (text) drw_tc_string(dev, 6, (H)(sb_y + 4), text, COLOR_BLACK, 0);
}

static void chat_draw_fit(GDEV *dev, H x, H y, int max_px, const char *s, COLOR fg) {
    if (!dev || !s || max_px < 8) return;
    char buf[128];
    int px = 0, out = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p && out < (int)sizeof(buf) - 4) {
        int cw = (*p < 0x80) ? 8 : 16;
        int n = (*p < 0x80) ? 1 : ((*p & 0xE0) == 0xC0 ? 2 : ((*p & 0xF0) == 0xE0 ? 3 : 4));
        if (px + cw > max_px) break;
        for (int k = 0; k < n && *p && out < (int)sizeof(buf) - 1; k++) buf[out++] = (char)*p++;
        px += cw;
    }
    buf[out] = '\0';
    if (out > 0) drw_tc_string(dev, x, y, buf, fg, 0);
}

/* Map a roster item to its Dengon category index (0..4) */
static int chat_roster_category(const ChatRosterItem *it) {
    if (strcmp(it->group, "Conferences") == 0 || strcmp(it->group, "MUC Rooms") == 0 ||
        strstr(it->jid, "@conference.") != NULL || it->nick[0] == '#') {
        return 3; /* Conferences */
    }
    if (strcmp(it->group, "Pending Presence") == 0) return 1;
    if (strcmp(it->group, "No Presence") == 0)      return 2;
    if (it->status == CHAT_STATUS_OFFLINE)          return 4; /* Offline */
    return 0; /* Online */
}

static void chat_init_main_menu(ChatWndContext *ctx) {
    ChatClient *client = ctx->client;
    app_menu_init(&ctx->menu_bar, APP_MENU_STYLE_CLASSIC_3D);
    int h_file = app_menu_add_header(&ctx->menu_bar, "File", 0);
    app_menu_add_item(&ctx->menu_bar, h_file,
                      (client && client->connected) ? "Sign-out" : "Sign-in",
                      "", CHAT_CMD_SIGN_TOGGLE, TRUE);
    app_menu_add_separator(&ctx->menu_bar, h_file);
    app_menu_add_item(&ctx->menu_bar, h_file, "About...", "", CHAT_CMD_ABOUT, TRUE);
    app_menu_add_separator(&ctx->menu_bar, h_file);
    app_menu_add_item(&ctx->menu_bar, h_file, "Quit", "Ctrl+Q", CHAT_CMD_QUIT, TRUE);

    int h_rost = app_menu_add_header(&ctx->menu_bar, "Roster", 0);
    app_menu_add_item(&ctx->menu_bar, h_rost, "Add Contact...", "Ctrl+N", CHAT_CMD_ADD_ITEM, TRUE);
    app_menu_add_item(&ctx->menu_bar, h_rost, "Join Conference...", "", CHAT_CMD_JOIN_CONF, TRUE);
    app_menu_add_separator(&ctx->menu_bar, h_rost);
    app_menu_add_item(&ctx->menu_bar, h_rost, "Preferences...", "", CHAT_CMD_PREFS, TRUE);
}

static void chat_init_conv_menu(ChatWndContext *ctx) {
    app_menu_init(&ctx->menu_bar, APP_MENU_STYLE_CLASSIC_3D);
    int h_file = app_menu_add_header(&ctx->menu_bar, "File", 0);
    app_menu_add_item(&ctx->menu_bar, h_file, "Close", "Ctrl+W", CHAT_CMD_CLOSE_CHAT, TRUE);
    if (ctx->wnd_type == CHAT_WND_MUC) {
        int h_edit = app_menu_add_header(&ctx->menu_bar, "Edit", 0);
        app_menu_add_item(&ctx->menu_bar, h_edit, "Room Options...", "", CHAT_CMD_ROOM_OPTIONS, TRUE);
        app_menu_add_item(&ctx->menu_bar, h_edit, "Affiliations...", "", CHAT_CMD_AFFILIATIONS, TRUE);
        app_menu_add_separator(&ctx->menu_bar, h_edit);
        app_menu_add_item(&ctx->menu_bar, h_edit, "Clear Log", "", CHAT_CMD_CLEAR_LOG, TRUE);
    }
}

static BOOL chat_is_menu_open(WND *wnd) {
    if (!wnd || !wnd->user_data) return FALSE;
    ChatWndContext *ctx = (ChatWndContext*)(uintptr_t)wnd->user_data;
    return (ctx->menu_bar.active_menu >= 0);
}

/* Login view geometry helpers */
static RECT chat_login_signin_rect(H w, H h) {
    H bw = 112, bh = 30;
    H bx = (H)((w - bw) / 2);
    H min_by = (H)(APP_MENU_BAR_HEIGHT + 24 + 28 * 3 + 8 + 78 + 14 + 44 + 12);
    H by = (H)(h - CHAT_STATUS_H - 12 - bh);
    if (by < min_by) by = min_by;
    RECT r = { bx, by, (H)(bx + bw), (H)(by + bh) };
    return r;
}

/* 3.1 Main Window Painting: Dengon Login View (signed out) & Roster View (signed in) */
static void paint_chat_main_window(WND *wnd, GDEV *dev) {
    if (!dev || !wnd || !wnd->user_data) return;
    ChatWndContext *ctx = (ChatWndContext*)(uintptr_t)wnd->user_data;
    ChatClient *client = ctx->client;
    if (!client) return;

    RECT bg = { 0, 0, dev->width, dev->height };
    fill_rec(dev, &bg, DENGON_COL_BG);

    /* B-System Menu Bar (File, Roster) */
    app_menu_paint_bar(&ctx->menu_bar, dev);

    if (!client->connected) {
        /* ── 1:1 Dengon / Gossip Sign-In Form (dengon-login-window.png) ── */
        H m = 14;
        H lx = m, fx = 98, fw = (H)(dev->width - fx - m);
        if (fw < 100) fw = 100;
        H y = (H)(APP_MENU_BAR_HEIGHT + 24);

        /* Nickname */
        drw_tc_string(dev, lx, (H)(y + 3), "Nickname:", COLOR_BLACK, 0);
        RECT r_nick = { fx, y, (H)(fx + fw), (H)(y + 22) };
        chat_draw_sunken_well(dev, &r_nick, ctx->login_focus_field == 0);
        chat_draw_fit(dev, (H)(r_nick.left + 6), (H)(r_nick.top + 3), fw - 12, ctx->login_nick, COLOR_BLACK);
        y += 28;

        /* XMPP ID */
        drw_tc_string(dev, lx, (H)(y + 3), "XMPP ID:", COLOR_BLACK, 0);
        RECT r_jid = { fx, y, (H)(fx + fw), (H)(y + 22) };
        chat_draw_sunken_well(dev, &r_jid, ctx->login_focus_field == 1);
        chat_draw_fit(dev, (H)(r_jid.left + 6), (H)(r_jid.top + 3), fw - 12, ctx->login_jid, COLOR_BLACK);
        y += 28;

        /* Password (masked) */
        drw_tc_string(dev, lx, (H)(y + 3), "Password:", COLOR_BLACK, 0);
        RECT r_pass = { fx, y, (H)(fx + fw), (H)(y + 22) };
        chat_draw_sunken_well(dev, &r_pass, ctx->login_focus_field == 2);
        char mask[36];
        int plen = (int)strlen(ctx->login_pass);
        if (plen > 32) plen = 32;
        for (int i = 0; i < plen; i++) mask[i] = '*';
        mask[plen] = '\0';
        chat_draw_fit(dev, (H)(r_pass.left + 6), (H)(r_pass.top + 3), fw - 12, mask, COLOR_BLACK);
        y += 34;

        /* SSL Etched Group Box (aligned to outer 14px margins) */
        RECT ssl_box = { m, y, (H)(dev->width - m), (H)(y + 78) };
        set_col(dev, DENGON_COL_BORDER_LO, DENGON_COL_BG);
        drw_rec(dev, &ssl_box);
        RECT ssl_hdr = { (H)(m + 8), (H)(y - 7), (H)(m + 66), (H)(y + 9) };
        fill_rec(dev, &ssl_hdr, DENGON_COL_BG);
        chat_draw_checkbox(dev, (H)(m + 10), (H)(y - 6), "SSL", ctx->login_ssl);

        /* Server & Port inside SSL box (12px inner padding) */
        H sy = (H)(y + 16);
        H sfw = (H)(ssl_box.right - 12 - fx);
        if (sfw < 80) sfw = 80;
        drw_tc_string(dev, (H)(m + 10), (H)(sy + 3), "Server:", COLOR_BLACK, 0);
        RECT r_srv = { fx, sy, (H)(fx + sfw), (H)(sy + 22) };
        chat_draw_sunken_well(dev, &r_srv, ctx->login_focus_field == 3);
        chat_draw_fit(dev, (H)(r_srv.left + 6), (H)(r_srv.top + 3), sfw - 12, ctx->login_server, COLOR_BLACK);

        sy += 28;
        drw_tc_string(dev, (H)(m + 10), (H)(sy + 3), "Port:", COLOR_BLACK, 0);
        RECT r_port = { fx, sy, (H)(fx + sfw), (H)(sy + 22) };
        chat_draw_sunken_well(dev, &r_port, ctx->login_focus_field == 4);
        chat_draw_fit(dev, (H)(r_port.left + 6), (H)(r_port.top + 3), sfw - 12, ctx->login_port, COLOR_BLACK);

        /* Register Account & Auto-login Checkboxes */
        H cy = (H)(ssl_box.bottom + 14);
        chat_draw_checkbox(dev, fx, cy, "Register Account", ctx->login_register);
        chat_draw_checkbox(dev, fx, (H)(cy + 22), "Auto-login", ctx->login_auto);

        /* Sign-in Global Light Button (Default, Hover + Pressed) */
        RECT b_sign = chat_login_signin_rect(dev->width, dev->height);
        UI_BTN_PAL pal = ui_btn_pal_light();
        unsigned flags = UI_BTN_DEFAULT;
        if (ctx->hover_btn == 1) flags |= UI_BTN_HOVER;
        if (ctx->press_btn == 1 && ctx->hover_btn == 1) flags |= UI_BTN_PRESSED;
        ui_button_draw(dev, &b_sign, "Sign-in", flags, &pal);

        chat_draw_status_bar(dev, ctx->status_bar_text[0] ? ctx->status_bar_text : "signed out.");
        if (ctx->menu_bar.active_menu >= 0) app_menu_paint_dropdown(&ctx->menu_bar, dev);
        return;
    }

    /* ── 1:1 Dengon / Gossip Roster Tree View (zero-margin edge-to-edge) ── */
    H sb_y = (H)(dev->height - CHAT_STATUS_H);
    RECT list_r = { 0, (H)(APP_MENU_BAR_HEIGHT + 1), (H)(dev->width - CHAT_SB_W), sb_y };
    fill_rec(dev, &list_r, COLOR_WHITE);
    int total_roster_rows = 5;
    for (int i = 0; i < client->roster_count; i++) {
        int cat = chat_roster_category(&client->roster[i]);
        if (ctx->group_expanded[cat]) total_roster_rows++;
    }
    chat_draw_scrollbar(dev, list_r.right, list_r.top, CHAT_SB_W, (H)(list_r.bottom - list_r.top),
                        total_roster_rows, (list_r.bottom - list_r.top) / 18, 0);

    int cur_y = list_r.top + 4;
    int max_text_w = (list_r.right - list_r.left) - 24;
    for (int g = 0; g < 5; g++) {
        if (cur_y + 18 > list_r.bottom) break;
        chat_draw_disclosure(dev, (H)(list_r.left + 6), (H)(cur_y + 1), ctx->group_expanded[g]);
        chat_draw_fit(dev, (H)(list_r.left + 20), (H)cur_y, max_text_w, k_roster_groups[g], COLOR_BLACK);
        cur_y += 18;

        if (!ctx->group_expanded[g]) continue;
        for (int i = 0; i < client->roster_count; i++) {
            if (chat_roster_category(&client->roster[i]) != g) continue;
            if (cur_y + 18 > list_r.bottom) break;

            BOOL is_sel = (ctx->selected_roster_idx == i);
            if (is_sel) {
                RECT sel_r = { 0, (H)cur_y, list_r.right, (H)(cur_y + 17) };
                fill_rec(dev, &sel_r, DENGON_COL_SEL_BG);
            }
            COLOR col = (g == 0) ? DENGON_COL_ONLINE :
                        (g == 4) ? DENGON_COL_OFFLINE : DENGON_COL_BLUE;
            char line[128];
            if (g == 0 && client->roster[i].status_text[0]) {
                snprintf(line, sizeof(line), "%s [%s]", client->roster[i].nick, client->roster[i].status_text);
            } else {
                snprintf(line, sizeof(line), "%s", client->roster[i].nick);
            }
            chat_draw_fit(dev, (H)(list_r.left + 24), (H)(cur_y + 1), max_text_w - 6, line, col);
            cur_y += 18;
        }
    }

    chat_draw_status_bar(dev, ctx->status_bar_text[0] ? ctx->status_bar_text : "roster updated.");
    if (ctx->menu_bar.active_menu >= 0) app_menu_paint_dropdown(&ctx->menu_bar, dev);
}

/* Conversation window geometry (zero-margin edge-to-edge + 4px window-frame separators, no Send button) */
static void chat_conv_layout(H w, H h, BOOL is_muc,
                             RECT *trans_box, RECT *side_box,
                             RECT *inp_box, H *out_split_y) {
    H sb_y    = (H)(h - CHAT_STATUS_H);
    H top_y   = (H)(APP_MENU_BAR_HEIGHT + 1);
    H inp_bot = sb_y;
    H inp_top = (H)(inp_bot - CHAT_INPUT_H);
    H split_y = (H)(inp_top - CHAT_FRAME_SEP);
    if (out_split_y) *out_split_y = split_y;

    *inp_box = (RECT){ 0, inp_top, (H)(w - CHAT_SB_W), inp_bot };

    if (is_muc) {
        H side_total = 148;
        H side_left  = (H)(w - side_total);
        *side_box  = (RECT){ side_left, top_y, (H)(w - CHAT_SB_W), split_y };
        *trans_box = (RECT){ 0, top_y, (H)(side_left - CHAT_FRAME_SEP - CHAT_SB_W), split_y };
    } else {
        *side_box  = (RECT){ 0, 0, 0, 0 };
        *trans_box = (RECT){ 0, top_y, (H)(w - CHAT_SB_W), split_y };
    }
}

/* 3.2 Chat & Conference Window Painting (zero-margin 1:1 dengon-chat-window & conference-talk) */
static void paint_chat_conversation_window(WND *wnd, GDEV *dev) {
    if (!dev || !wnd || !wnd->user_data) return;
    ChatWndContext *ctx = (ChatWndContext*)(uintptr_t)wnd->user_data;
    ChatClient *client = ctx->client;
    if (!client) return;

    /* B-System Menu Bar (File[, Edit]) */
    app_menu_paint_bar(&ctx->menu_bar, dev);

    BOOL is_muc = (ctx->wnd_type == CHAT_WND_MUC);
    RECT trans_box, side_r, inp_box;
    H split_y = 0;
    chat_conv_layout(dev->width, dev->height, is_muc, &trans_box, &side_r, &inp_box, &split_y);

    /* Upper Transcript Pane (zero-margin white canvas + system scrollbar) */
    fill_rec(dev, &trans_box, COLOR_WHITE);
    int visible_lines = (trans_box.bottom - trans_box.top - 8) / 18;
    if (visible_lines < 1) visible_lines = 1;
    int start_idx = (ctx->history_count > visible_lines) ? (ctx->history_count - visible_lines) : 0;
    chat_draw_scrollbar(dev, trans_box.right, trans_box.top, CHAT_SB_W, (H)(trans_box.bottom - trans_box.top),
                        ctx->history_count, visible_lines, start_idx);

    int start_y = trans_box.top + 4;
    int max_msg_w = (trans_box.right - trans_box.left) - 12;

    for (int i = start_idx; i < ctx->history_count; i++) {
        ChatMessage *m = &ctx->history[i];
        if (m->type == CHAT_MSG_SYSTEM) {
            char sys_line[CHAT_MAX_LINE_LEN + 8];
            snprintf(sys_line, sizeof(sys_line), "* %s", m->text);
            chat_draw_fit(dev, (H)(trans_box.left + 6), (H)start_y, max_msg_w, sys_line, COLOR_DKGRAY);
        } else {
            BOOL is_self = (strcmp(m->sender_nick, client->nick) == 0);
            COLOR nick_col = is_self ? DENGON_COL_BLUE : (is_muc ? 0xFF181818 : DENGON_COL_OFFLINE);
            char prefix[CHAT_MAX_NICK_LEN + 4];
            snprintf(prefix, sizeof(prefix), "%s:", m->sender_nick);
            drw_tc_string(dev, (H)(trans_box.left + 6), (H)start_y, prefix, nick_col, 0);
            int pref_px = (int)strlen(prefix) * 8 + 6;
            chat_draw_fit(dev, (H)(trans_box.left + 6 + pref_px), (H)start_y,
                          max_msg_w - pref_px, m->text, COLOR_BLACK);
        }
        start_y += 18;
    }

    /* 4px Horizontal Separator Indistinguishable from Window Border/Frame */
    ui_sep_frame_h(dev, 0, dev->width, split_y);

    /* MUC Participants Right Pane + Seamless T-Junction 4px Vertical Separator */
    if (is_muc) {
        H sep_x = (H)(side_r.left - CHAT_FRAME_SEP);
        ui_sep_frame_v(dev, sep_x, trans_box.top, split_y);
        ui_sep_bridge_v_to_h(dev, sep_x, split_y);
        ui_sep_bridge_v_to_bar(dev, sep_x, APP_MENU_BAR_HEIGHT);

        fill_rec(dev, &side_r, COLOR_WHITE);
        int part_total = 3;
        for (ChatClient *cc = g_chat_clients; cc; cc = cc->next) part_total++;
        chat_draw_scrollbar(dev, side_r.right, side_r.top, CHAT_SB_W, (H)(side_r.bottom - side_r.top),
                            part_total, (side_r.bottom - side_r.top) / 17, 0);

        int sy = side_r.top + 4;
        int sw = (side_r.right - side_r.left) - 8;
        ChatClient *curr = g_chat_clients;
        while (curr && sy + 16 < side_r.bottom) {
            char uline[64];
            snprintf(uline, sizeof(uline), "@%s", curr->nick);
            chat_draw_fit(dev, (H)(side_r.left + 4), (H)sy, sw, uline, DENGON_COL_ONLINE);
            sy += 17;
            curr = curr->next;
        }
        if (sy + 16 < side_r.bottom) {
            chat_draw_fit(dev, (H)(side_r.left + 4), (H)sy, sw, "@Sakamura-Sensei", DENGON_COL_ONLINE);
            sy += 17;
        }
        if (sy + 16 < side_r.bottom) {
            chat_draw_fit(dev, (H)(side_r.left + 4), (H)sy, sw, "!!! Tron-Daemon", DENGON_COL_AMBER);
            sy += 17;
        }
        if (sy + 16 < side_r.bottom) {
            chat_draw_fit(dev, (H)(side_r.left + 4), (H)sy, sw, "+ B-System Bot", DENGON_COL_OFFLINE);
        }
    }

    /* Lower Input Pane (full width + system scrollbar, Enter sends, Shift+Enter inserts newline) */
    fill_rec(dev, &inp_box, COLOR_WHITE);
    int inp_lines = 1;
    for (int k = 0; k < ctx->input_len; k++) if (ctx->input_buf[k] == '\n') inp_lines++;
    chat_draw_scrollbar(dev, inp_box.right, inp_box.top, CHAT_SB_W, (H)(inp_box.bottom - inp_box.top),
                        inp_lines, 2, (inp_lines > 2) ? (inp_lines - 2) : 0);
    if (ctx->input_len > 0) {
        /* Render multi-line input (show last 2 lines inside the 38px input pane) */
        const char *lines[16];
        int lens[16], nlines = 0;
        const char *p = ctx->input_buf;
        while (nlines < 16) {
            lines[nlines] = p;
            const char *nl = strchr(p, '\n');
            if (nl) {
                lens[nlines++] = (int)(nl - p);
                p = nl + 1;
            } else {
                lens[nlines++] = (int)strlen(p);
                break;
            }
        }
        int first = (nlines > 2) ? (nlines - 2) : 0;
        int iy = inp_box.top + 3;
        int max_w = (inp_box.right - inp_box.left) - 12;
        for (int li = first; li < nlines; li++) {
            char tmp[CHAT_MAX_LINE_LEN];
            int ln = lens[li];
            if (ln >= (int)sizeof(tmp)) ln = (int)sizeof(tmp) - 1;
            memcpy(tmp, lines[li], (size_t)ln);
            tmp[ln] = '\0';
            chat_draw_fit(dev, (H)(inp_box.left + 6), (H)iy, max_w, tmp, COLOR_BLACK);
            if (li == nlines - 1) {
                int cur_x = inp_box.left + 6 + ln * 8;
                if (cur_x < inp_box.right - 4) {
                    set_col(dev, COLOR_BLACK, COLOR_WHITE);
                    drw_lin(dev, (H)cur_x, (H)(iy + 1), (H)cur_x, (H)(iy + 15));
                }
            }
            iy += 16;
        }
    } else {
        chat_draw_fit(dev, (H)(inp_box.left + 6), (H)(inp_box.top + 11),
                      (inp_box.right - inp_box.left) - 12, "Enter to send, Shift+Enter for new line...", COLOR_GRAY);
    }

    /* Bottom Status Bar ("online" / "away" / "busy" / "offline") */
    const char *st_str = (client->status == CHAT_STATUS_ONLINE) ? "online" :
                         (client->status == CHAT_STATUS_AWAY)   ? "away" :
                         (client->status == CHAT_STATUS_DND)    ? "busy" : "offline";
    chat_draw_status_bar(dev, st_str);
    if (ctx->menu_bar.active_menu >= 0) app_menu_paint_dropdown(&ctx->menu_bar, dev);
}

/* Add Contact Dialog button rects (uniform 14px outer margins, 8px gap) */
static void chat_dialog_btn_rects(H w, H h, RECT *r_add, RECT *r_cancel) {
    H bw = 76, bh = 28;
    H by = (H)(h - 14 - bh);
    *r_cancel = (RECT){ (H)(w - 14 - bw), by, (H)(w - 14), (H)(by + bh) };
    *r_add    = (RECT){ (H)(r_cancel->left - 8 - bw), by, (H)(r_cancel->left - 8), (H)(by + bh) };
}

/* 3.3 Add Contact / Item Dialog Painting (1:1 with BuddyWindow.cpp) */
static void paint_chat_dialog_window(WND *wnd, GDEV *dev) {
    if (!dev || !wnd || !wnd->user_data) return;
    ChatWndContext *ctx = (ChatWndContext*)(uintptr_t)wnd->user_data;

    RECT bg = { 0, 0, dev->width, dev->height };
    fill_rec(dev, &bg, DENGON_COL_BG);

    H lx = 14, fx = 110, fw = (H)(dev->width - fx - 14);
    H y = 14;

    /* Title Name */
    drw_tc_string(dev, lx, (H)(y + 3), "Title Name:", COLOR_BLACK, 0);
    RECT f_name = { fx, y, (H)(fx + fw), (H)(y + 22) };
    chat_draw_sunken_well(dev, &f_name, ctx->active_field_idx == 0);
    chat_draw_fit(dev, (H)(f_name.left + 6), (H)(f_name.top + 3), fw - 12,
                  ctx->field_nick[0] ? ctx->field_nick : "NewBuddy",
                  ctx->field_nick[0] ? COLOR_BLACK : COLOR_GRAY);
    y += 30;

    /* JID */
    drw_tc_string(dev, lx, (H)(y + 3), "JID:", COLOR_BLACK, 0);
    RECT f_jid = { fx, y, (H)(fx + fw), (H)(y + 22) };
    chat_draw_sunken_well(dev, &f_jid, ctx->active_field_idx == 1);
    chat_draw_fit(dev, (H)(f_jid.left + 6), (H)(f_jid.top + 3), fw - 12,
                  ctx->field_jid[0] ? ctx->field_jid : "user@btron.org",
                  ctx->field_jid[0] ? COLOR_BLACK : COLOR_GRAY);
    y += 30;

    /* Item Type: User / Conference */
    drw_tc_string(dev, lx, (H)(y + 3), "Item Type:", COLOR_BLACK, 0);
    chat_draw_checkbox(dev, fx, (H)(y + 3), "Conference", ctx->field_item_type == 1);
    y += 28;

    /* Room Nick (when Conference) */
    drw_tc_string(dev, lx, (H)(y + 3), "Room Nick:", COLOR_BLACK, 0);
    RECT f_rnick = { fx, y, (H)(fx + fw), (H)(y + 22) };
    chat_draw_sunken_well(dev, &f_rnick, ctx->active_field_idx == 2);
    chat_draw_fit(dev, (H)(f_rnick.left + 6), (H)(f_rnick.top + 3), fw - 12,
                  ctx->field_room_nick[0] ? ctx->field_room_nick : "nick",
                  ctx->field_room_nick[0] ? COLOR_BLACK : COLOR_GRAY);

    /* Add (Default) & Cancel Global Light Buttons with Hover + Pressed */
    RECT btn_add, btn_cancel;
    chat_dialog_btn_rects(dev->width, dev->height, &btn_add, &btn_cancel);
    UI_BTN_PAL pal = ui_btn_pal_light();

    unsigned f_add = UI_BTN_DEFAULT;
    if (ctx->hover_btn == 1) f_add |= UI_BTN_HOVER;
    if (ctx->press_btn == 1 && ctx->hover_btn == 1) f_add |= UI_BTN_PRESSED;
    ui_button_draw(dev, &btn_add, "Add", f_add, &pal);

    unsigned f_ca = UI_BTN_NORMAL;
    if (ctx->hover_btn == 2) f_ca |= UI_BTN_HOVER;
    if (ctx->press_btn == 2 && ctx->hover_btn == 2) f_ca |= UI_BTN_PRESSED;
    ui_button_draw(dev, &btn_cancel, "Cancel", f_ca, &pal);
}

/* ── 4. Interactive Event Handlers ── */

static void chat_dispatch_main_cmd(WND *wnd, ChatWndContext *ctx, int cmd) {
    ChatClient *client = ctx->client;
    if (cmd == CHAT_CMD_SIGN_TOGGLE) {
        client->connected = !client->connected;
        client->status = client->connected ? CHAT_STATUS_ONLINE : CHAT_STATUS_OFFLINE;
        if (client->connected && ctx->login_nick[0]) {
            strncpy(client->nick, ctx->login_nick, sizeof(client->nick) - 1);
            strncpy(client->jid, ctx->login_jid, sizeof(client->jid) - 1);
        }
        snprintf(ctx->status_bar_text, sizeof(ctx->status_bar_text),
                 client->connected ? "roster updated." : "signed out.");
        chat_init_main_menu(ctx);
        chat_ipc_broadcast_presence(client);
    } else if (cmd == CHAT_CMD_ABOUT) {
        app_menu_create_about_dialog("Chat (Dengon)", "伝言チャット",
            "B-System XMPP / TRON IPC Chat Client (Dengon 1:1 UI)",
            "B-System 3.20 / Haiku Dengon",
            wnd->client.left + 40, wnd->client.top + 40);
    } else if (cmd == CHAT_CMD_QUIT) {
        cls_wnd(wnd);
    } else if (cmd == CHAT_CMD_ADD_ITEM) {
        open_chat_add_buddy_dialog(client);
    } else if (cmd == CHAT_CMD_JOIN_CONF) {
        open_chat_muc_window(client, CHAT_DEFAULT_ROOM);
    } else if (cmd == CHAT_CMD_PREFS) {
        open_chat_preferences_dialog(client);
    }
}

static void chat_edit_field(char *buf, int cap, UW key) {
    int len = (int)strlen(buf);
    if ((key == '\b' || key == 0x7F) && len > 0) {
        buf[len - 1] = '\0';
    } else if (key >= 32 && key <= 126 && len < cap - 1) {
        buf[len] = (char)key;
        buf[len + 1] = '\0';
    }
}

static void handle_chat_main_event(WND *wnd, const EVT *ev) {
    if (!wnd || !ev || !wnd->user_data) return;
    ChatWndContext *ctx = (ChatWndContext*)(uintptr_t)wnd->user_data;
    ChatClient *client = ctx->client;
    if (!client) return;

    H cw = (H)(wnd->client.right - wnd->client.left);
    H ch = (H)(wnd->client.bottom - wnd->client.top);
    H rx = (H)(ev->pos.x - wnd->client.left);
    H ry = (H)(ev->pos.y - wnd->client.top);

    if (ev->type == EV_MOUSE_MOVE) {
        if (ctx->menu_bar.active_menu >= 0 || ry < APP_MENU_BAR_HEIGHT) {
            if (app_menu_handle_mouse_move(&ctx->menu_bar, rx, ry)) {
                inval_wnd(wnd);
                return;
            }
        }
        if (!client->connected) {
            RECT b_sign = chat_login_signin_rect(cw, ch);
            int hov = ui_btn_hover_flag(&b_sign, rx, ry) ? 1 : 0;
            if (hov != ctx->hover_btn) {
                ctx->hover_btn = hov;
                inval_wnd(wnd);
            }
        }
        return;
    }

    if (ev->type == EV_BUT_UP) {
        if (ctx->press_btn == 1 && !client->connected) {
            RECT b_sign = chat_login_signin_rect(cw, ch);
            ctx->press_btn = 0;
            if (ui_btn_hover_flag(&b_sign, rx, ry)) {
                chat_dispatch_main_cmd(wnd, ctx, CHAT_CMD_SIGN_TOGGLE);
            }
            inval_wnd(wnd);
        } else {
            ctx->press_btn = 0;
        }
        return;
    }

    if (ev->type == EV_KEY_DOWN) {
        int cmd = 0;
        if (app_menu_handle_key(&ctx->menu_bar, ev->key, (uint16_t)(uintptr_t)ev->data, &cmd)) {
            if (cmd > 0) chat_dispatch_main_cmd(wnd, ctx, cmd);
            inval_wnd(wnd);
            return;
        }
        if (!client->connected) {
            if (ev->key == '\t' || ev->key == BTRON_KEY_TAB) {
                ctx->login_focus_field = (ctx->login_focus_field + 1) % 5;
            } else if (ev->key == '\r' || ev->key == '\n' || ev->key == BTRON_KEY_RETURN) {
                chat_dispatch_main_cmd(wnd, ctx, CHAT_CMD_SIGN_TOGGLE);
            } else if (ctx->login_focus_field == 0) {
                chat_edit_field(ctx->login_nick, sizeof(ctx->login_nick), ev->key);
            } else if (ctx->login_focus_field == 1) {
                chat_edit_field(ctx->login_jid, sizeof(ctx->login_jid), ev->key);
            } else if (ctx->login_focus_field == 2) {
                chat_edit_field(ctx->login_pass, sizeof(ctx->login_pass), ev->key);
            } else if (ctx->login_focus_field == 3) {
                chat_edit_field(ctx->login_server, sizeof(ctx->login_server), ev->key);
            } else if (ctx->login_focus_field == 4) {
                chat_edit_field(ctx->login_port, sizeof(ctx->login_port), ev->key);
            }
            inval_wnd(wnd);
        } else if (ev->key == '\r' || ev->key == '\n' || ev->key == BTRON_KEY_RETURN) {
            if (ctx->selected_roster_idx >= 0 && ctx->selected_roster_idx < client->roster_count) {
                ChatRosterItem *it = &client->roster[ctx->selected_roster_idx];
                if (chat_roster_category(it) == 3) open_chat_muc_window(client, it->nick);
                else open_chat_private_window(client, it->nick);
            }
        }
        return;
    }

    if (ev->type == EV_BUT_DOWN) {
        if (ctx->menu_bar.active_menu >= 0 || ry < APP_MENU_BAR_HEIGHT) {
            int cmd = 0, sub = 0;
            if (app_menu_handle_mouse_down(&ctx->menu_bar, rx, ry, &cmd, &sub)) {
                if (cmd > 0) chat_dispatch_main_cmd(wnd, ctx, cmd);
                inval_wnd(wnd);
                return;
            }
            if (ry < APP_MENU_BAR_HEIGHT) { inval_wnd(wnd); return; }
        }

        if (!client->connected) {
            RECT b_sign = chat_login_signin_rect(cw, ch);
            if (ui_btn_hover_flag(&b_sign, rx, ry)) {
                ctx->press_btn = 1;
                ctx->hover_btn = 1;
                inval_wnd(wnd);
                return;
            }
            H y0 = (H)(APP_MENU_BAR_HEIGHT + 24);
            if (ry >= y0 && ry < y0 + 24)        ctx->login_focus_field = 0;
            else if (ry >= y0 + 28 && ry < y0 + 52) ctx->login_focus_field = 1;
            else if (ry >= y0 + 56 && ry < y0 + 80) ctx->login_focus_field = 2;
            else if (ry >= y0 + 82 && ry < y0 + 102) ctx->login_ssl = !ctx->login_ssl;
            else if (ry >= y0 + 106 && ry < y0 + 130) ctx->login_focus_field = 3;
            else if (ry >= y0 + 134 && ry < y0 + 158) ctx->login_focus_field = 4;
            else if (ry >= y0 + 178 && ry < y0 + 198) ctx->login_register = !ctx->login_register;
            else if (ry >= y0 + 200 && ry < y0 + 220) ctx->login_auto = !ctx->login_auto;
            inval_wnd(wnd);
            return;
        }

        /* Roster tree hit-testing (matches list_r.top + 4) */
        int cur_y = APP_MENU_BAR_HEIGHT + 4;
        for (int g = 0; g < 5; g++) {
            if (ry >= cur_y && ry < cur_y + 18) {
                ctx->group_expanded[g] = !ctx->group_expanded[g];
                inval_wnd(wnd);
                return;
            }
            cur_y += 18;
            if (!ctx->group_expanded[g]) continue;
            for (int i = 0; i < client->roster_count; i++) {
                if (chat_roster_category(&client->roster[i]) != g) continue;
                if (ry >= cur_y && ry < cur_y + 18) {
                    if (ctx->selected_roster_idx == i) {
                        /* Second click opens conversation / conference */
                        if (g == 3) open_chat_muc_window(client, client->roster[i].nick);
                        else        open_chat_private_window(client, client->roster[i].nick);
                    } else {
                        ctx->selected_roster_idx = i;
                        snprintf(ctx->status_bar_text, sizeof(ctx->status_bar_text),
                                 "%s (%s)", client->roster[i].nick, client->roster[i].jid);
                    }
                    inval_wnd(wnd);
                    return;
                }
                cur_y += 18;
            }
        }
    }
}

static void chat_send_input(WND *wnd, ChatWndContext *ctx) {
    if (ctx->input_len <= 0) return;
    /* Split multi-line Shift+Enter message into individual lines for transcript readability */
    const char *p = ctx->input_buf;
    while (*p) {
        char line[CHAT_MAX_LINE_LEN];
        const char *nl = strchr(p, '\n');
        int ln = nl ? (int)(nl - p) : (int)strlen(p);
        if (ln >= (int)sizeof(line)) ln = (int)sizeof(line) - 1;
        memcpy(line, p, (size_t)ln);
        line[ln] = '\0';
        if (ln > 0) {
            if (ctx->wnd_type == CHAT_WND_MUC) {
                chat_ipc_send_muc_message(ctx->client, ctx->target_room_or_nick, line);
            } else {
                chat_ipc_send_private_message(ctx->client, ctx->target_room_or_nick, line);
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    ctx->input_buf[0] = '\0';
    ctx->input_len = 0;
    ctx->cursor_pos = 0;
    inval_wnd(wnd);
}

static void handle_chat_conversation_event(WND *wnd, const EVT *ev) {
    if (!wnd || !ev || !wnd->user_data) return;
    ChatWndContext *ctx = (ChatWndContext*)(uintptr_t)wnd->user_data;
    ChatClient *client = ctx->client;
    if (!client) return;

    H rx = (H)(ev->pos.x - wnd->client.left);
    H ry = (H)(ev->pos.y - wnd->client.top);

    if (ev->type == EV_MOUSE_MOVE) {
        if (ctx->menu_bar.active_menu >= 0 || ry < APP_MENU_BAR_HEIGHT) {
            if (app_menu_handle_mouse_move(&ctx->menu_bar, rx, ry)) {
                inval_wnd(wnd);
            }
        }
        return;
    }

    if (ev->type == EV_KEY_DOWN) {
        int cmd = 0;
        uint16_t mod = (uint16_t)(uintptr_t)ev->data;
        if (app_menu_handle_key(&ctx->menu_bar, ev->key, mod, &cmd)) {
            if (cmd == CHAT_CMD_CLOSE_CHAT) { cls_wnd(wnd); return; }
            if (cmd == CHAT_CMD_CLEAR_LOG)  { ctx->history_count = 0; inval_wnd(wnd); return; }
            inval_wnd(wnd);
            return;
        }
        UW key = ev->key;
        if (key == '\r' || key == '\n' || key == BTRON_KEY_RETURN) {
            if ((mod & BTRON_KMOD_SHIFT) != 0) {
                /* Shift+Enter inserts a newline inside the message input pane */
                if (ctx->input_len < CHAT_MAX_LINE_LEN - 1) {
                    ctx->input_buf[ctx->input_len++] = '\n';
                    ctx->input_buf[ctx->input_len] = '\0';
                    inval_wnd(wnd);
                }
            } else {
                chat_send_input(wnd, ctx);
            }
        } else if (key == '\b' || key == 0x7F) {
            if (ctx->input_len > 0) {
                ctx->input_buf[--ctx->input_len] = '\0';
                inval_wnd(wnd);
            }
        } else if (key >= 32 && key <= 126 && ctx->input_len < CHAT_MAX_LINE_LEN - 1) {
            ctx->input_buf[ctx->input_len++] = (char)key;
            ctx->input_buf[ctx->input_len] = '\0';
            inval_wnd(wnd);
        }
    } else if (ev->type == EV_BUT_DOWN) {
        if (ctx->menu_bar.active_menu >= 0 || ry < APP_MENU_BAR_HEIGHT) {
            int cmd = 0, sub = 0;
            if (app_menu_handle_mouse_down(&ctx->menu_bar, rx, ry, &cmd, &sub)) {
                if (cmd == CHAT_CMD_CLOSE_CHAT) { cls_wnd(wnd); return; }
                if (cmd == CHAT_CMD_CLEAR_LOG)  { ctx->history_count = 0; }
                inval_wnd(wnd);
                return;
            }
            if (ry < APP_MENU_BAR_HEIGHT) { inval_wnd(wnd); return; }
        }
    }
}

static void chat_dialog_commit(WND *wnd, ChatWndContext *ctx) {
    ChatClient *client = ctx->client;
    if (client && client->roster_count < CHAT_MAX_ROSTER) {
        ChatRosterItem *item = &client->roster[client->roster_count++];
        strncpy(item->jid, ctx->field_jid[0] ? ctx->field_jid : "newuser@btron.org", sizeof(item->jid) - 1);
        strncpy(item->nick, ctx->field_nick[0] ? ctx->field_nick : "NewBuddy", sizeof(item->nick) - 1);
        strncpy(item->group, (ctx->field_item_type == 1) ? "Conferences" : "Online", sizeof(item->group) - 1);
        item->status = CHAT_STATUS_ONLINE;
        strncpy(item->status_text, (ctx->field_item_type == 1) ? "Conference" : "Online", sizeof(item->status_text) - 1);
        if (client->roster_wnd) inval_wnd(client->roster_wnd);
    }
    cls_wnd(wnd);
}

static void handle_chat_dialog_event(WND *wnd, const EVT *ev) {
    if (!wnd || !ev || !wnd->user_data) return;
    ChatWndContext *ctx = (ChatWndContext*)(uintptr_t)wnd->user_data;

    H cw = (H)(wnd->client.right - wnd->client.left);
    H ch = (H)(wnd->client.bottom - wnd->client.top);
    H rx = (H)(ev->pos.x - wnd->client.left);
    H ry = (H)(ev->pos.y - wnd->client.top);
    RECT btn_add, btn_cancel;
    chat_dialog_btn_rects(cw, ch, &btn_add, &btn_cancel);

    if (ev->type == EV_MOUSE_MOVE) {
        int hov = ui_btn_hover_flag(&btn_add, rx, ry) ? 1 :
                  (ui_btn_hover_flag(&btn_cancel, rx, ry) ? 2 : 0);
        if (hov != ctx->hover_btn) {
            ctx->hover_btn = hov;
            inval_wnd(wnd);
        }
        return;
    }

    if (ev->type == EV_BUT_UP) {
        int cap = ctx->press_btn;
        ctx->press_btn = 0;
        if (cap == 1 && ui_btn_hover_flag(&btn_add, rx, ry)) {
            chat_dialog_commit(wnd, ctx);
            return;
        }
        if (cap == 2 && ui_btn_hover_flag(&btn_cancel, rx, ry)) {
            cls_wnd(wnd);
            return;
        }
        if (cap) inval_wnd(wnd);
        return;
    }

    if (ev->type == EV_KEY_DOWN) {
        if (ev->key == '\t' || ev->key == BTRON_KEY_TAB) {
            ctx->active_field_idx = (ctx->active_field_idx + 1) % 3;
        } else if (ev->key == '\r' || ev->key == '\n' || ev->key == BTRON_KEY_RETURN) {
            chat_dialog_commit(wnd, ctx);
            return;
        } else if (ev->key == 27 || ev->key == BTRON_KEY_ESCAPE) {
            cls_wnd(wnd);
            return;
        } else if (ctx->active_field_idx == 0) {
            chat_edit_field(ctx->field_nick, sizeof(ctx->field_nick), ev->key);
        } else if (ctx->active_field_idx == 1) {
            chat_edit_field(ctx->field_jid, sizeof(ctx->field_jid), ev->key);
        } else if (ctx->active_field_idx == 2) {
            chat_edit_field(ctx->field_room_nick, sizeof(ctx->field_room_nick), ev->key);
        }
        inval_wnd(wnd);
        return;
    }

    if (ev->type == EV_BUT_DOWN) {
        if (ui_btn_hover_flag(&btn_add, rx, ry)) {
            ctx->press_btn = 1; ctx->hover_btn = 1; inval_wnd(wnd); return;
        }
        if (ui_btn_hover_flag(&btn_cancel, rx, ry)) {
            ctx->press_btn = 2; ctx->hover_btn = 2; inval_wnd(wnd); return;
        }
        if (ry >= 14 && ry < 38)       ctx->active_field_idx = 0;
        else if (ry >= 44 && ry < 68)  ctx->active_field_idx = 1;
        else if (ry >= 74 && ry < 96)  ctx->field_item_type = !ctx->field_item_type;
        else if (ry >= 102 && ry < 126) ctx->active_field_idx = 2;
        inval_wnd(wnd);
    }
}

/* ── 5. Window Launchers ── */

static void destroy_chat_wnd(WND *wnd) {
    if (!wnd || !wnd->user_data) return;
    ChatWndContext *ctx = (ChatWndContext*)(uintptr_t)wnd->user_data;
    if (ctx->client) {
        if (ctx->client->roster_wnd == wnd) ctx->client->roster_wnd = NULL;
        if (ctx->client->muc_wnd == wnd)    ctx->client->muc_wnd = NULL;
    }
    free(ctx);
    wnd->user_data = 0;
}

WND* open_chat_main_window(ChatClient *client) {
    if (!client) return NULL;
    if (client->roster_wnd) {
        top_wnd(client->roster_wnd);
        return client->roster_wnd;
    }

    char title[96];
    snprintf(title, sizeof(title), "Chat — %s", client->jid);
    WND *w = opn_wnd(title, 60, 40, 292, 460,
                     WND_ATTR_TITLE | WND_ATTR_CLOSE | WND_ATTR_RESIZE | WND_ATTR_BORDER);
    if (!w) return NULL;

    ChatWndContext *ctx = (ChatWndContext*)calloc(1, sizeof(ChatWndContext));
    ctx->wnd_type = CHAT_WND_ROSTER;
    ctx->client = client;
    ctx->selected_roster_idx = 0;
    for (int i = 0; i < 5; i++) ctx->group_expanded[i] = TRUE;
    strncpy(ctx->login_nick, client->nick, sizeof(ctx->login_nick) - 1);
    strncpy(ctx->login_jid, client->jid, sizeof(ctx->login_jid) - 1);
    strncpy(ctx->login_pass, "btron320", sizeof(ctx->login_pass) - 1);
    strncpy(ctx->login_server, client->server, sizeof(ctx->login_server) - 1);
    strncpy(ctx->login_port, "5223", sizeof(ctx->login_port) - 1);
    ctx->login_ssl = TRUE;
    ctx->login_auto = TRUE;
    strncpy(ctx->status_bar_text, "roster updated.", sizeof(ctx->status_bar_text) - 1);
    chat_init_main_menu(ctx);

    w->user_data = (VW)(uintptr_t)ctx;
    w->paint = paint_chat_main_window;
    w->event_handler = handle_chat_main_event;
    w->destroy = destroy_chat_wnd;
    w->menu_open = chat_is_menu_open;

    client->roster_wnd = w;
    return w;
}

WND* open_chat_muc_window(ChatClient *client, const char *room_name) {
    if (!client) return NULL;
    if (client->muc_wnd) {
        top_wnd(client->muc_wnd);
        return client->muc_wnd;
    }

    const char *rname = room_name ? room_name : CHAT_DEFAULT_ROOM;
    char title[96];
    snprintf(title, sizeof(title), "%s@conference.%s", rname, client->server);

    WND *w = opn_wnd(title, 360, 40, 540, 380,
                     WND_ATTR_TITLE | WND_ATTR_CLOSE | WND_ATTR_RESIZE | WND_ATTR_BORDER);
    if (!w) return NULL;

    ChatWndContext *ctx = (ChatWndContext*)calloc(1, sizeof(ChatWndContext));
    ctx->wnd_type = CHAT_WND_MUC;
    ctx->client = client;
    strncpy(ctx->target_room_or_nick, rname, sizeof(ctx->target_room_or_nick) - 1);
    chat_init_conv_menu(ctx);

    w->user_data = (VW)(uintptr_t)ctx;
    w->paint = paint_chat_conversation_window;
    w->event_handler = handle_chat_conversation_event;
    w->destroy = destroy_chat_wnd;
    w->menu_open = chat_is_menu_open;

    client->muc_wnd = w;

    append_message_to_wnd(w, "System", "Welcome to B-System 3.20 Dengon Conference (#btron-hall)!", CHAT_MSG_SYSTEM, COLOR_DKGRAY);
    return w;
}

WND* open_chat_private_window(ChatClient *client, const char *target_nick) {
    if (!client || !target_nick) return NULL;

    char title[64];
    snprintf(title, sizeof(title), "%s", target_nick);

    WND *w = opn_wnd(title, 180, 120, 440, 340,
                     WND_ATTR_TITLE | WND_ATTR_CLOSE | WND_ATTR_RESIZE | WND_ATTR_BORDER);
    if (!w) return NULL;

    ChatWndContext *ctx = (ChatWndContext*)calloc(1, sizeof(ChatWndContext));
    ctx->wnd_type = CHAT_WND_PRIVATE;
    ctx->client = client;
    strncpy(ctx->target_room_or_nick, target_nick, sizeof(ctx->target_room_or_nick) - 1);
    chat_init_conv_menu(ctx);

    w->user_data = (VW)(uintptr_t)ctx;
    w->paint = paint_chat_conversation_window;
    w->event_handler = handle_chat_conversation_event;
    w->destroy = destroy_chat_wnd;
    w->menu_open = chat_is_menu_open;

    if (client->private_wnd_count < 8) {
        client->private_wnds[client->private_wnd_count++] = w;
    }
    return w;
}

WND* open_chat_add_buddy_dialog(ChatClient *client) {
    if (!client) return NULL;

    WND *w = opn_wnd("Add Contact", 140, 100, 340, 196,
                     WND_ATTR_TITLE | WND_ATTR_CLOSE | WND_ATTR_BORDER);
    if (!w) return NULL;

    ChatWndContext *ctx = (ChatWndContext*)calloc(1, sizeof(ChatWndContext));
    ctx->wnd_type = CHAT_WND_BUDDY;
    ctx->client = client;
    strncpy(ctx->field_group, "Online", sizeof(ctx->field_group) - 1);
    strncpy(ctx->field_room_nick, client->nick, sizeof(ctx->field_room_nick) - 1);

    w->user_data = (VW)(uintptr_t)ctx;
    w->paint = paint_chat_dialog_window;
    w->event_handler = handle_chat_dialog_event;
    w->destroy = destroy_chat_wnd;

    return w;
}

WND* open_chat_preferences_dialog(ChatClient *client) {
    if (!client) return NULL;
    return open_chat_add_buddy_dialog(client);
}

/* Global Application Entry Point */
WND* launch_beos_chat(void) {
    chat_ipc_init();
    ChatClient *client = chat_ipc_register_client(NULL);
    if (!client) return NULL;

    WND *roster = open_chat_main_window(client);
    open_chat_muc_window(client, CHAT_DEFAULT_ROOM);
    return roster;
}
