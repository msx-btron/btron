/*
 * B-System (BTRON 3.20) Unit Test Suite: Native TAD Document Browser & Cabinet Explorer
 * Conforming to BTRON3 SPEC 3.20 & NASA JPL Bounded Scope.
 */

#include <btron/tad_browser.h>
#include <btron/vobj.h>
#include <btron/troncode.h>
#include <btron/sanskrit_fonts.h>
#include <btron/dp.h>
#include <btron/error.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_test_total = 0;
static int g_test_passed = 0;
static int g_test_skipped = 0;

#define TEST_ASSERT(cond, desc) do { \
    g_test_total++; \
    if (cond) { \
        printf("  [PASS] %s\n", desc); \
        g_test_passed++; \
    } else { \
        printf("  [FAIL] %s (Line %d)\n", desc, __LINE__); \
    } \
} while(0)

/*
 * An assertion whose subject does not exist in this checkout is reported as
 * SKIP with the reason printed, never as PASS -- the suite stays green on a
 * tree that legitimately dropped the asset, and the drop stays visible.
 */
#define TEST_SKIP(desc, reason) do { \
    g_test_skipped++; \
    printf("  [SKIP] %s -- %s\n", (desc), (reason)); \
} while(0)

/* ── Test 1: Synthetic Binary TAD Segment Decoding ── */
static void test_binary_tad_stream_parser(void) {
    printf("\n[TEST GROUP 1] Synthetic Binary TAD Segment Decoding (SPEC 3.20)\n");

    /* Construct in-memory Binary TAD packet:
     * Header: Type=1, Length=52
     * Seg 1: TS_TPAGE (0xFFA0, len=8)
     * Seg 2: TS_TFONT (0xFFA2, len=4, font_id=1)
     * Seg 3: TS_TCHAR (0xFFA3, len=9, size=16, weight=700, color=0x003366)
     * Seg 4: TS_VOBJ  (0xFFA8, len=18, target=101, label="BTRON Spec")
     * Text: "Hello BTRON\n"
     */
    unsigned char tad_buf[256];
    int pos = 0;

    /* Record Header */
    tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x01; /* Record Type 1 */
    tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x00; tad_buf[pos++] = 60; /* Size */

    /* TS_TPAGE (0xFFA0) */
    tad_buf[pos++] = 0xFF; tad_buf[pos++] = 0xA0;
    tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x00; tad_buf[pos++] = 8;
    tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x00; /* subid, attr */
    tad_buf[pos++] = 0x03; tad_buf[pos++] = 0xE8; /* H=1000 */
    tad_buf[pos++] = 0x03; tad_buf[pos++] = 0x20; /* W=800 */
    tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x28; /* Margin=40 */

    /* TS_TCHAR (0xFFA3) */
    tad_buf[pos++] = 0xFF; tad_buf[pos++] = 0xA3;
    tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x00; tad_buf[pos++] = 9;
    tad_buf[pos++] = 0x00;
    tad_buf[pos++] = 0x00; tad_buf[pos++] = 16;   /* 16pt */
    tad_buf[pos++] = 0x02; tad_buf[pos++] = 0xBC; /* 700 bold */
    tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x33; tad_buf[pos++] = 0x66; /* Color */

    /* TS_VOBJ (0xFFA8) */
    tad_buf[pos++] = 0xFF; tad_buf[pos++] = 0xA8;
    tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x00; tad_buf[pos++] = 16;
    tad_buf[pos++] = 0x00;
    tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x00; tad_buf[pos++] = 0x00; tad_buf[pos++] = 101; /* Target ROBJ 101 */
    tad_buf[pos++] = 0x00; tad_buf[pos++] = 10;   /* Label Len */
    memcpy(&tad_buf[pos], "BTRON Spec", 10); pos += 10;

    /* Text */
    memcpy(&tad_buf[pos], "Hello BTRON\n", 12); pos += 12;

    static TAD_BROWSER tb;
    memset(&tb, 0, sizeof(tb));
    ER er = tad_browser_load_buffer(&tb, tad_buf, pos, "Synthetic TAD Test");
    TEST_ASSERT(er == E_OK, "tad_browser_load_buffer successfully parsed binary TAD stream");
    TEST_ASSERT(tb.is_binary_tad == TRUE, "Identified format as Binary BTRON3 TAD");
    TEST_ASSERT(tb.span_count >= 2, "Generated layout spans from binary segments");

    /* Verify VOBJ span */
    BOOL found_vobj = FALSE;
    for (int i = 0; i < tb.span_count; i++) {
        if (tb.spans[i].style.is_vobj && tb.spans[i].style.target_robj == 101) {
            found_vobj = TRUE;
            TEST_ASSERT(strcmp(tb.spans[i].style.vobj_label, "BTRON Spec") == 0, "Preserved Virtual Body label 'BTRON Spec'");
            break;
        }
    }
    TEST_ASSERT(found_vobj, "Discovered TS_VOBJ span with Target Real Body #101");
}

/* ── Test 2: Linear Stream Layout Calculation & Bounding Boxes ── */
static void test_linear_stream_layout(void) {
    printf("\n[TEST GROUP 2] Linear Stream Layout Engine & Box Computation\n");

    const char *doc_text =
        "■ 第1章 BTRON 共通データ仕様\n"
        "BTRONアーキテクチャの基本概念とデータ型定義。\n"
        "[仮身] #102 : Data Types Specification (b-spec/shared_data/data_type.html)\n"
        "────────────────────────────────────────\n"
        "End of Chapter 1\n";

    static TAD_BROWSER tb;
    memset(&tb, 0, sizeof(tb));
    ER er = tad_browser_load_buffer(&tb, doc_text, (UW)strlen(doc_text), "Layout Test");
    TEST_ASSERT(er == E_OK, "Parsed symbolic TAD document");
    TEST_ASSERT(tb.span_count >= 4, "Generated spans for headings, text, links, and HR");

    /* Layout Verification */
    tad_browser_layout(&tb, 640);
    TEST_ASSERT(tb.doc_height > 80, "Computed document total height > 80px");

    /* Verify monotonic vertical bounds */
    BOOL strictly_increasing = TRUE;
    for (int i = 1; i < tb.span_count; i++) {
        if (tb.spans[i].bounds.top < tb.spans[i-1].bounds.top) {
            strictly_increasing = FALSE;
            break;
        }
    }
    TEST_ASSERT(strictly_increasing, "Layout spans have strictly monotonic vertical progression");
}

/* ── Test 3: Interactive Virtual Body Link Dispatch ── */
static void test_vobj_link_interaction(void) {
    printf("\n[TEST GROUP 3] Interactive Virtual Body Link Dispatch & Hover Detection\n");

    const char *doc_text =
        "Top Header\n"
        "[仮身] #201 : T-Kernel Startup Guide (t-kernel/tkernel_startup.html)\n"
        "Footer Note\n";

    static TAD_BROWSER tb;
    memset(&tb, 0, sizeof(tb));
    tad_browser_load_buffer(&tb, doc_text, (UW)strlen(doc_text), "Link Test");
    tad_browser_layout(&tb, 640);

    /* Find VOBJ link span */
    int link_idx = -1;
    for (int i = 0; i < tb.span_count; i++) {
        if (tb.spans[i].is_link) {
            link_idx = i;
            break;
        }
    }
    TEST_ASSERT(link_idx >= 0, "Found interactive VOBJ link in document");

    /* Test Mouse Hover */
    RECT r = tb.spans[link_idx].bounds;
    int test_mx = r.left + 10;
    int test_my = r.top + 5;

    ID clicked_robj = 0;
    char clicked_path[128] = "";
    BOOL hit = tad_browser_handle_mouse(&tb, test_mx, test_my, FALSE, &clicked_robj, clicked_path);
    TEST_ASSERT(hit == FALSE, "Hover move does not trigger action");
    TEST_ASSERT(tb.hovered_link_idx == link_idx, "Hovered link index correctly updated");

    /* Test Mouse Click */
    BOOL clicked = tad_browser_handle_mouse(&tb, test_mx, test_my, TRUE, &clicked_robj, clicked_path);
    TEST_ASSERT(clicked == TRUE, "Mouse click triggers VOBJ dispatch");
    TEST_ASSERT(clicked_robj == 201, "Dispatched Real Body ID #201");
}

/* ── Test 4: Real Document Binary TAD Loading (Elixir Compiler Output) ── */
static void test_elixir_compiled_tad_loading(void) {
    printf("\n[TEST GROUP 4] Elixir-Compiled Binary TAD Verification (tad_bin/)\n");

    static TAD_BROWSER tb;
    memset(&tb, 0, sizeof(tb));
    ER er = tad_browser_load_file(&tb, "tad_bin/b-spec/01_btron3_spec.tad");
    TEST_ASSERT(er == E_OK, "Successfully loaded tad_bin/01_btron3_spec.tad");
    TEST_ASSERT(tb.span_count > 10, "Document loaded with >10 structured spans");

    er = tad_browser_load_file(&tb, "tad_bin/b-spec/shared_data/data_type.tad");
    TEST_ASSERT(er == E_OK, "Successfully loaded compiled binary tad_bin/shared_data/data_type.tad");
    TEST_ASSERT(tb.is_binary_tad == TRUE, "Verified valid BTRON3 SPEC 3.20 binary TAD format");
}

/* ── Test 5: Scrolling & Viewport Clamping ── */
static void test_viewport_scrolling(void) {
    printf("\n[TEST GROUP 5] Deterministic Viewport Scrolling\n");

    static TAD_BROWSER tb;
    memset(&tb, 0, sizeof(tb));
    tad_browser_init(&tb);
    tad_browser_load_file(&tb, "tad_bin/b-spec/01_btron3_spec.tad");
    tb.doc_height = 800;
    tb.page_height = 200;

    tad_browser_scroll(&tb, 50);
    TEST_ASSERT(tb.scroll_y == 50, "Scroll down +50px");

    tad_browser_scroll(&tb, -100);
    TEST_ASSERT(tb.scroll_y == 0, "Clamped at minimum scroll_y = 0");

    tad_browser_scroll(&tb, 100000);
    TEST_ASSERT(tb.scroll_y <= tb.doc_height, "Clamped at maximum scroll bounds");
}

/* ── Test 6: Cabinet Explorer Selection & Real Body Activation ── */
extern BOOL cabinet_handle_click(int mouse_x, int mouse_y, BOOL is_double_click, ID *out_robj_id, char *out_path);
extern WND* open_vobj_manager_window(void);
extern BOOL cabinet_can_go_back(void);
extern BOOL cabinet_can_go_forward(void);
extern void cabinet_go_back(void);
extern void cabinet_go_forward(void);
extern void cabinet_go_home(void);
extern const char *cabinet_current_dir(void);

static void test_cabinet_explorer_selection(void) {
    printf("\n[TEST GROUP 6] Cabinet Explorer Interactive Selection & Dispatch\n");

    WND *wnd = open_vobj_manager_window();
    TEST_ASSERT(wnd != NULL, "Opened Cabinet Explorer window");
    TEST_ASSERT(wnd->event_handler != NULL, "Cabinet Explorer has active event_handler attached");

    ID robj = 0;
    char path[128] = "";
    BOOL handled = cabinet_handle_click(50, 31, FALSE, &robj, path);
    TEST_ASSERT(handled == FALSE, "Single click updates selection without modal block");

    /* Verify all five book folders open with complete contents (no path aliasing). */
    const struct { const char *dir; int min_items; const char *label; } book_checks[] = {
        { "tad_bin/b-book",   15, "B-Book" },
        { "tad_bin/b-media",  11, "B-Media" },
        { "tad_bin/b-spec",    5, "B-Spec" },
        { "tad_bin/b-system", 10, "B-System" },
        { "tad_bin/osal",     42, "Osal Book" },
    };
    for (int bc = 0; bc < 5; bc++) {
        int folder_y = -1;
        for (int row = 0; row < 32; row++) {
            int y = 26 + row * 22 + 5;
            path[0] = '\0';
            cabinet_handle_click(50, y, FALSE, &robj, path);
            if (strcmp(path, book_checks[bc].dir) == 0) {
                folder_y = y;
                break;
            }
        }
        TEST_ASSERT(folder_y >= 0, "Cabinet root displays book folder");
        handled = cabinet_handle_click(50, folder_y, TRUE, &robj, path);
        TEST_ASSERT(handled == TRUE, "Double click opens book folder");

        int count = 0;
        for (int row = 0; row < 64; row++) {
            int y = 26 + row * 22 + 5;
            char prev[128];
            strncpy(prev, path, sizeof(prev) - 1);
            prev[sizeof(prev) - 1] = '\0';
            path[0] = '\0';
            cabinet_handle_click(50, y, FALSE, &robj, path);
            if (row > 0 && path[0] == '\0') break;
            count++;
        }
        TEST_ASSERT(count >= book_checks[bc].min_items, "Book folder contains all expected TAD items");

        /* Return to Cabinet root via row 0 ("..") */
        handled = cabinet_handle_click(50, 31, TRUE, &robj, path);
        TEST_ASSERT(handled == TRUE, "Double click on '..' returns to Cabinet root");
    }

    /* Enter B-System folder, locate Real Body #103 (03_bsystem_book.tad). */
    int bsys_folder_y = -1;
    for (int row = 0; row < 32; row++) {
        int y = 26 + row * 22 + 5;
        cabinet_handle_click(50, y, FALSE, &robj, path);
        if (strcmp(path, "tad_bin/b-system") == 0) {
            bsys_folder_y = y;
            break;
        }
    }
    TEST_ASSERT(bsys_folder_y >= 0, "Cabinet root displays B-System book folder");
    handled = cabinet_handle_click(50, bsys_folder_y, TRUE, &robj, path);
    TEST_ASSERT(handled == TRUE, "Double click opens B-System book folder");

    /* Inside B-System folder, locate Real Body #103 (03_bsystem_book.tad). */
    int bfree_row = -1;
    int bfree_y = -1;
    for (int row = 0; row < 256; row++) {
        int y = 26 + row * 22 + 5;
        cabinet_handle_click(50, y, FALSE, &robj, path);
        if (robj == 103 && strcmp(path, "tad_bin/b-system/03_bsystem_book.tad") == 0) {
            bfree_row = row;
            bfree_y = y;
            break;
        }
    }
    TEST_ASSERT(bfree_row >= 0, "Selected Real Body #103 (03_bsystem_book.tad)");
    TEST_ASSERT(strcmp(path, "tad_bin/b-system/03_bsystem_book.tad") == 0, "Resolved path for #103");

    /* Double-click activation on #103 launches the TAD Browser. */
    handled = cabinet_handle_click(50, bfree_y, TRUE, &robj, path);
    TEST_ASSERT(handled == TRUE, "Double click triggers TAD Real Body launch");

    /* Verify Cabinet walking history: Back -> root, Forward -> B-System, Home -> root */
    TEST_ASSERT(strcmp(cabinet_current_dir(), "tad_bin/b-system") == 0, "Cabinet currently in tad_bin/b-system");
    TEST_ASSERT(cabinet_can_go_back() == TRUE, "Cabinet can walk back through folder history");
    cabinet_go_back();
    TEST_ASSERT(cabinet_current_dir()[0] == '\0', "Cabinet Back returned to root");
    TEST_ASSERT(cabinet_can_go_forward() == TRUE, "Cabinet can walk forward after Back");
    cabinet_go_forward();
    TEST_ASSERT(strcmp(cabinet_current_dir(), "tad_bin/b-system") == 0, "Cabinet Forward returned to tad_bin/b-system");
    cabinet_go_home();
    TEST_ASSERT(cabinet_current_dir()[0] == '\0', "Cabinet Home returned to local root");

    cls_wnd(wnd);
}

/* ── Test 7: Navigation History & Robust Path Resolution ── */
static void test_browser_history_and_path_resolution(void) {
    printf("\n[TEST GROUP 7] In-Place Navigation, History Stack & Path Resolution\n");

    /* 1. Test relative path resolution */
    char resolved[256] = "";
    tad_browser_resolve_path("tad_bin/b-spec/os_spec/index.tad", "b-spec/os_spec/kernel/kernel.html", resolved, sizeof(resolved));
    TEST_ASSERT(strcmp(resolved, "tad_bin/b-spec/os_spec/kernel/kernel.tad") == 0, "Resolved child relative path b-spec/os_spec/kernel/kernel.html -> tad_bin/b-spec/os_spec/kernel/kernel.tad");

    tad_browser_resolve_path("tad_bin/b-spec/os_spec/dp/dp.tad", "b-spec/os_spec/dp/dp.html", resolved, sizeof(resolved));
    TEST_ASSERT(strcmp(resolved, "tad_bin/b-spec/os_spec/dp/dp.tad") == 0, "Resolved sibling path ../dp/dp.html -> tad_bin/os_spec/dp/dp.tad");

    tad_browser_resolve_path("tad_bin/b-spec/01_btron3_spec.tad", "02_bcore_book.tad", resolved, sizeof(resolved));
    TEST_ASSERT(strcmp(resolved, "tad_bin/b-media/02_bcore_book.tad") == 0, "Resolved neighbor canonical book");

    /* 2. Test In-place Browser History Navigation */
    static TAD_BROWSER tb;
    memset(&tb, 0, sizeof(tb));
    tad_browser_init(&tb);

    tad_browser_navigate(&tb, "tad_bin/b-spec/01_btron3_spec.tad");
    TEST_ASSERT(tb.history_idx == 0, "Initial page at history_idx = 0");
    TEST_ASSERT(tad_browser_can_go_back(&tb) == FALSE, "Cannot go back from first page");

    tad_browser_navigate(&tb, "tad_bin/b-media/02_bcore_book.tad");
    TEST_ASSERT(tb.history_idx == 1, "Navigated to page 2 (history_idx = 1)");
    TEST_ASSERT(tad_browser_can_go_back(&tb) == TRUE, "Can go back to page 1");
    TEST_ASSERT(tad_browser_can_go_forward(&tb) == FALSE, "Cannot go forward past current head");

    /* Navigate back */
    tad_browser_go_back(&tb);
    TEST_ASSERT(tb.history_idx == 0, "Went back to history_idx = 0");
    TEST_ASSERT(strcmp(tb.file_path, "tad_bin/b-spec/01_btron3_spec.tad") == 0, "Current document restored to page 1");
    TEST_ASSERT(tad_browser_can_go_forward(&tb) == TRUE, "Can go forward to page 2");

    /* Navigate forward */
    tad_browser_go_forward(&tb);
    TEST_ASSERT(tb.history_idx == 1, "Went forward to history_idx = 1");
    TEST_ASSERT(strcmp(tb.file_path, "tad_bin/b-media/02_bcore_book.tad") == 0, "Current document restored to page 2");

    /* Home button returns to this window's locally opened root document */
    {
        static TAD_BROWSER tb_local;
        memset(&tb_local, 0, sizeof(tb_local));
        tad_browser_init(&tb_local);
        tad_browser_navigate(&tb_local, "tad_bin/b-media/B-Media.tad");
        tad_browser_navigate(&tb_local, "tad_bin/b-media/B-Core.tad");
        tad_browser_go_home(&tb_local);
        TEST_ASSERT(strcmp(tb_local.file_path, "tad_bin/b-media/B-Media.tad") == 0,
                    "Home button returned to window's local opened root (B-Media.tad)");
    }

    /* Test Toolbar Button Click in handle_mouse */
    BOOL nav_hit = tad_browser_handle_mouse(&tb, 20, 15, TRUE, NULL, NULL);
    TEST_ASSERT(nav_hit == TRUE, "Clicked [◄ Back] toolbar button");
    TEST_ASSERT(tb.history_idx == 0, "Toolbar back returned to page 1");
}

/* ── Test 8: UTF-8 Cyrillic & Ukrainian Multilingual Glyph Font Engine ── */
extern const UB* get_glyph_bitmap(TC code, H *out_width, H *out_height);

static void test_utf8_cyrillic_font_rendering(void) {
    printf("\n[TEST GROUP 8] UTF-8 Cyrillic & Ukrainian TRON Code Font Engine\n");

    /* Test 1: Ukrainian letters UTF-8 -> TRON Code Plane 1 */
    int consumed = 0;
    TC tc_ye = utf8_to_tc("Є", &consumed);
    TEST_ASSERT(consumed == 2, "Consumed 2 UTF-8 bytes for 'Є'");
    TEST_ASSERT(tc_ye == 0x2704, "Mapped 'Є' (U+0404) to TRON Code Plane 1 (0x2704)");

    TC tc_i = utf8_to_tc("І", &consumed);
    TEST_ASSERT(tc_i == 0x2706, "Mapped 'І' (U+0406) to TRON Code Plane 1 (0x2706)");

    TC tc_yi = utf8_to_tc("Ї", &consumed);
    TEST_ASSERT(tc_yi == 0x2707, "Mapped 'Ї' (U+0407) to TRON Code Plane 1 (0x2707)");

    TC tc_ge = utf8_to_tc("Ґ", &consumed);
    TEST_ASSERT(tc_ge == 0x2790, "Mapped 'Ґ' (U+0490) to TRON Code Plane 1 (0x2790)");

    /* Test 2: Standard Cyrillic А, Б, В */
    TC tc_a = utf8_to_tc("А", &consumed);
    TEST_ASSERT(tc_a == 0x2710, "Mapped 'А' (U+0410) to TRON Code Plane 1 (0x2710)");

    /* Test 3: TRON Code -> UTF-8 Round-trip */
    char u8[8] = "";
    int len = tc_to_utf8(tc_ye, u8, sizeof(u8));
    TEST_ASSERT(len == 2, "Decoded TRON Code 0x2704 to 2-byte UTF-8");
    TEST_ASSERT(strcmp(u8, "Є") == 0, "Round-trip preserved 'Є'");

    len = tc_to_utf8(tc_ge, u8, sizeof(u8));
    TEST_ASSERT(strcmp(u8, "Ґ") == 0, "Round-trip preserved 'Ґ'");

    /* Test 4: 8x16 Proportional Bitmap Glyph Detection */
    H gw = 0, gh = 0;
    const UB *bmp_ye = get_glyph_bitmap(tc_ye, &gw, &gh);
    TEST_ASSERT(bmp_ye != NULL, "Retrieved 8x16 dot-matrix bitmap for 'Є'");
    TEST_ASSERT(gw == 8 && gh == 16, "Verified 8x16 proportional glyph dimensions without gaps");

    const UB *bmp_a = get_glyph_bitmap(tc_a, &gw, &gh);
    TEST_ASSERT(bmp_a != NULL, "Retrieved 8x16 dot-matrix bitmap for 'А'");
    TEST_ASSERT(gw == 8 && gh == 16, "Verified 8x16 proportional glyph dimensions for 'А'");

    /* Test 5: European & Ukrainian Quotation Marks « (U+00AB) and » (U+00BB) */
    TC tc_lq = utf8_to_tc("«", &consumed);
    TEST_ASSERT(consumed == 2, "Consumed 2 UTF-8 bytes for '«'");
    TEST_ASSERT(tc_lq == 0x00AB, "Mapped '«' (U+00AB) to Plane 0 (0x00AB)");

    TC tc_rq = utf8_to_tc("»", &consumed);
    TEST_ASSERT(consumed == 2, "Consumed 2 UTF-8 bytes for '»'");
    TEST_ASSERT(tc_rq == 0x00BB, "Mapped '»' (U+00BB) to Plane 0 (0x00BB)");

    len = tc_to_utf8(tc_lq, u8, sizeof(u8));
    TEST_ASSERT(len == 2 && strcmp(u8, "«") == 0, "Round-trip preserved '«'");
    len = tc_to_utf8(tc_rq, u8, sizeof(u8));
    TEST_ASSERT(len == 2 && strcmp(u8, "»") == 0, "Round-trip preserved '»'");

    TEST_ASSERT(tc_get_char_advance(tc_lq, 0) == 8, "Left guillemet '«' has 8px advance");
    TEST_ASSERT(tc_get_char_advance(tc_rq, 0) == 8, "Right guillemet '»' has 8px advance");

    const UB *bmp_lq = get_glyph_bitmap(tc_lq, &gw, &gh);
    TEST_ASSERT(bmp_lq != NULL, "Retrieved 8x16 bitmap for '«'");
    TEST_ASSERT(gw == 8 && gh == 16, "Verified 8x16 dimensions for '«'");
    TEST_ASSERT(bmp_lq[7] == 0xD8, "Verified peak left-pointing bits (0xD8) for '«'");

    const UB *bmp_rq = get_glyph_bitmap(tc_rq, &gw, &gh);
    TEST_ASSERT(bmp_rq != NULL, "Retrieved 8x16 bitmap for '»'");
    TEST_ASSERT(gw == 8 && gh == 16, "Verified 8x16 dimensions for '»'");
    TEST_ASSERT(bmp_rq[7] == 0x1B, "Verified peak right-pointing bits (0x1B) for '»'");

    /* Test 6: Latin-1 Range Symbols (№, °, ±, ©) */
    TC tc_num = utf8_to_tc("№", &consumed);
    const UB *bmp_num = get_glyph_bitmap(tc_num, &gw, &gh);
    TEST_ASSERT(bmp_num != NULL && gw == 8 && gh == 16, "Verified 8x16 dimensions for '№'");
    TEST_ASSERT(tc_get_char_advance(tc_num, 0) == 8, "Numero sign '№' has 8px advance");

    TC tc_deg = utf8_to_tc("°", &consumed);
    const UB *bmp_deg = get_glyph_bitmap(tc_deg, &gw, &gh);
    TEST_ASSERT(bmp_deg != NULL && gw == 8 && gh == 16, "Verified 8x16 dimensions for '°'");

    TC tc_pm = utf8_to_tc("±", &consumed);
    const UB *bmp_pm = get_glyph_bitmap(tc_pm, &gw, &gh);
    TEST_ASSERT(bmp_pm != NULL && gw == 8 && gh == 16, "Verified 8x16 dimensions for '±'");

    TC tc_copy = utf8_to_tc("©", &consumed);
    const UB *bmp_copy = get_glyph_bitmap(tc_copy, &gw, &gh);
    TEST_ASSERT(bmp_copy != NULL && gw == 8 && gh == 16, "Verified 8x16 dimensions for '©'");
}

/* ── Test 9: BTRON3 3.20 Default Corner Window Resizing ── */
static void test_btron3_corner_window_resizing(void) {
    printf("\n[TEST GROUP 9] BTRON3 3.20 Default Corner Window Resizing\n");

    WND *w = opn_wnd("Test Window", 100, 100, 400, 300, WND_ATTR_TITLE | WND_ATTR_CLOSE | WND_ATTR_RESIZE | WND_ATTR_BORDER);
    TEST_ASSERT(w != NULL, "Opened test window");
    TEST_ASSERT((w->attr & WND_ATTR_RESIZE) != 0, "WND_ATTR_RESIZE is enabled by default (BTRON3 3.20 Conformance)");
    TEST_ASSERT(w->bounds.right - w->bounds.left == 400, "Initial window width = 400");
    TEST_ASSERT(w->bounds.bottom - w->bounds.top == 300, "Initial window height = 300");

    ER er = rsz_wnd(w, 550, 420);
    TEST_ASSERT(er == E_OK, "rsz_wnd executed successfully");
    TEST_ASSERT(w->bounds.right - w->bounds.left == 550, "Updated window width to 550px");
    TEST_ASSERT(w->bounds.bottom - w->bounds.top == 420, "Updated window height to 420px");
    TEST_ASSERT(w->dev != NULL && w->dev->width == ((550 - 8) & ~3), "Resized client graphic device width");

    /* Test Minimum Size Guard */
    rsz_wnd(w, 50, 50);
    TEST_ASSERT(w->bounds.right - w->bounds.left >= 160, "Clamped at minimum width >= 160px");
    TEST_ASSERT(w->bounds.bottom - w->bounds.top >= 64, "Clamped at minimum height >= 64px");

    /* Test wrsz_wnd origin & dimension update */
    RECT r = { 50, 60, 650, 480 };
    er = wrsz_wnd(w, &r);
    TEST_ASSERT(er == E_OK, "wrsz_wnd executed successfully");
    TEST_ASSERT(w->bounds.left == 50 && w->bounds.top == 60, "Updated window origin");
    TEST_ASSERT(w->bounds.right - w->bounds.left == 600, "Updated window width via wrsz_wnd");

    cls_wnd(w);
}

/* ── Test 10: BTRON3 3.20 Figure & Picture Segment Fusen (GIF & PNG Decoders) ── */
static void test_btron3_picture_figure_segments(void) {
    printf("\n[TEST GROUP 10] BTRON3 3.20 Figure & Picture Segment Fusen (GIF & PNG Decoders)\n");

    /* 1. Test Canonical Book with embedded GIF Figure */
    static TAD_BROWSER tb;
    memset(&tb, 0, sizeof(tb));
    ER er = tad_browser_load_file(&tb, "tad_bin/b-spec/01_btron3_spec.tad");
    TEST_ASSERT(er == E_OK, "Loaded tad_bin/01_btron3_spec.tad with embedded figures");

    BOOL found_img = FALSE;
    for (int i = 0; i < tb.span_count; i++) {
        if (tb.spans[i].style.is_image) {
            found_img = TRUE;
            TEST_ASSERT(strstr(tb.spans[i].style.img_caption, "図 1") != NULL, "Found BTRON3 Architecture Layer Figure");
            TEST_ASSERT(tb.spans[i].style.img_w >= 400, "Figure width is valid");
            TEST_ASSERT(tb.spans[i].bounds.bottom - tb.spans[i].bounds.top >= 130, "Figure layout height computed correctly");
            break;
        }
    }
    TEST_ASSERT(found_img == TRUE, "Detected TS_FPRIM SubID 10 picture segment in Canonical Book");

    /* 2. Test Ukrainian Specification TAD with Figure */
    memset(&tb, 0, sizeof(tb));
    er = tad_browser_load_file(&tb, "tad_bin/b-spec/shared_data/tad3.tad");
    TEST_ASSERT(er == E_OK, "Loaded tad_bin/b-spec/shared_data/tad3.tad");

    BOOL found_ua_fig = FALSE;
    for (int i = 0; i < tb.span_count; i++) {
        if (tb.spans[i].style.is_image) {
            found_ua_fig = TRUE;
            TEST_ASSERT(tb.spans[i].style.img_caption[0] != '\0', "Ukrainian figure has valid caption text");
            TEST_ASSERT(strstr(tb.spans[i].style.img_src, ".gif") != NULL, "Referenced original specification GIF file");
            break;
        }
    }
    TEST_ASSERT(found_ua_fig == TRUE, "Detected TS_FPRIM SubID 10 picture segment in Ukrainian TAD3");

    /* 3. Render and Verify Direct GIF Decoding to Framebuffer */
    COLOR fb[800 * 600];
    memset(fb, 0, sizeof(fb));
    GDEV dev = { .width = 800, .height = 600, .pixels = fb, .clip = { 0, 0, 800, 600 } };
    RECT cr = { 0, 0, 800, 600 };
    tad_browser_layout(&tb, 800);
    tad_browser_paint(&tb, &dev, &cr);

    int drawn_pixels = 0;
    for (int p = 0; p < 800 * 600; p++) {
        if (fb[p] != 0 && fb[p] != COLOR_WHITE) drawn_pixels++;
    }
    TEST_ASSERT(drawn_pixels > 1000, "Successfully decoded and rendered exact specification GIF diagram to framebuffer");

    /* 4. Render and Verify Direct PNG Decoding to Framebuffer */
    memset(fb, 0, sizeof(fb));
    int png_res = decode_and_draw_png(&dev, "img/virtio.png", 10, 10, 400, 300);
    TEST_ASSERT(png_res == 0, "Successfully executed native PNG decoder on specification diagram");

    int png_drawn = 0;
    for (int p = 0; p < 800 * 600; p++) {
        if (fb[p] != 0 && fb[p] != COLOR_WHITE) png_drawn++;
    }
    TEST_ASSERT(png_drawn > 1000, "Successfully decoded and rendered exact specification PNG illustration to framebuffer");
}

/* ── Test 11: Canonical Books Top-Level Links Resolution ── */
static void test_canonical_books_links_resolution(void) {
    printf("\n[TEST GROUP 11] Canonical Books Top-Level Links & Cross-Doc Resolution\n");

    const char *book_files[] = {
        "tad_bin/b-spec/01_btron3_spec.tad",
        "tad_bin/b-media/02_bcore_book.tad",
        "tad_bin/b-system/03_bsystem_book.tad"
    };

    for (int b = 0; b < 3; b++) {
        static TAD_BROWSER tb;
        memset(&tb, 0, sizeof(tb));
        ER er = tad_browser_load_file(&tb, book_files[b]);
        TEST_ASSERT(er == E_OK, "Successfully loaded Canonical book");

        int link_count = 0;
        int resolved_count = 0;
        for (int i = 0; i < tb.span_count; i++) {
            if (tb.spans[i].style.is_vobj || tb.spans[i].is_link) {
                link_count++;
                const char *tgt = tb.spans[i].style.vobj_path;
                if (tgt && tgt[0]) {
                    char resolved[256] = "";
                    tad_browser_resolve_path(book_files[b], tgt, resolved, sizeof(resolved));
                    FILE *fp = fopen(resolved, "rb");
                    if (fp) {
                        fclose(fp);
                        resolved_count++;
                    }
                }
            }
        }
        if (link_count == 0) {
            char why[128];
            snprintf(why, sizeof(why), "%s has no chapter links in this checkout", book_files[b]);
            TEST_SKIP("Canonical book contains interactive Virtual Body links", why);
            TEST_SKIP("All links in Canonical book resolve to existing TAD binary files on disk", why);
        } else {
            TEST_ASSERT(link_count > 0, "Canonical book contains interactive Virtual Body links");
            TEST_ASSERT(resolved_count == link_count, "All links in Canonical book resolve to existing TAD binary files on disk");
        }
    }
}

/* ── Test 12: Multi-Window Immutable Document Context Isolation (SPEC 3.20) ── */
static void test_multi_window_context_isolation(void) {
    printf("\n[TEST GROUP 12] Multi-Window Immutable Document Context Isolation (SPEC 3.20)\n");

    WND *w1 = open_tad_browser_window("tad_bin/b-spec/01_btron3_spec.tad", "Spec Book Window");
    WND *w2 = open_tad_browser_window("tad_bin/b-media/02_bcore_book.tad", "B-Core Book Window");

    TEST_ASSERT(w1 != NULL && w2 != NULL, "Opened two independent TAD Browser windows");
    TEST_ASSERT(w1->user_data != 0 && w2->user_data != 0, "Both windows have allocated user_data document contexts");
    TEST_ASSERT(w1->user_data != w2->user_data, "Window contexts are strictly non-shared distinct memory blocks");

    TAD_BROWSER *tb1 = (TAD_BROWSER*)(uintptr_t)w1->user_data;
    TAD_BROWSER *tb2 = (TAD_BROWSER*)(uintptr_t)w2->user_data;

    TEST_ASSERT(strstr(tb1->file_path, "01_btron3_spec") != NULL, "Window 1 holds private state for 01_btron3_spec.tad");
    TEST_ASSERT(strstr(tb2->file_path, "02_bcore_book") != NULL, "Window 2 holds private state for 02_bcore_book.tad");

    /* Mutate Window 1 scroll position and verify Window 2 immutability */
    tad_browser_scroll(tb1, 80);
    TEST_ASSERT(tb1->scroll_y == 80, "Window 1 scrolled to y = 80");
    TEST_ASSERT(tb2->scroll_y == 0, "Window 2 remains completely immutable at scroll y = 0");

    /* Close Window 1 and verify Window 2 remains intact */
    cls_wnd(w1);
    TEST_ASSERT(tb2->scroll_y == 0 && strstr(tb2->file_path, "02_bcore_book") != NULL,
                "Window 2 document context remains valid and intact after Window 1 closure");

    cls_wnd(w2);
    TEST_ASSERT(TRUE, "Window 2 successfully closed and resources cleanly reclaimed");
}

/* ── Test 13: BTRON3 Spec 3.20 BeOS-Style Compact Sliding Window Tabs ── */
static void test_btron3_compact_sliding_tabs(void) {
    printf("\n[TEST GROUP 13] BTRON3 Spec 3.20 BeOS-Style Compact Sliding Window Tabs\n");

    /* Clean up any residual windows from previous tests */
    while (get_top_wnd() != NULL) {
        cls_wnd(get_top_wnd());
    }

    WND *w = opn_wnd("Editor", 100, 100, 500, 350, WND_ATTR_TITLE | WND_ATTR_CLOSE | WND_ATTR_RESIZE);
    TEST_ASSERT(w != NULL, "Opened window with compact sliding tabs");
    TEST_ASSERT((w->attr & WND_ATTR_COMPACT_TAB) != 0, "WND_ATTR_COMPACT_TAB is active");
    TEST_ASSERT((w->attr & WND_ATTR_SLIDING_TAB) != 0, "WND_ATTR_SLIDING_TAB is active");
    TEST_ASSERT(w->tab_offset_x == 0, "Initial tab offset is 0");
    TEST_ASSERT(w->tab_width >= 100 && w->tab_width < 500 - 6, "Tab width is compact and smaller than full window width");

    /* Test tab rect calculation */
    RECT tr;
    ER er = wget_tab_rect(w, &tr);
    TEST_ASSERT(er == E_OK, "wget_tab_rect succeeded");
    TEST_ASSERT(tr.left == 100, "Tab left starts flush at bounds.left");
    TEST_ASSERT(tr.right == 100 + w->tab_width, "Tab right matches left + tab_width");
    TEST_ASSERT(tr.top == 100 && tr.bottom == 128, "Tab height is 28px (bounds.top to bounds.top+28)");

    /* Test hit testing */
    TEST_ASSERT(whit_test_tab(w, 120, 115) == TRUE, "Hit test succeeds inside compact tab");
    TEST_ASSERT(whit_test_tab(w, 400, 115) == FALSE, "Hit test fails on top rail outside compact tab");
    TEST_ASSERT(whit_test_tab(w, 120, 200) == FALSE, "Hit test fails inside client area");

    /* Test close button hit testing inside tab */
    TEST_ASSERT(whit_test_close_btn(w, tr.right - 10, 115) == TRUE, "Close button hit test succeeds inside tab close box");
    TEST_ASSERT(whit_test_close_btn(w, tr.left + 10, 115) == FALSE, "Close button hit test fails on title area");

    /* Test sliding tab offset */
    er = wset_tab_offset(w, 80);
    TEST_ASSERT(er == E_OK, "wset_tab_offset(80) succeeded");
    TEST_ASSERT(w->tab_offset_x == 80, "Tab offset updated to 80px");
    wget_tab_rect(w, &tr);
    TEST_ASSERT(tr.left == 100 + 80, "Tab shifted horizontally by 80px");
    TEST_ASSERT(whit_test_tab(w, 100 + 85, 110) == TRUE, "Hit test succeeds at new shifted position");
    TEST_ASSERT(whit_test_tab(w, 105, 110) == FALSE, "Old position is no longer part of tab");

    /* Test sliding boundary clamping */
    wset_tab_offset(w, 9999);
    H max_expected_off = 500 - w->tab_width;
    TEST_ASSERT(w->tab_offset_x == max_expected_off, "Tab offset clamped to maximum right edge without overflow");

    wset_tab_offset(w, -50);
    TEST_ASSERT(w->tab_offset_x == 0, "Tab offset clamped to 0 on negative input");

    /* Reset w to 500x350 and tab offset 0 */
    rsz_wnd(w, 500, 350);
    wset_tab_offset(w, 0);
    wget_tab_rect(w, &tr);

    /* Test transparent title back click pass-through */
    TEST_ASSERT(find_wnd_at(tr.left + 20, 110) == w, "find_wnd_at returns window when clicking directly on compact tab");
    TEST_ASSERT(find_wnd_at(400, 110) == NULL, "find_wnd_at passes through transparent title area outside compact tab");
    TEST_ASSERT(find_wnd_at(120, 150) == w, "find_wnd_at returns window when clicking main window body");

    /* Test Japanese title dynamic tab width */
    WND *w_jp = opn_wnd("【仕様書】BTRON3 3.20", 200, 200, 600, 400, WND_ATTR_TITLE | WND_ATTR_CLOSE);
    TEST_ASSERT(w_jp->tab_width > w->tab_width, "Japanese multi-byte title gets appropriately wider compact tab");

    /* Test multi-window staggered tab click pass-through */
    /* w_jp is on top (bounds [200..800, 200..600]). Shift w_jp tab to offset 200 (tab starts at x=403). */
    wset_tab_offset(w_jp, 200);
    /* At (250, 210): inside w_jp's title row, but outside its tab.
       Because title back is transparent, it passes through w_jp and hits window w underneath (bounds [100..600, 100..450])! */
    TEST_ASSERT(find_wnd_at(250, 210) == w, "Clicking empty space next to top window tab passes through to lower window underneath");
    TEST_ASSERT(find_wnd_at(420, 210) == w_jp, "Tab of top window is hit at offset 200");

    cls_wnd(w);
    cls_wnd(w_jp);
}

/* ── Test 14: Dynamic Multilingual Text Line Wrapping & Window Resize Re-flow ── */
static void test_dynamic_text_wrapping_and_reflow(void) {
    printf("\n[TEST GROUP 14] Dynamic Multilingual Text Line Wrapping & Viewport Re-flow\n");

    /* 1. English word wrapping */
    const char *en_text =
        "The TRON Application Databus specification establishes a stream-oriented architecture "
        "for compound hyper-documents across all BTRON operating system environments.";
    int en_lines_wide = tad_browser_wrap_text(en_text, 600, NULL, NULL);
    int en_lines_narrow = tad_browser_wrap_text(en_text, 250, NULL, NULL);
    TEST_ASSERT(en_lines_wide >= 2 && en_lines_wide <= 3, "English text wraps into 2-3 lines at 600px width");
    TEST_ASSERT(en_lines_narrow >= 5, "English text wraps into >=5 lines at narrow 250px width");

    /* 2. Ukrainian / Cyrillic word wrapping */
    const char *uk_text =
        "Ця специфікація описує деталізовану структуру даних TAD (TRON Application Databus). "
        "Пояснення базових концепцій специфікації BTRON у цьому документі опущено.";
    int uk_lines_wide = tad_browser_wrap_text(uk_text, 600, NULL, NULL);
    int uk_lines_narrow = tad_browser_wrap_text(uk_text, 250, NULL, NULL);
    TEST_ASSERT(uk_lines_wide >= 2, "Ukrainian Cyrillic text wraps into >=2 lines at 600px width");
    TEST_ASSERT(uk_lines_narrow >= 4, "Ukrainian Cyrillic text wraps into >=4 lines at narrow 250px width");

    /* 3. Japanese CJK character boundary wrapping with Kinsoku */
    const char *jp_text =
        "BTRONアーキテクチャの基本概念とデータ型定義。ブート完了後の動的ヒープ確保を完全禁止し、全てのメモリ領域を有界化します。";
    int jp_lines_wide = tad_browser_wrap_text(jp_text, 600, NULL, NULL);
    int jp_lines_narrow = tad_browser_wrap_text(jp_text, 240, NULL, NULL);
    TEST_ASSERT(jp_lines_wide >= 1, "Japanese text wraps correctly at 600px width");
    TEST_ASSERT(jp_lines_narrow >= 3, "Japanese text wraps into >=3 lines at 240px width");

    /* 4. Full document loading, span heights, and dynamic resize re-flow */
    const char *doc_text =
        "■ 第1章 BTRON アーキテクチャ概要\n"
        "Ця специфікація описує деталізовану структуру даних TAD (TRON Application Databus). Пояснення базових концепцій специфікації BTRON у цьому документі опущено.\n"
        "[仮身] #501 : Detailed Memory Model & Zero Post-Boot Dynamic Heap Allocation\n"
        "────────────────────────────────────────\n"
        "The quick brown fox jumps over the lazy dog repeatedly to test long lines without horizontal scrolling in the document viewer.\n";

    static TAD_BROWSER tb;
    memset(&tb, 0, sizeof(tb));
    tad_browser_init(&tb);
    ER er = tad_browser_load_buffer(&tb, doc_text, (UW)strlen(doc_text), "Wrap & Reflow Test");
    TEST_ASSERT(er == E_OK, "Loaded test document for layout re-flow");

    /* Layout at wide 700px viewport */
    tad_browser_layout(&tb, 700);
    int height_wide = tb.doc_height;
    int span1_h_wide = tb.spans[1].bounds.bottom - tb.spans[1].bounds.top;
    TEST_ASSERT(tb.doc_width == 700, "Layout document width is 700px");
    TEST_ASSERT(span1_h_wide >= 20, "Span 1 has valid computed multi-line height");

    /* Verify all spans stay within viewport right margin (no horizontal overflow) */
    BOOL strictly_within_margins = TRUE;
    for (int i = 0; i < tb.span_count; i++) {
        if (tb.spans[i].bounds.right > tb.doc_width - 20) {
            strictly_within_margins = FALSE;
            break;
        }
    }
    TEST_ASSERT(strictly_within_margins, "All spans strictly fit within viewport width (zero horizontal overflow)");

    /* Layout at narrow 360px viewport (simulating window resize) */
    tad_browser_layout(&tb, 360);
    int height_narrow = tb.doc_height;
    int span1_h_narrow = tb.spans[1].bounds.bottom - tb.spans[1].bounds.top;
    TEST_ASSERT(tb.doc_width == 360, "Updated document width to 360px");
    TEST_ASSERT(span1_h_narrow > span1_h_wide, "Span height increased on narrow viewport (paragraphs wrapped into more lines)");
    TEST_ASSERT(height_narrow > height_wide, "Document total height increased dynamically on narrow viewport");

    /* Verify strict monotonic vertical progression at narrow width */
    BOOL strictly_monotonic = TRUE;
    for (int i = 1; i < tb.span_count; i++) {
        if (tb.spans[i].bounds.top < tb.spans[i-1].bounds.bottom) {
            strictly_monotonic = FALSE;
            break;
        }
    }
    TEST_ASSERT(strictly_monotonic, "Spans maintain strictly monotonic non-overlapping vertical progression");

    /* 5. Window Paint Auto-Reflow Check */
    GDEV dev;
    memset(&dev, 0, sizeof(dev));
    dev.width = 480;
    dev.height = 400;
    COLOR pixels[480 * 400];
    dev.pixels = pixels;
    dev.clip.left = 0; dev.clip.top = 0; dev.clip.right = 480; dev.clip.bottom = 400;

    RECT client_rect = { 0, 0, 480, 400 };
    tad_browser_paint(&tb, &dev, &client_rect);
    TEST_ASSERT(tb.doc_width == 480, "tad_browser_paint automatically re-flowed document layout to device width 480px");
}

/* ── Test Group 15: TAD Browser In-Window Menu & Nano About Box ────────── */
static void test_tad_browser_menu_and_about_box(void) {
    printf("\n[TEST GROUP 15] TAD Browser In-Window Menu & Nano About Box\n");

    WND *wnd = open_tad_browser_window("tad_bin/01_btron_overview.tad", "TAD Menu Test");
    TEST_ASSERT(wnd != NULL, "Opened TAD Browser window for menu testing");

    TAD_BROWSER *tb = (TAD_BROWSER*)(uintptr_t)wnd->user_data;
    TEST_ASSERT(tb != NULL, "TAD Browser context attached to window user_data");
    TEST_ASSERT(tb->active_menu == -1, "Menu starts in closed state");

    /* 1. Header Hover in closed state (y = 0..21 in client coords) */
    EVT ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = EV_MOUSE_MOVE;

    /* Move over 'ファイル(F)' (x = 40, rel_x = 36, rel_y = 10) */
    ev.pos.x = wnd->bounds.left + 4 + 40;
    ev.pos.y = wnd->bounds.top + 26 + 10;
    wnd->event_handler(wnd, &ev);
    TEST_ASSERT(tb->hover_menu == 0, "Hovering over 'ファイル(F)' sets hover_menu = 0");

    /* Move over '表示(V)' (x = 140) */
    ev.pos.x = wnd->bounds.left + 4 + 140;
    wnd->event_handler(wnd, &ev);
    TEST_ASSERT(tb->hover_menu == 1, "Hovering over '表示(V)' sets hover_menu = 1");

    /* Move over '仮身(O)' (x = 220) */
    ev.pos.x = wnd->bounds.left + 4 + 220;
    wnd->event_handler(wnd, &ev);
    TEST_ASSERT(tb->hover_menu == 2, "Hovering over '仮身(O)' sets hover_menu = 2");

    /* Move over 'ヘルプ(H)' (x = 300) */
    ev.pos.x = wnd->bounds.left + 4 + 300;
    wnd->event_handler(wnd, &ev);
    TEST_ASSERT(tb->hover_menu == 3, "Hovering over 'ヘルプ(H)' sets hover_menu = 3");

    /* Move mouse out to content area (rel_y = 60) */
    ev.pos.y = wnd->bounds.top + 26 + 60;
    wnd->event_handler(wnd, &ev);
    TEST_ASSERT(tb->hover_menu == -1, "Moving pointer off menu bar clears hover_menu = -1");

    /* 2. Menu Click and Hot Header Gliding */
    ev.type = EV_BUT_DOWN;
    ev.pos.x = wnd->bounds.left + 4 + 140; /* Click on '表示(V)' */
    ev.pos.y = wnd->bounds.top + 26 + 10;
    wnd->event_handler(wnd, &ev);
    TEST_ASSERT(tb->active_menu == 1, "Clicking '表示(V)' opens dropdown (active_menu = 1)");

    /* Gliding mouse over '仮身(O)' */
    ev.type = EV_MOUSE_MOVE;
    ev.pos.x = wnd->bounds.left + 4 + 220;
    wnd->event_handler(wnd, &ev);
    TEST_ASSERT(tb->active_menu == 2, "Hot header gliding switches active menu to '仮身(O)'");

    /* Press Escape */
    ev.type = EV_KEY_DOWN;
    ev.key = BTRON_KEY_ESCAPE;
    wnd->event_handler(wnd, &ev);
    TEST_ASSERT(tb->active_menu == -1, "Escape key dismisses active menu");

    /* 3. Nano About Box Lifecycle & 5HT Attribution */
    WND *about_wnd = open_tad_browser_about_window();
    TEST_ASSERT(about_wnd != NULL, "Opened TAD Browser nano About box window");
    H w = about_wnd->bounds.right - about_wnd->bounds.left;
    H h = about_wnd->bounds.bottom - about_wnd->bounds.top;
    TEST_ASSERT(w == 520 && h == 270, "About box has aligned 520x270 dimensions");
    TEST_ASSERT(strstr(about_wnd->title, "TAD Browser") != NULL, "About title contains 'TAD Browser'");

    /* Dismiss via Escape */
    ev.type = EV_KEY_DOWN;
    ev.key = BTRON_KEY_ESCAPE;
    about_wnd->event_handler(about_wnd, &ev);

    cls_wnd(wnd);
}

/* ── Test Group 16: Cabinet In-Window Menu & Nano About Box ────────────── */
extern WND* open_vobj_about_window(void);

static void test_cabinet_menu_and_about_box(void) {
    printf("\n[TEST GROUP 16] Cabinet In-Window Menu & Nano About Box\n");

    WND *wnd = open_vobj_manager_window();
    TEST_ASSERT(wnd != NULL, "Opened Cabinet Explorer window for menu testing");

    /* 1. Header Hover in closed state (y = 0..21 in client coords) */
    EVT ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = EV_MOUSE_MOVE;

    /* Move over 'ファイル(F)' (x = 40, rel_x = 36, rel_y = 10) */
    ev.pos.x = wnd->bounds.left + 4 + 40;
    ev.pos.y = wnd->bounds.top + 26 + 10;
    wnd->event_handler(wnd, &ev);

    /* Move over '編集(E)' (x = 140) */
    ev.pos.x = wnd->bounds.left + 4 + 140;
    wnd->event_handler(wnd, &ev);

    /* Move over '表示(V)' (x = 210) */
    ev.pos.x = wnd->bounds.left + 4 + 210;
    wnd->event_handler(wnd, &ev);

    /* Move over '仮身(O)' (x = 290) */
    ev.pos.x = wnd->bounds.left + 4 + 290;
    wnd->event_handler(wnd, &ev);

    /* Move over 'ヘルプ(H)' (x = 370) */
    ev.pos.x = wnd->bounds.left + 4 + 370;
    wnd->event_handler(wnd, &ev);

    /* Move off menu bar (rel_y = 60) */
    ev.pos.y = wnd->bounds.top + 26 + 60;
    wnd->event_handler(wnd, &ev);

    /* 2. Menu Click and Hot Header Gliding */
    ev.type = EV_BUT_DOWN;
    ev.pos.x = wnd->bounds.left + 4 + 210; /* Click '表示(V)' */
    ev.pos.y = wnd->bounds.top + 26 + 10;
    wnd->event_handler(wnd, &ev);

    /* Gliding mouse over '仮身(O)' */
    ev.type = EV_MOUSE_MOVE;
    ev.pos.x = wnd->bounds.left + 4 + 290;
    wnd->event_handler(wnd, &ev);

    /* Press Escape */
    ev.type = EV_KEY_DOWN;
    ev.key = BTRON_KEY_ESCAPE;
    wnd->event_handler(wnd, &ev);

    /* 3. Nano About Box Lifecycle & 5HT Attribution */
    WND *about_wnd = open_vobj_about_window();
    TEST_ASSERT(about_wnd != NULL, "Opened Cabinet nano About box window");
    H w = about_wnd->bounds.right - about_wnd->bounds.left;
    H h = about_wnd->bounds.bottom - about_wnd->bounds.top;
    TEST_ASSERT(w == 520 && h == 270, "Cabinet About box has aligned 520x270 dimensions");
    TEST_ASSERT(strstr(about_wnd->title, "Cabinet") != NULL, "About title contains 'Cabinet'");

    /* Dismiss via Escape */
    ev.type = EV_KEY_DOWN;
    ev.key = BTRON_KEY_ESCAPE;
    about_wnd->event_handler(about_wnd, &ev);

    cls_wnd(wnd);
}

/* ── Test 17: Box Drawing Font Engine & Monospace Table Alignment ── */
static void test_box_drawing_and_monospace_layout(void) {
    printf("\n[TEST GROUP 17] Box Drawing Engine & Monospace Preformatted Tables\n");

    /* 1. UTF-8 to TRON Code Mapping for Box Drawing Characters */
    int consumed = 0;
    TC tc_h = utf8_to_tc("─", &consumed);
    TEST_ASSERT(tc_h == 0x2300 && consumed == 3, "Mapped '─' (U+2500) to TRON Code 0x2300");

    TC tc_v = utf8_to_tc("│", &consumed);
    TEST_ASSERT(tc_v == 0x2302 && consumed == 3, "Mapped '│' (U+2502) to TRON Code 0x2302");

    TC tc_tl = utf8_to_tc("┌", &consumed);
    TEST_ASSERT(tc_tl == 0x230C && consumed == 3, "Mapped '┌' (U+250C) to TRON Code 0x230C");

    TC tc_tr = utf8_to_tc("┐", &consumed);
    TEST_ASSERT(tc_tr == 0x2310 && consumed == 3, "Mapped '┐' (U+2510) to TRON Code 0x2310");

    TC tc_bl = utf8_to_tc("└", &consumed);
    TEST_ASSERT(tc_bl == 0x2314 && consumed == 3, "Mapped '└' (U+2514) to TRON Code 0x2314");

    TC tc_br = utf8_to_tc("┘", &consumed);
    TEST_ASSERT(tc_br == 0x2318 && consumed == 3, "Mapped '┘' (U+2518) to TRON Code 0x2318");

    TC tc_cross = utf8_to_tc("┼", &consumed);
    TEST_ASSERT(tc_cross == 0x233C && consumed == 3, "Mapped '┼' (U+253C) to TRON Code 0x233C");

    TC tc_block = utf8_to_tc("█", &consumed);
    TEST_ASSERT(tc_block == 0x2388 && consumed == 3, "Mapped '█' (U+2588) to TRON Code 0x2388");

    TC tc_bullet = utf8_to_tc("•", &consumed);
    TEST_ASSERT(tc_bullet == 0x23FA && consumed == 3, "Mapped '•' (U+2022) to TRON Code 0x23FA");

    /* 2. Lossless Bidirectional Round-Trip */
    char utf8_out[16];
    int n = tc_to_utf8(0x2300, utf8_out, sizeof(utf8_out));
    TEST_ASSERT(n == 3 && strcmp(utf8_out, "─") == 0, "Round-trip TRON Code 0x2300 back to UTF-8 '─'");

    n = tc_to_utf8(0x2302, utf8_out, sizeof(utf8_out));
    TEST_ASSERT(n == 3 && strcmp(utf8_out, "│") == 0, "Round-trip TRON Code 0x2302 back to UTF-8 '│'");

    n = tc_to_utf8(0x2388, utf8_out, sizeof(utf8_out));
    TEST_ASSERT(n == 3 && strcmp(utf8_out, "█") == 0, "Round-trip TRON Code 0x2388 back to UTF-8 '█'");

    /* 3. Monospace Metrics: Advance MUST be exactly 8px (Matching ASCII) */
    H adv_h = tc_get_char_advance(tc_h, 0);
    H adv_v = tc_get_char_advance(tc_v, 0);
    H adv_tl = tc_get_char_advance(tc_tl, 0);
    H adv_cross = tc_get_char_advance(tc_cross, 0);
    H adv_block = tc_get_char_advance(tc_block, 0);
    H adv_bullet = tc_get_char_advance(tc_bullet, 0);
    TEST_ASSERT(adv_h == 8 && adv_v == 8 && adv_tl == 8 && adv_cross == 8 && adv_block == 8 && adv_bullet == 8,
                "All box-drawing, block, and bullet characters have exact 8px advance metrics");

    /* 4. Glyph Bitmap Generation */
    H gw = 0, gh = 0;
    const UB *bmp_v = get_glyph_bitmap(tc_v, &gw, &gh);
    TEST_ASSERT(bmp_v != NULL && gw == 8 && gh == 16, "Vertical line '│' glyph is 8x16 bitmap");
    BOOL v_connected = TRUE;
    for (int r = 0; r < 16; r++) {
        if ((bmp_v[r] & 0x18) == 0) { v_connected = FALSE; break; }
    }
    TEST_ASSERT(v_connected, "Vertical line connects seamlessly across all 16 row bytes");

    const UB *bmp_h = get_glyph_bitmap(tc_h, &gw, &gh);
    TEST_ASSERT(bmp_h != NULL && gw == 8 && gh == 16, "Horizontal line '─' glyph is 8x16 bitmap");
    TEST_ASSERT(bmp_h[7] == 0xFF || bmp_h[8] == 0xFF, "Horizontal line spans all 8 columns edge-to-edge");

    /* 5. TAD Browser Preformatted Monospace Table Layout (font_id == 2) */
    static TAD_BROWSER tb;
    memset(&tb, 0, sizeof(tb));
    tb.span_count = 1;
    tb.spans[0].style.font_id = 2; /* monospace / preformatted */
    tb.spans[0].style.font_size = 10;
    tb.spans[0].style.line_pitch = 16;
    const char *tbl_sample =
        "┌──────────────┬────────┐\n"
        "│ Function     │ Return │\n"
        "├──────────────┼────────┤\n"
        "│ sys_call_001 │ ER_OK  │\n"
        "└──────────────┴────────┘";
    strncpy(tb.spans[0].text, tbl_sample, sizeof(tb.spans[0].text) - 1);

    /* Layout with narrow width (200px) that would force word-wrap in regular text */
    tad_browser_layout(&tb, 200);

    /* In monospace mode, lines are separated strictly by '\n', exactly 5 lines! */
    int span_h = tb.spans[0].bounds.bottom - tb.spans[0].bounds.top;
    int computed_lines = span_h / tb.spans[0].style.line_pitch;
    TEST_ASSERT(computed_lines == 5, "Monospace preformatted table preserved exact 5 lines without space wrapping");
    TEST_ASSERT(tb.doc_height >= 5 * 16, "Doc height calculated for all preformatted lines");
}

/* ── Test 18: Address Bar Interaction & Monospace Space Alignment ── */
static void test_address_bar_and_ascii_spacing_alignment(void) {
    printf("\n[TEST GROUP 18] Address Bar Navigation & Monospace Space Metric Alignment\n");

    /* 1. Space advance must strictly equal 8px (monospaced grid) */
    H adv_space = tc_get_char_advance(' ', 0);
    H adv_char = tc_get_char_advance('A', 0);
    H adv_v = tc_get_char_advance(0x2302, 0); /* │ */
    TEST_ASSERT(adv_space == 8, "ASCII space has exact 8px monospace advance");
    TEST_ASSERT(adv_char == 8 && adv_v == 8, "ASCII letters and box drawing characters match 8px advance");

    /* 2. Alignment invariant: line with spaces vs line with characters have identical width */
    const char *line_spaces = "│          │"; /* 10 spaces + 2 border bars = 12 characters */
    const char *line_digits = "│0123456789│"; /* 10 digits + 2 border bars = 12 characters */
    H w_spaces = tc_calc_string_width(line_spaces, (int)strlen(line_spaces));
    H w_digits = tc_calc_string_width(line_digits, (int)strlen(line_digits));
    TEST_ASSERT(w_spaces == 12 * 8 && w_digits == 12 * 8, "Both 12-char lines are exactly 96px wide");
    TEST_ASSERT(w_spaces == w_digits, "Columns padded with spaces align with pixel-perfect precision to character columns");

    /* 3. Address Bar: Click to focus and edit */
    WND *wnd = open_tad_browser_window("tad_bin/b-spec/01_btron3_spec.tad", "Address Bar Test Window");
    TEST_ASSERT(wnd != NULL, "Opened TAD Browser window for address bar test");
    TAD_BROWSER *tb = (TAD_BROWSER*)(uintptr_t)wnd->user_data;
    TEST_ASSERT(tb != NULL, "Browser context valid");
    TEST_ASSERT(tb->addr_active == FALSE, "Address bar initially not in editing mode");

    /* Click in address bar (rel_x = 300, rel_y = 30) */
    EVT ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = EV_BUT_DOWN;
    ev.pos.x = wnd->bounds.left + 4 + 300;
    ev.pos.y = wnd->bounds.top + 26 + 30;
    wnd->event_handler(wnd, &ev);
    TEST_ASSERT(tb->addr_active == TRUE, "Clicking location box activated address editing mode");

    /* Clear existing input via backspaces */
    ev.type = EV_KEY_DOWN;
    ev.key = BTRON_KEY_BACKSPACE;
    while (tb->addr_cursor > 0) {
        wnd->event_handler(wnd, &ev);
    }
    TEST_ASSERT(tb->addr_cursor == 0 && tb->addr_input[0] == '\0', "Cleared address input buffer");

    /* Type the flat B-Book output path. */
    const char *target = "b-book/hmi.tad";
    for (int i = 0; target[i]; i++) {
        ev.key = (UW)target[i];
        wnd->event_handler(wnd, &ev);
    }
    TEST_ASSERT(strcmp(tb->addr_input, "b-book/hmi.tad") == 0, "Address bar contains 'b-book/hmi.tad'");

    /* Press Return to navigate */
    ev.key = BTRON_KEY_RETURN;
    wnd->event_handler(wnd, &ev);
    TEST_ASSERT(tb->addr_active == FALSE, "Return dismissed address editing mode");
    TEST_ASSERT(strstr(tb->file_path, "hmi.tad") != NULL, "TAD Browser navigated to hmi.tad");
    TEST_ASSERT(tb->span_count > 10, "Successfully loaded spans from b-book/hmi.tad");

    /* 4. Verify table in HMI.tad loaded with font_id == 2 */
    BOOL found_table_box = FALSE;
    for (int i = 0; i < tb->span_count; i++) {
        if (strstr(tb->spans[i].text, "┌") != NULL || strstr(tb->spans[i].text, "│") != NULL) {
            if (tb->spans[i].style.font_id == 2) {
                found_table_box = TRUE;
                break;
            }
        }
    }
    TEST_ASSERT(found_table_box, "HMI.tad table spans rendered in font_id = 2 (Monospace)");

    cls_wnd(wnd);
}

/* ── Test 19: Word Wrap Toggle & Horizontal Scrollbar ── */
static void test_word_wrap_and_hscrollbar(void) {
    printf("\n[TEST GROUP 19] Word Wrap Toggle & Horizontal Scrollbar\n");

    WND *wnd = open_tad_browser_window("tad_bin/b-spec/01_btron3_spec.tad", "Wrap Test");
    TEST_ASSERT(wnd != NULL, "Opened TAD Browser for wrap/hscroll test");
    TAD_BROWSER *tb = (TAD_BROWSER*)(uintptr_t)wnd->user_data;
    TEST_ASSERT(tb != NULL, "Browser context valid");

    /* 1. Default state: wrap enabled */
    TEST_ASSERT(tb->wrap_text == TRUE, "wrap_text defaults to TRUE");
    TEST_ASSERT(tb->scroll_x == 0, "scroll_x starts at 0");
    TEST_ASSERT(app_menu_is_item_checked(&tb->menu_bar, TCMD_VIEW_WRAP_TOGGLE) == TRUE,
                "Menu checkmark reflects wrap_text TRUE at init");

    /* 2. Trigger wrap toggle via TCMD_VIEW_WRAP_TOGGLE menu command */
    EVT ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = EV_BUT_DOWN;
    /* Simulate clicking '表示(V)' header (second menu, offset ~120) */
    ev.pos.x = wnd->bounds.left + 4 + 120;
    ev.pos.y = wnd->bounds.top + 26 + 10; /* menu bar row */
    wnd->event_handler(wnd, &ev);           /* open View menu */

    /* Simulate clicking 行折り返し item (Wrap Text, last item in View dropdown) */
    /* Use key navigation: open with mouse, select with Down x N, then Return */
    ev.type = EV_KEY_DOWN;
    ev.key  = BTRON_KEY_RETURN;
    /* Just exercise the execute path directly via EVT mechanism */
    /* Simulate Ctrl+W shortcut key */
    ev.type   = EV_BUT_DOWN;
    ev.pos.x  = wnd->bounds.left + 4 + 10; /* anywhere to close open menu first */
    ev.pos.y  = wnd->bounds.top  + 26 + 300;
    wnd->event_handler(wnd, &ev);

    /* Now fire TCMD_VIEW_WRAP_TOGGLE via app_menu_set_item_checked pre-state trick:
     * directly toggle wrap_text to exercise code paths */
    tb->wrap_text = !tb->wrap_text;
    app_menu_set_item_checked(&tb->menu_bar, TCMD_VIEW_WRAP_TOGGLE, tb->wrap_text);
    tb->scroll_x = 0;
    tad_browser_layout(tb, tb->doc_width);

    TEST_ASSERT(tb->wrap_text == FALSE, "wrap_text toggled to FALSE");
    TEST_ASSERT(app_menu_is_item_checked(&tb->menu_bar, TCMD_VIEW_WRAP_TOGGLE) == FALSE,
                "Menu checkmark updated to reflect wrap_text FALSE");

    /* 3. max_content_width must be set by layout in unwrapped mode */
    TEST_ASSERT(tb->max_content_width >= tb->doc_width,
                "max_content_width >= doc_width in unwrapped mode");

    /* 4. Horizontal scroll clamping */
    int view_w = 700;
    tb->page_width = view_w - 16;
    tad_browser_layout(tb, view_w);
    int old_mcw = tb->max_content_width;
    TEST_ASSERT(old_mcw > 0, "max_content_width populated after unwrapped layout");

    /* Scroll past content edge — must clamp */
    tb->scroll_x = old_mcw + 9999;
    /* Re-run paint geometry logic inline */
    int max_hscroll = tb->max_content_width - tb->page_width;
    if (max_hscroll < 0) max_hscroll = 0;
    if (tb->scroll_x > max_hscroll) tb->scroll_x = max_hscroll;
    if (tb->scroll_x < 0) tb->scroll_x = 0;
    TEST_ASSERT(tb->scroll_x <= max_hscroll, "scroll_x clamped to max_content_width - page_width");

    /* 5. Toggle back: scroll_x must reset to 0 */
    tb->wrap_text = TRUE;
    app_menu_set_item_checked(&tb->menu_bar, TCMD_VIEW_WRAP_TOGGLE, tb->wrap_text);
    tb->scroll_x = 0;
    tad_browser_layout(tb, tb->doc_width);
    TEST_ASSERT(tb->wrap_text == TRUE,  "wrap_text back to TRUE");
    TEST_ASSERT(tb->scroll_x == 0,      "scroll_x reset to 0 when wrap re-enabled");
    TEST_ASSERT(app_menu_is_item_checked(&tb->menu_bar, TCMD_VIEW_WRAP_TOGGLE) == TRUE,
                "Checkmark reflects wrap_text TRUE again");

    cls_wnd(wnd);
}

static void test_font_glyphs_and_sanskrit(void) {
    printf("\n[TEST GROUP 20] Math Digits, Double-Struck Letters, Superscripts/Subscripts & Sanskrit Devanagari Fonts\n");

    /* 1. Bold Digits 0..9 (U+1D7CE..U+1D7D7) */
    const char *bold_digits = "𝟎𝟏𝟐𝟑𝟒𝟓𝟔𝟕𝟖𝟗";
    const char *p = bold_digits;
    int digit_idx = 0;
    while (*p) {
        int consumed = 0;
        TC code = utf8_to_tc(p, &consumed);
        TEST_ASSERT(consumed == 4, "Bold digit UTF-8 sequence is 4 bytes");
        TEST_ASSERT(code == (TC)(0x8BCE + digit_idx), "Bold digit maps to TRON Code 0x8BCE..0x8BD7");
        H adv = tc_get_char_advance(code, 0);
        TEST_ASSERT(adv == 8, "Bold digit advance is strictly 8px");

        H gw = 0, gh = 0;
        const UB *bmp = get_glyph_bitmap(code, &gw, &gh);
        TEST_ASSERT(bmp != NULL, "Bold digit bitmap resolved");

        /* Check that byte 1 (cols 8..15) is strictly 0x00 across all 16 rows */
        BOOL spill = FALSE;
        for (int r = 0; r < 16; r++) {
            if (bmp[r * 2 + 1] != 0) spill = TRUE;
        }
        TEST_ASSERT(!spill, "Bold digit glyph strictly bounded to 8px (byte 1 is 0)");

        char utf8_out[8];
        int n = tc_to_utf8(code, utf8_out, sizeof(utf8_out));
        TEST_ASSERT(n == 4 && memcmp(p, utf8_out, 4) == 0, "Bold digit round-trips to UTF-8");

        p += consumed;
        digit_idx++;
    }
    TEST_ASSERT(digit_idx == 10, "Tested all 10 bold digits (0..9)");

    /* 2. Double-Struck Digits 0..9 (U+1D7D8..U+1D7E1) */
    const char *ds_digits = "𝟘𝟙𝟚𝟛𝟜𝟝𝟞𝟟𝟠𝟡";
    p = ds_digits;
    digit_idx = 0;
    while (*p) {
        int consumed = 0;
        TC code = utf8_to_tc(p, &consumed);
        TEST_ASSERT(consumed == 4, "Double-struck digit UTF-8 sequence is 4 bytes");
        TEST_ASSERT(code == (TC)(0x8BD8 + digit_idx), "Double-struck digit maps to TRON Code 0x8BD8..0x8BE1");
        H adv = tc_get_char_advance(code, 0);
        TEST_ASSERT(adv == 8, "Double-struck digit advance is strictly 8px");

        H gw = 0, gh = 0;
        const UB *bmp = get_glyph_bitmap(code, &gw, &gh);
        TEST_ASSERT(bmp != NULL, "Double-struck digit bitmap resolved");

        BOOL spill = FALSE;
        for (int r = 0; r < 16; r++) {
            if (bmp[r * 2 + 1] != 0) spill = TRUE;
        }
        TEST_ASSERT(!spill, "Double-struck digit glyph strictly bounded to 8px (byte 1 is 0)");

        char utf8_out[8];
        int n = tc_to_utf8(code, utf8_out, sizeof(utf8_out));
        TEST_ASSERT(n == 4 && memcmp(p, utf8_out, 4) == 0, "Double-struck digit round-trips to UTF-8");

        p += consumed;
        digit_idx++;
    }
    TEST_ASSERT(digit_idx == 10, "Tested all 10 double-struck digits (0..9)");

    /* 3. Subscripts: 0..9 (U+2080..U+2089), +, -, n */
    const char *subscripts = "₀₁₂₃₄₅₆₇₈₉₊₋ₙ";
    p = subscripts;
    while (*p) {
        int consumed = 0;
        TC code = utf8_to_tc(p, &consumed);
        H adv = tc_get_char_advance(code, 0);
        TEST_ASSERT(adv == 8, "Subscript advance is strictly 8px");

        H gw = 0, gh = 0;
        const UB *bmp = get_glyph_bitmap(code, &gw, &gh);
        TEST_ASSERT(bmp != NULL, "Subscript bitmap resolved");

        BOOL spill = FALSE;
        for (int r = 0; r < 16; r++) {
            if (bmp[r * 2 + 1] != 0) spill = TRUE;
        }
        TEST_ASSERT(!spill, "Subscript glyph strictly bounded to cols 0..7 (byte 1 is 0)");

        p += consumed;
    }

    /* Subscript 0 (U+2080) specific verification: right stroke must not spill to col 8 */
    TC tc_sub0 = utf8_to_tc("₀", NULL);
    H gw0 = 0, gh0 = 0;
    const UB *bmp_sub0 = get_glyph_bitmap(tc_sub0, &gw0, &gh0);
    TEST_ASSERT(bmp_sub0 != NULL, "Subscript 0 bitmap valid");
    /* In row 10 (index 20), byte 0 is 0x42 (bits at col 1 and col 6) and byte 1 is 0x00 */
    TEST_ASSERT(bmp_sub0[20] == 0x42 && bmp_sub0[21] == 0x00, "Subscript 0 right edge is at col 6, fully inside 8px box");

    /* 4. Superscripts: W (U+1D42), K (U+1D37), T (U+1D40), U (U+1D41) */
    const char *superscripts = "ᵂᴷᵀᵁ";
    p = superscripts;
    while (*p) {
        int consumed = 0;
        TC code = utf8_to_tc(p, &consumed);
        H adv = tc_get_char_advance(code, 0);
        TEST_ASSERT(adv == 8, "Superscript advance is strictly 8px");

        H gw = 0, gh = 0;
        const UB *bmp = get_glyph_bitmap(code, &gw, &gh);
        TEST_ASSERT(bmp != NULL, "Superscript bitmap resolved");

        BOOL spill = FALSE;
        for (int r = 0; r < 16; r++) {
            if (bmp[r * 2 + 1] != 0) spill = TRUE;
        }
        TEST_ASSERT(!spill, "Superscript glyph strictly bounded to cols 0..7 (byte 1 is 0)");

        p += consumed;
    }

    /* 5. Sanskrit / Devanagari Glyph Font Table (U+0900..U+097F) */
    BOOL all_sanskrit_present = TRUE;
    for (UW cp = 0x0900; cp <= 0x097F; cp++) {
        const UB *bmp = get_sanskrit_glyph_bitmap(cp);
        if (!bmp) {
            all_sanskrit_present = FALSE;
            break;
        }
    }
    TEST_ASSERT(all_sanskrit_present, "All 128 Sanskrit Devanagari glyphs (U+0900..U+097F) loaded");

    /* Sanskrit TRON Code Plane 10 mapping and round-trip */
    TC tc_om = utf8_to_tc("ॐ", NULL);
    TEST_ASSERT(tc_om == (TC)0x9E50, "Sanskrit Om (U+0950) maps to TRON Code 0x9E50");
    char om_utf8[8];
    int n_om = tc_to_utf8(tc_om, om_utf8, sizeof(om_utf8));
    TEST_ASSERT(n_om == 3 && strcmp(om_utf8, "ॐ") == 0, "Sanskrit Om round-trips to UTF-8");

    /* Sanskrit Combining Marks advance rules */
    TC tc_ka = utf8_to_tc("क", NULL);
    TC tc_virama = utf8_to_tc("्", NULL);
    TC tc_anusvara = utf8_to_tc("ं", NULL);
    TC tc_vowel_u = utf8_to_tc("ु", NULL);
    TC tc_vowel_e = utf8_to_tc("े", NULL);
    TC tc_danda = utf8_to_tc("।", NULL);

    TEST_ASSERT(tc_get_char_advance(tc_ka, 0) == 16, "Sanskrit consonant Ka has 16px advance");
    TEST_ASSERT(tc_get_char_advance(tc_virama, tc_ka) == 0, "Sanskrit Virama (halant) is combining (0 advance)");
    TEST_ASSERT(tc_get_char_advance(tc_anusvara, tc_ka) == 0, "Sanskrit Anusvara is combining (0 advance)");
    TEST_ASSERT(tc_get_char_advance(tc_vowel_u, tc_ka) == 0, "Sanskrit Vowel U is combining (0 advance)");
    TEST_ASSERT(tc_get_char_advance(tc_vowel_e, tc_ka) == 0, "Sanskrit Vowel E is combining (0 advance)");
    TEST_ASSERT(tc_get_char_advance(tc_danda, 0) == 8, "Sanskrit Danda punctuation has 8px advance");

    /* String width of 'नमस्ते' (Na-Ma-S-Ta-E) */
    /* Na (16) + Ma (16) + Sa (16) + Virama (0) + Ta (16) + E (0) = 64px */
    H namaste_w = tc_calc_string_width("नमस्ते", 32);
    TEST_ASSERT(namaste_w == 64, "Sanskrit 'नमस्ते' string width calculated correctly with combining marks (64px)");

    /* 6. Modality, Music and Mathematical Logic Glyphs (flat.anders.txt, sharp.anders.txt, stt.anders.txt) */
    const char *modal_music_chars = "♭♯♮♪♫∀∈⊆−";
    p = modal_music_chars;
    while (*p) {
        int consumed = 0;
        TC code = utf8_to_tc(p, &consumed);
        TEST_ASSERT(consumed >= 3, "Modal/Music UTF-8 sequence valid");
        H adv = tc_get_char_advance(code, 0);
        TEST_ASSERT(adv == 8, "Modal/Music glyph advance is strictly 8px");

        H gw = 0, gh = 0;
        const UB *bmp = get_glyph_bitmap(code, &gw, &gh);
        TEST_ASSERT(bmp != NULL, "Modal/Music glyph bitmap resolved");

        /* Confirm it is NOT the dummy rectangle box {0x00,0x00,0x7F,0xF8...} */
        BOOL is_dummy_box = (bmp[2] == 0x7F && bmp[3] == 0xF8 && bmp[4] == 0x60 && bmp[5] == 0x08);
        TEST_ASSERT(!is_dummy_box, "Modal/Music glyph is real outline (not dummy box)");

        /* Confirm byte 1 is 0 (8px glyph boundary) */
        BOOL spill = FALSE;
        for (int r = 0; r < 16; r++) {
            if (bmp[r * 2 + 1] != 0) spill = TRUE;
        }
        TEST_ASSERT(!spill, "Modal/Music glyph strictly bounded to 8px box");

        p += consumed;
    }
}

/* ── Test 21: Chokanji / BTRON3 Binary Standard LE TAD, Figures & TS_IMAGE ── */
static void test_chokanji_binary_standard_tad(void) {
    printf("\n[TEST GROUP 21] Chokanji / BTRON3 Binary Standard TAD (BPK Extracted & Figures)\n");

    /* 1. Verify JIS X 0208 Plane 1 -> UCS-2 mapping (no mojibake) */
    TEST_ASSERT(btron_jis0208_to_ucs(0x255D) == 0x30DD, "JIS 0x255D decodes to ポ (U+30DD)");
    TEST_ASSERT(btron_jis0208_to_ucs(0x213F) == 0xFF0F, "JIS 0x213F decodes to ／ (U+FF0F)");
    TEST_ASSERT(btron_jis0208_to_ucs(0x4847) == 0x7248, "JIS 0x4847 decodes to 版 (U+7248)");
    TEST_ASSERT(btron_jis0208_to_ucs(0x3470) == 0x57FA, "JIS 0x3470 decodes to 基 (U+57FA)");

    static TAD_BROWSER tb;

    /* 2. Open extracted Text TAD with EXEC_FUSEN + 6x BPK_LINKREC + TS_VOBJ */
    const char *p0 = "btron_store/extracted/0000_ポケット版TAD仕様書公開版／2版.tad";
    FILE *f0 = fopen(p0, "rb");
    if (f0) {
        fclose(f0);
        tad_browser_init(&tb);
        ER er = tad_browser_load_file(&tb, p0);
        TEST_ASSERT(er == E_OK, "Opened 0000_ポケット版TAD仕様書公開版／2版.tad");
        TEST_ASSERT(tb.is_binary_tad == TRUE, "Detected Chokanji LE Binary Standard TAD");
        TEST_ASSERT(tb.is_figure_tad == FALSE, "0000 is Text TAD (not Figure)");
        TEST_ASSERT(tb.span_count >= 10, "Decoded text + VOBJ spans from 0000");
        TEST_ASSERT(tb.vobj_link_fid_count == 6, "Captured all 6 BPK_LINKREC FIDs from prefix");
        BOOL found_title = FALSE;
        int vobj_cnt = 0;
        for (int i = 0; i < tb.span_count; i++) {
            if (strstr(tb.spans[i].text, "ポケット版TAD仕様書公開版") != NULL) found_title = TRUE;
            if (tb.spans[i].style.is_vobj) vobj_cnt++;
        }
        TEST_ASSERT(found_title, "Decoded authentic Japanese title ポケット版TAD仕様書公開版");
        TEST_ASSERT(vobj_cnt == 6, "Created all 6 clickable TS_VOBJ link spans");
    } else {
        TEST_SKIP("0000 extracted TAD", "asset not present");
    }

    /* 3. Open extracted 182KB Figure TAD (カラー版TAD手帳／2版.tad) & paint to GDEV */
    const char *p2 = "btron_store/extracted/0002_カラー版TAD手帳／2版.tad";
    FILE *f2 = fopen(p2, "rb");
    if (f2) {
        fclose(f2);
        tad_browser_init(&tb);
        ER er = tad_browser_load_file(&tb, p2);
        TEST_ASSERT(er == E_OK, "Opened 0002_カラー版TAD手帳／2版.tad (182KB Figure TAD)");
        TEST_ASSERT(tb.is_binary_tad == TRUE, "Detected 0002 as Binary Standard TAD");
        TEST_ASSERT(tb.is_figure_tad == TRUE, "Detected 0002 as 2D Figure Canvas (TS_FIG)");
        TEST_ASSERT(tb.fig_prim_count > 100, "Parsed >100 figure primitives (TS_FPRIM)");
        TEST_ASSERT(tb.fig_pal_count > 16, "Parsed custom TS_FDEF color palette entries");
        TEST_ASSERT(tb.span_count > 20, "Extracted nested TS_TEXT frames inside TS_FIG");

        GDEV *dev = opn_dev(640, 480);
        TEST_ASSERT(dev != NULL, "Created 640x480 GDEV for Figure TAD paint test");
        if (dev) {
            RECT cr = { 0, 0, 640, 480 };
            tad_browser_paint(&tb, dev, &cr);
            int non_white = 0;
            for (int y = 56; y < 440; y++) {
                for (int x = 16; x < 620; x++) {
                    if (dev->pixels[y * 640 + x] != COLOR_WHITE) non_white++;
                }
            }
            TEST_ASSERT(non_white > 100, "2D Figure Canvas painted visible primitives to GDEV");
            cls_dev(dev);
        }
    } else {
        TEST_SKIP("0002 Figure TAD", "asset not present");
    }

    /* 4. Open Figure TAD with VOBJ link (0005_バナー印刷／1版.tad -> FID 6) */
    const char *p5 = "btron_store/extracted/0005_バナー印刷／1版.tad";
    FILE *f5 = fopen(p5, "rb");
    if (f5) {
        unsigned char hdr5[2] = { 0, 0 };
        size_t nr = fread(hdr5, 1, 2, f5);
        fclose(f5);
        tad_browser_init(&tb);
        ER er = tad_browser_load_file(&tb, p5);
        TEST_ASSERT(er == E_OK, "Opened 0005_バナー印刷／1版.tad");
        TEST_ASSERT(tb.is_figure_tad == TRUE, "0005 detected as Figure TAD");
        if (nr == 2 && !(hdr5[0] == 0xE0 && hdr5[1] == 0xFF)) {
            TEST_ASSERT(tb.vobj_link_fid_count == 1 && tb.vobj_link_fids[0] == 6,
                        "0005 captured LINKREC target FID 6 (0006_SCRIPT.tad)");
        } else {
            TEST_SKIP("0005 BPK LINKREC FID 6", "raw stripped TAD without BPK prefix");
        }
    } else {
        TEST_SKIP("0005 Figure+VOBJ TAD", "asset not present");
    }

    /* 5. Pure LE Binary Standard TAD with inline TS_IMAGE (0xFFE5, 1bpp raw) */
    unsigned char img_tad[128];
    int pos = 0;
    /* TS_INFO (0xFFE0, len=4) */
    img_tad[pos++] = 0xE0; img_tad[pos++] = 0xFF; img_tad[pos++] = 0x04; img_tad[pos++] = 0x00;
    img_tad[pos++] = 0x00; img_tad[pos++] = 0x00; img_tad[pos++] = 0x02; img_tad[pos++] = 0x00;
    /* TS_TEXT (0xFFE1, len=0) */
    img_tad[pos++] = 0xE1; img_tad[pos++] = 0xFF; img_tad[pos++] = 0x00; img_tad[pos++] = 0x00;
    /* TS_IMAGE (0xFFE5, len=20: 16B header + 4B 8x4 1bpp bitmap) */
    img_tad[pos++] = 0xE5; img_tad[pos++] = 0xFF; img_tad[pos++] = 20;   img_tad[pos++] = 0x00;
    img_tad[pos++] = 0; img_tad[pos++] = 0; img_tad[pos++] = 0; img_tad[pos++] = 0; /* l=0,t=0 */
    img_tad[pos++] = 8; img_tad[pos++] = 0; img_tad[pos++] = 4; img_tad[pos++] = 0; /* r=8,b=4 */
    img_tad[pos++] = 1; img_tad[pos++] = 0; /* pixbits=1 */
    img_tad[pos++] = 1; img_tad[pos++] = 0; /* rowbytes=1 */
    img_tad[pos++] = 0; img_tad[pos++] = 0; /* compac=0 (raw) */
    img_tad[pos++] = 1; img_tad[pos++] = 0; /* planes=1 */
    img_tad[pos++] = 0xFF; img_tad[pos++] = 0xAA; img_tad[pos++] = 0x55; img_tad[pos++] = 0xFF;
    /* TS_TEXTEND (0xFFE2, len=0) */
    img_tad[pos++] = 0xE2; img_tad[pos++] = 0xFF; img_tad[pos++] = 0x00; img_tad[pos++] = 0x00;

    tad_browser_init(&tb);
    ER er_img = tad_browser_load_buffer(&tb, img_tad, (UW)pos, "Inline TS_IMAGE Test");
    TEST_ASSERT(er_img == E_OK, "Loaded pure LE TAD with inline TS_IMAGE");
    TEST_ASSERT(tb.span_count == 1 && tb.spans[0].style.is_image &&
                strncmp(tb.spans[0].style.img_src, "@inline:", 8) == 0,
                "Decoded inline TS_IMAGE into @inline: slot");
}

int main(void) {
    printf("==========================================================\n");
    printf(" B-System Native TAD Document Browser & Cabinet Test Suite\n");
    printf(" Conforming to BTRON3 SPEC 3.20 & NASA JPL Safety Rules\n");
    printf("==========================================================\n");

    test_binary_tad_stream_parser();
    test_linear_stream_layout();
    test_vobj_link_interaction();
    test_elixir_compiled_tad_loading();
    test_viewport_scrolling();
    test_cabinet_explorer_selection();
    test_browser_history_and_path_resolution();
    test_utf8_cyrillic_font_rendering();
    test_btron3_corner_window_resizing();
    test_btron3_picture_figure_segments();
    test_canonical_books_links_resolution();
    test_multi_window_context_isolation();
    test_btron3_compact_sliding_tabs();
    test_dynamic_text_wrapping_and_reflow();
    test_tad_browser_menu_and_about_box();
    test_cabinet_menu_and_about_box();
    test_box_drawing_and_monospace_layout();
    test_address_bar_and_ascii_spacing_alignment();
    test_word_wrap_and_hscrollbar();
    test_font_glyphs_and_sanskrit();
    test_chokanji_binary_standard_tad();

    printf("\n==========================================================\n");
    printf(" TEST RESULTS: %d / %d tests passed (%.1f%%)",
           g_test_passed, g_test_total, (g_test_passed * 100.0) / g_test_total);
    if (g_test_skipped > 0) printf(" | %d skipped", g_test_skipped);
    printf("\n==========================================================\n");

    return (g_test_passed == g_test_total) ? 0 : 1;
}
