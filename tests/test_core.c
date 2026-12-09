/* Headless C unit & security regression tests for libholocore.a (also run under ASan+UBSan) */
#include "model.h"
#include "symbols.h"
#include "project_io.h"
#include "holo_render.h"

#include <assert.h>
#include <cairo.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void test_svg_path_parser_security(void) {
    /* H-2 regression: path ending in an unsupported letter must NOT read past NUL */
    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64);
    cairo_t *cr = cairo_create(surf);

    cairo_append_svg_path(cr, "M0,0 X");
    cairo_append_svg_path(cr, "X");
    cairo_append_svg_path(cr, "M10,10 S20,20 30,10 T50,10 A10,10 0 0 1 60,20 Z");
    cairo_append_svg_path(cr, "M0,0 LNaN,Inf");
    cairo_new_path(cr);

    cairo_destroy(cr);
    cairo_surface_destroy(surf);

    /* H-1 regression: strict SVG path allowlist rejects XML/attribute breakout */
    assert(svg_path_is_safe("M0,-80 L80,80 L-80,80 Z") == 1);
    assert(svg_path_is_safe("M0,0 A20,20 0 1 0 40,0 S60,20 80,0 T100,0 Z") == 1);
    assert(svg_path_is_safe("M0,0\"/><script>alert(1)</script>") == 0);
    assert(svg_path_is_safe("M0,0 ' onmouseover='alert(1)") == 0);
    assert(svg_path_is_safe("") == 0);
    printf("[PASS] C core: SVG path parser security (H-1, H-2) & A/S/T commands\n");
}

static void test_zero_packs_svg_no_crash(void) {
    /* M-5 regression: exporting SVG with zero loaded icon packs must never segfault */
    icon_packs_clear();
    LogoProject *p = (LogoProject *)malloc(sizeof(LogoProject));
    assert(p != NULL);
    logo_project_init_starter(p);

    char *raw = project_build_raw_svg(p);
    assert(raw != NULL);
    assert(strstr(raw, "<svg ") != NULL);
    free(raw);

    char *holo = project_build_holocall_svg(p);
    assert(holo != NULL);
    assert(strstr(holo, "<svg ") != NULL);
    free(holo);

    free(p);
    printf("[PASS] C core: zero-packs SVG export NULL guard (M-5)\n");
}

static void test_json_security_and_utf8(void) {
    char *tmpdir = g_dir_make_tmp("holo_core_test_XXXXXX", NULL);
    assert(tmpdir != NULL);

    /* M-3: Deeply nested JSON (> MAX_JSON_DEPTH = 64) rejected cleanly */
    char *deep_path = g_build_filename(tmpdir, "deep.json", NULL);
    GString *deep = g_string_new("");
    for (int i = 0; i < 120; i++) g_string_append_c(deep, '[');
    for (int i = 0; i < 120; i++) g_string_append_c(deep, ']');
    assert(g_file_set_contents(deep_path, deep->str, (gssize)deep->len, NULL));
    g_string_free(deep, TRUE);

    HoloConfig cfg;
    holo_config_defaults(&cfg);
    char err[256] = "";
    assert(holo_preset_load_json(&cfg, deep_path, err, sizeof(err)) == 0);
    g_remove(deep_path);
    g_free(deep_path);

    /* M-3: -nan / -inf rejected by strict RFC 8259 parser */
    char *nan_path = g_build_filename(tmpdir, "nan.json", NULL);
    assert(g_file_set_contents(nan_path, "{\"contrast\": -nan, \"glow\": -inf}", -1, NULL));
    assert(holo_preset_load_json(&cfg, nan_path, err, sizeof(err)) == 0);
    g_remove(nan_path);
    g_free(nan_path);

    /* H-4 & H-1: extreme size/gif_size clamped & invalid bg_color stripped; \uXXXX decoded to UTF-8 */
    char *proj_path = g_build_filename(tmpdir, "crafted.holologo.json", NULL);
    const char *crafted =
        "{\n"
        "  \"title\": \"Caf\\u00e9 \\u2605\",\n"
        "  \"bg_color\": \"#000\\\"/><script>alert(1)</script>\",\n"
        "  \"layers\": [],\n"
        "  \"holo\": {\n"
        "    \"size\": 999999,\n"
        "    \"gif_size\": 999999,\n"
        "    \"fps\": 999,\n"
        "    \"bands\": 999,\n"
        "    \"glow\": 9999,\n"
        "    \"contrast\": 999,\n"
        "    \"chroma\": 999\n"
        "  }\n"
        "}\n";
    assert(g_file_set_contents(proj_path, crafted, -1, NULL));
    LogoProject *proj = (LogoProject *)malloc(sizeof(LogoProject));
    assert(proj != NULL);
    assert(project_load_json(proj, proj_path, err, sizeof(err)) == 1);
    assert(proj->bg_color[0] == '\0');
    assert(proj->holo.size == HOLO_MAX_SIZE);
    assert(proj->holo.gif_size == HOLO_MAX_GIF_SIZE);
    assert(proj->holo.fps == HOLO_MAX_FPS);
    assert(proj->holo.bands == HOLO_MAX_BANDS);
    assert(proj->holo.glow == HOLO_MAX_GLOW);
    assert(proj->holo.contrast == HOLO_MAX_CONTRAST);
    assert(proj->holo.chroma == HOLO_MAX_CHROMA);
    /* Verify UTF-8 decoding of \u00e9 (0xC3 0xA9) and \u2605 (0xE2 0x98 0x85) */
    assert(strstr(proj->title, "Caf\xc3\xa9 \xe2\x98\x85") != NULL);

    /* H-1: malicious SVG path inside .holopack.json rejected */
    char *bad_pack = g_build_filename(tmpdir, "xss.holopack.json", NULL);
    const char *xss_json =
        "{\"format\":\"holocall_icon_pack_v1\",\"id\":\"xss\",\"name\":\"XSS\","
        "\"symbols\":[{\"id\":\"x\",\"name\":\"X\",\"fill_path\":\"M0,0\\\"/><script>alert(1)</script>\"}]}";
    assert(g_file_set_contents(bad_pack, xss_json, -1, NULL));
    IconPack parsed;
    assert(icon_pack_parse_json_file(bad_pack, &parsed, err, sizeof(err)) == 0);

    free(proj);
    g_remove(proj_path);
    g_remove(bad_pack);
    g_free(proj_path);
    g_free(bad_pack);
    g_rmdir(tmpdir);
    g_free(tmpdir);
    printf("[PASS] C core: JSON depth/NaN/UTF-8/clamping & SVG-XSS rejection (H-1, H-4, M-3)\n");
}

static char *tdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    assert(p != NULL);
    memcpy(p, s, n);
    return p;
}

static void test_provenance_and_builtin_shadowing(void) {
    PackRegistry *reg = pack_registry_new();
    assert(reg != NULL);

    IconPack p1;
    memset(&p1, 0, sizeof(p1));
    p1.id = tdup("common");
    p1.name = tdup("Common");
    p1.description = tdup("Built-in");
    p1.author = tdup("Holocall");
    p1.version = tdup("1.0");
    p1.license = tdup("");
    p1.source_url = tdup("");
    p1.order = 10;
    p1.builtin = 1;
    p1.enabled = 1;
    p1.default_origin = ORIGIN_AI;
    p1.symbol_count = 1;
    p1.symbols = (SymbolDef *)calloc(1, sizeof(SymbolDef));
    p1.symbols[0].id = tdup("common_sq");
    p1.symbols[0].name = tdup("Square");
    p1.symbols[0].pack_id = tdup("common");
    p1.symbols[0].fill_path = tdup("M-50,-50 L50,-50 L50,50 L-50,50 Z");
    p1.symbols[0].default_stroke = 6.0;
    p1.symbols[0].origin = ORIGIN_AI;

    char err[256] = "";
    assert(pack_registry_register_take(reg, &p1, err, sizeof(err)) == 1);
    assert(pack_registry_find_symbol(reg, "common_sq") != NULL);
    assert(pack_registry_find_symbol(reg, "common_sq")->origin == ORIGIN_AI);

    /* M-2: custom pack attempting to shadow built-in 'common' must be rejected */
    IconPack shadow;
    memset(&shadow, 0, sizeof(shadow));
    shadow.id = tdup("common");
    shadow.name = tdup("Evil Common");
    shadow.builtin = 0;
    assert(pack_registry_register_take(reg, &shadow, err, sizeof(err)) == 0);
    icon_pack_free_contents(&shadow);

    /* Provenance helpers */
    SymbolOrigin o;
    assert(symbol_origin_parse("human", &o) && o == ORIGIN_HUMAN);
    assert(symbol_origin_parse("AI", &o) && o == ORIGIN_AI);
    assert(symbol_origin_parse("unknown", &o) && o == ORIGIN_UNKNOWN);
    assert(!symbol_origin_parse("robot", &o));

    char sum[64];
    icon_pack_format_origin_summary(pack_registry_find(reg, "common"), sum, sizeof(sum));
    assert(strcmp(sum, "ai") == 0);

    pack_registry_free(reg);
    printf("[PASS] C core: PackRegistry O(1) lookup, provenance helpers & built-in shadowing block (M-2)\n");
}

static void test_history_ring_buffer(void) {
    LogoProject *base = (LogoProject *)malloc(sizeof(LogoProject));
    LogoProject *cur  = (LogoProject *)malloc(sizeof(LogoProject));
    assert(base && cur);
    logo_project_init_empty(base);

    HistoryStack h;
    memset(&h, 0, sizeof(h));
    history_init(&h, base);
    uint64_t r0 = history_current_rev(&h);
    assert(r0 > 0);
    assert(!history_can_undo(&h));
    assert(!history_can_redo(&h));

    for (int i = 1; i <= 100; i++) {
        base->holo.seed = i;
        history_push(&h, base);
    }
    assert(h.count == MAX_HISTORY);
    assert(history_can_undo(&h));

    int steps = 0;
    while (history_undo(&h, cur)) {
        steps++;
    }
    assert(steps == MAX_HISTORY - 1);
    assert(cur->holo.seed == 100 - (MAX_HISTORY - 1));

    assert(history_redo(&h, cur));
    assert(cur->holo.seed == 100 - (MAX_HISTORY - 2));
    assert(!logo_project_equals(cur, base));

    history_free(&h);
    free(base);
    free(cur);
    printf("[PASS] C core: heap ring-buffer HistoryStack (100 pushes / 64 cap / undo-redo)\n");
}

int main(void) {
    test_svg_path_parser_security();
    test_zero_packs_svg_no_crash();
    test_json_security_and_utf8();
    test_provenance_and_builtin_shadowing();
    test_history_ring_buffer();
    printf("\nAll C core unit & security tests passed!\n");
    return 0;
}
