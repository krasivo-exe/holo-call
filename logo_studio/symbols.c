#include "symbols.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ============================================================================
 * Model defaults, color helpers, Mulberry32 plan, and Undo/Redo history
 * ========================================================================== */

void holo_config_defaults(HoloConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->layout = LAYOUT_CALL;
    snprintf(cfg->name, sizeof(cfg->name), "UNKNOWN CALLER");
    snprintf(cfg->header, sizeof(cfg->header), "INCOMING CALL");
    snprintf(cfg->footer, sizeof(cfg->footer), "ENCRYPTED // NC-NET");
    cfg->signal = 87;
    snprintf(cfg->color, sizeof(cfg->color), "#5ef6ff");
    snprintf(cfg->accent, sizeof(cfg->accent), "#ff5c5c");
    cfg->fit = FIT_CONTAIN;
    cfg->contrast = 1.3;
    cfg->glow = 3.0;
    cfg->chroma = 5.0;
    cfg->glitch = 22;
    cfg->bands = 3;
    cfg->noise = 0.35;
    cfg->seed = 7;
    cfg->size = 1024;
    cfg->gif_size = 400;
    cfg->fps = 12;
}

void layer_init_default(Layer *layer, const char *symbol_id, const char *display_name) {
    memset(layer, 0, sizeof(*layer));
    snprintf(layer->symbol_id, sizeof(layer->symbol_id), "%s", symbol_id ? symbol_id : "common_star5");
    snprintf(layer->name, sizeof(layer->name), "%s", display_name ? display_name : "Layer");
    layer->text[0] = '\0';
    layer->x = LOGO_CANVAS_SIZE * 0.5;
    layer->y = LOGO_CANVAS_SIZE * 0.5;
    layer->sx = 120.0;
    layer->sy = 120.0;
    layer->angle = 0.0;
    layer->flip_h = 0;
    layer->flip_v = 0;
    const SymbolDef *sym = symbols_find(layer->symbol_id);
    layer->style = (sym && sym->default_outline) ? STYLE_OUTLINE : STYLE_FILL;
    snprintf(layer->color, sizeof(layer->color), "#ffffff");
    snprintf(layer->stroke_color, sizeof(layer->stroke_color), "#000000");
    layer->stroke_width = 6.0;
    layer->opacity = 1.0;
    layer->visible = 1;
    layer->locked = 0;
}

void logo_project_init_empty(LogoProject *proj) {
    memset(proj, 0, sizeof(*proj));
    snprintf(proj->title, sizeof(proj->title), "Untitled Emblem");
    proj->canvas_w = LOGO_CANVAS_SIZE;
    proj->canvas_h = LOGO_CANVAS_SIZE;
    proj->bg_color[0] = '\0';
    proj->layer_count = 0;
    proj->selected = -1;
    holo_config_defaults(&proj->holo);
}

void logo_project_init_starter(LogoProject *proj) {
    logo_project_init_empty(proj);
    snprintf(proj->title, sizeof(proj->title), "Cyber Horizon Emblem");
    proj->holo.layout = LAYOUT_PFP;
    proj->holo.fit = FIT_CONTAIN;
    snprintf(proj->holo.name, sizeof(proj->holo.name), "CYBER HORIZON");

    /* Layer 0: Outer HUD Corner Brackets */
    Layer *l0 = &proj->layers[proj->layer_count++];
    layer_init_default(l0, "tech_brackets", "HUD Brackets");
    l0->sx = 215; l0->sy = 215;
    l0->opacity = 0.72;
    snprintf(l0->color, sizeof(l0->color), "#b0b0b0");

    /* Layer 1: Perspective Horizon Grid */
    Layer *l1 = &proj->layers[proj->layer_count++];
    layer_init_default(l1, "vapor_grid", "Horizon Grid");
    l1->x = 256; l1->y = 330;
    l1->sx = 185; l1->sy = 95;
    l1->opacity = 0.75;
    snprintf(l1->color, sizeof(l1->color), "#a8a8a8");

    /* Layer 2: Outrun Sliced Sun */
    Layer *l2 = &proj->layers[proj->layer_count++];
    layer_init_default(l2, "vapor_sun", "Outrun Sun");
    l2->x = 256; l2->y = 218;
    l2->sx = 135; l2->sy = 135;
    l2->opacity = 0.96;
    snprintf(l2->color, sizeof(l2->color), "#ffffff");

    /* Layer 3: Retrowave Mountain Peaks */
    Layer *l3 = &proj->layers[proj->layer_count++];
    layer_init_default(l3, "vapor_mountains", "Twin Peaks");
    l3->x = 256; l3->y = 290;
    l3->sx = 175; l3->sy = 82;
    l3->style = STYLE_BOTH;
    snprintf(l3->color, sizeof(l3->color), "#383838");
    snprintf(l3->stroke_color, sizeof(l3->stroke_color), "#ffffff");
    l3->stroke_width = 4.5;

    /* Layer 4: Aesthetic Sparkle Trio */
    Layer *l4 = &proj->layers[proj->layer_count++];
    layer_init_default(l4, "vapor_sparkles", "Sparkles");
    l4->x = 138; l4->y = 128;
    l4->sx = 46; l4->sy = 46;
    snprintf(l4->color, sizeof(l4->color), "#ffffff");

    proj->selected = 2; /* Outrun Sun selected */
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

int parse_hex_rgb(const char *hex, double *r, double *g, double *b) {
    if (!hex) return 0;
    while (*hex && isspace((unsigned char)*hex)) hex++;
    if (*hex == '#') hex++;
    size_t len = strlen(hex);
    while (len > 0 && isspace((unsigned char)hex[len - 1])) len--;
    if (len == 3) {
        int r0 = hex_nibble(hex[0]), g0 = hex_nibble(hex[1]), b0 = hex_nibble(hex[2]);
        if (r0 < 0 || g0 < 0 || b0 < 0) return 0;
        *r = (r0 * 17) / 255.0;
        *g = (g0 * 17) / 255.0;
        *b = (b0 * 17) / 255.0;
        return 1;
    }
    if (len == 6) {
        int v[6];
        for (int i = 0; i < 6; i++) {
            v[i] = hex_nibble(hex[i]);
            if (v[i] < 0) return 0;
        }
        *r = (v[0] * 16 + v[1]) / 255.0;
        *g = (v[2] * 16 + v[3]) / 255.0;
        *b = (v[4] * 16 + v[5]) / 255.0;
        return 1;
    }
    return 0;
}

void format_hex_rgb(double r, double g, double b, char out[16]) {
    int ri = (int)lround(fmin(1.0, fmax(0.0, r)) * 255.0);
    int gi = (int)lround(fmin(1.0, fmax(0.0, g)) * 255.0);
    int bi = (int)lround(fmin(1.0, fmax(0.0, b)) * 255.0);
    snprintf(out, 16, "#%02x%02x%02x", ri, gi, bi);
}

/* Matches holocall.py's make_plan() & studio.html's makePlan() bit-for-bit */
void holo_make_plan(const HoloConfig *cfg, int bx, int by, int bw, int bh, HoloPlan *plan) {
    (void)bx;
    (void)bw;
    static const double DURS[3] = {0.8, 1.0, 2.0};
    static const double BASE_FLICKER[10] = {1.0, 1.0, 0.9, 1.0, 1.0, 0.65, 1.0, 0.95, 1.0, 1.0};

    Mulberry32 rng;
    m32_init(&rng, cfg->seed);

    int num_bands = cfg->bands < 0 ? 0 : (cfg->bands > MAX_BANDS ? MAX_BANDS : cfg->bands);
    int glitch_max = cfg->glitch < 0 ? 0 : cfg->glitch;
    plan->band_count = num_bands;

    for (int b = 0; b < num_bands; b++) {
        GlitchBand *gb = &plan->bands[b];
        int h = m32_randint(&rng, (int)(bh * 0.03), (int)(bh * 0.12));
        if (h < 1) h = 1;
        int y = m32_randint(&rng, by, by + bh - h);
        int n = m32_randint(&rng, 4, 8);
        gb->y = y;
        gb->h = h;
        gb->n_vals = n;
        for (int i = 0; i < n; i++) gb->vals[i] = 0;

        /* Partial Fisher-Yates sample of range(1, n), k = min(2, n-1) */
        int pool[16];
        int plen = n - 1;
        for (int i = 0; i < plen; i++) pool[i] = i + 1;
        int k = plen < 2 ? plen : 2;
        for (int i = 0; i < k; i++) {
            int j = i + (int)(m32_rand(&rng) * (double)(plen - i));
            int tmp = pool[i]; pool[i] = pool[j]; pool[j] = tmp;
        }
        for (int i = 0; i < k; i++) {
            int idx = pool[i];
            int sign = (int)(m32_rand(&rng) * 2.0) == 0 ? -1 : 1;
            int mag = 0;
            if (glitch_max > 0) {
                int lo = glitch_max / 3;
                if (lo < 3) lo = 3;
                int hi = glitch_max < 4 ? 4 : glitch_max;
                mag = m32_randint(&rng, lo, hi);
            }
            gb->vals[idx] = sign * mag;
        }
        gb->dur = DURS[(int)(m32_rand(&rng) * 3.0)];
    }

    for (int i = 0; i < 10; i++) plan->flicker[i] = BASE_FLICKER[i];
    for (int i = 9; i > 0; i--) {
        int j = (int)(m32_rand(&rng) * (double)(i + 1));
        double tmp = plan->flicker[i];
        plan->flicker[i] = plan->flicker[j];
        plan->flicker[j] = tmp;
    }
    plan->flicker_dur = 2.0;
}

double holo_discrete_double(const double *vals, int n, double dur, double t) {
    if (n <= 0) return 1.0;
    double m = fmod(t, dur);
    if (m < 0) m += dur;
    int idx = (int)((m / dur) * (double)n) % n;
    return vals[idx];
}

int holo_discrete_int(const int *vals, int n, double dur, double t) {
    if (n <= 0) return 0;
    double m = fmod(t, dur);
    if (m < 0) m += dur;
    int idx = (int)((m / dur) * (double)n) % n;
    return vals[idx];
}

void history_init(HistoryStack *h, const LogoProject *initial) {
    h->states[0] = *initial;
    h->count = 1;
    h->cursor = 0;
}

void history_push(HistoryStack *h, const LogoProject *state) {
    if (h->cursor < h->count - 1) {
        h->count = h->cursor + 1;
    }
    if (h->count >= MAX_HISTORY) {
        memmove(&h->states[0], &h->states[1], sizeof(LogoProject) * (MAX_HISTORY - 1));
        h->count = MAX_HISTORY - 1;
        h->cursor = h->count - 1;
    }
    h->states[h->count] = *state;
    h->cursor = h->count;
    h->count++;
}

int history_can_undo(const HistoryStack *h) { return h->cursor > 0; }
int history_can_redo(const HistoryStack *h) { return h->cursor < h->count - 1; }

int history_undo(HistoryStack *h, LogoProject *out) {
    if (!history_can_undo(h)) return 0;
    h->cursor--;
    *out = h->states[h->cursor];
    return 1;
}

int history_redo(HistoryStack *h, LogoProject *out) {
    if (!history_can_redo(h)) return 0;
    h->cursor++;
    *out = h->states[h->cursor];
    return 1;
}

/* ============================================================================
 * Vector Symbol Catalog (64 symbols across Common, Technical, Vaporwave)
 * All paths use normalized [-100, +100] x [-100, +100] coordinates.
 * ========================================================================== */

static const SymbolDef SYMBOLS[] = {
    /* ---------------------- COMMON SYMBOLS (24) ---------------------- */
    {
        "common_square", "Square", SYM_CAT_COMMON,
        "M-82,-82 L82,-82 L82,82 L-82,82 Z",
        NULL, 7.0, 0
    },
    {
        "common_rounded_sq", "Rounded Box", SYM_CAT_COMMON,
        "M-56,-84 L56,-84 C72,-84 84,-72 84,-56 L84,56 C84,72 72,84 56,84 "
        "L-56,84 C-72,84 -84,72 -84,56 L-84,-56 C-84,-72 -72,-84 -56,-84 Z",
        NULL, 7.0, 0
    },
    {
        "common_circle", "Circle", SYM_CAT_COMMON,
        "M0,-88 C48.6,-88 88,-48.6 88,0 C88,48.6 48.6,88 0,88 "
        "C-48.6,88 -88,48.6 -88,0 C-88,-48.6 -48.6,-88 0,-88 Z",
        NULL, 7.0, 0
    },
    {
        "common_ring", "Ring", SYM_CAT_COMMON,
        "M0,-88 C48.6,-88 88,-48.6 88,0 C88,48.6 48.6,88 0,88 "
        "C-48.6,88 -88,48.6 -88,0 C-88,-48.6 -48.6,-88 0,-88 Z "
        "M0,-54 C29.8,-54 54,-29.8 54,0 C54,29.8 29.8,54 0,54 "
        "C-29.8,54 -54,29.8 -54,0 C-54,-29.8 -29.8,-54 0,-54 Z",
        NULL, 6.0, 0
    },
    {
        "common_triangle", "Triangle", SYM_CAT_COMMON,
        "M0,-88 L88,76 L-88,76 Z",
        NULL, 7.0, 0
    },
    {
        "common_right_tri", "Right Triangle", SYM_CAT_COMMON,
        "M-84,-84 L84,84 L-84,84 Z",
        NULL, 7.0, 0
    },
    {
        "common_diamond", "Diamond", SYM_CAT_COMMON,
        "M0,-92 L78,0 L0,92 L-78,0 Z",
        NULL, 7.0, 0
    },
    {
        "common_pentagon", "Pentagon", SYM_CAT_COMMON,
        "M0,-90 L85.6,-27.8 L52.9,72.8 L-52.9,72.8 L-85.6,-27.8 Z",
        NULL, 7.0, 0
    },
    {
        "common_hexagon", "Hexagon", SYM_CAT_COMMON,
        "M0,-90 L78,-45 L78,45 L0,90 L-78,45 L-78,-45 Z",
        NULL, 7.0, 0
    },
    {
        "common_octagon", "Octagon", SYM_CAT_COMMON,
        "M-36,-88 L36,-88 L88,-36 L88,36 L36,88 L-36,88 L-88,36 L-88,-36 Z",
        NULL, 7.0, 0
    },
    {
        "common_star5", "5-Pt Star", SYM_CAT_COMMON,
        "M0,-92 L22,-28 L88,-28 L35,12 L55,78 L0,38 L-55,78 L-35,12 L-88,-28 L-22,-28 Z",
        NULL, 6.0, 0
    },
    {
        "common_spark4", "4-Pt Spark", SYM_CAT_COMMON,
        "M0,-94 Q12,-12 94,0 Q12,12 0,94 Q-12,12 -94,0 Q-12,-12 0,-94 Z",
        NULL, 6.0, 0
    },
    {
        "common_star8", "8-Pt Burst", SYM_CAT_COMMON,
        "M0,-94 L18,-44 L66,-66 L44,-18 L94,0 L44,18 L66,66 L18,44 "
        "L0,94 L-18,44 L-66,66 L-44,18 L-94,0 L-44,-18 L-66,-66 L-18,-44 Z",
        NULL, 5.0, 0
    },
    {
        "common_heart", "Heart", SYM_CAT_COMMON,
        "M0,84 C-16,66 -88,24 -88,-28 C-88,-66 -58,-86 -28,-86 "
        "C-12,-86 0,-74 0,-58 C0,-74 12,-86 28,-86 "
        "C58,-86 88,-66 88,-28 C88,24 16,66 0,84 Z",
        NULL, 6.0, 0
    },
    {
        "common_shield", "Shield", SYM_CAT_COMMON,
        "M0,-92 L78,-62 L78,4 C78,48 42,76 0,94 C-42,76 -78,48 -78,4 L-78,-62 Z",
        NULL, 6.0, 0
    },
    {
        "common_crown", "Crown", SYM_CAT_COMMON,
        "M-84,54 L-90,-38 L-42,6 L0,-66 L42,6 L90,-38 L84,54 Z "
        "M-84,66 L84,66 L84,84 L-84,84 Z",
        NULL, 6.0, 0
    },
    {
        "common_bolt", "Lightning", SYM_CAT_COMMON,
        "M14,-94 L-64,8 L-4,8 L-28,94 L66,-14 L6,-14 Z",
        NULL, 6.0, 0
    },
    {
        "common_arrow", "Chevron Arrow", SYM_CAT_COMMON,
        "M0,-90 L84,12 L42,12 L42,86 L-42,86 L-42,12 L-84,12 Z",
        NULL, 6.0, 0
    },
    {
        "common_crescent", "Crescent Moon", SYM_CAT_COMMON,
        "M26,-86 C-26,-86 -72,-46 -72,4 C-72,54 -26,90 26,90 "
        "C54,90 76,78 90,62 C68,68 48,64 30,52 "
        "C-2,30 -4,-22 26,-52 C42,-68 64,-74 84,-70 C68,-82 48,-86 26,-86 Z",
        NULL, 6.0, 0
    },
    {
        "common_skull", "Emblem Skull", SYM_CAT_COMMON,
        "M0,-90 C52,-90 80,-56 80,-12 C80,14 66,30 56,42 L52,86 L34,86 L34,64 "
        "L20,64 L20,86 L6,86 L6,64 L-6,64 L-6,86 L-20,86 L-20,64 L-34,64 L-34,86 "
        "L-52,86 L-56,42 C-66,30 -80,14 -80,-12 C-80,-56 -52,-90 0,-90 Z "
        "M-46,-16 L-14,-8 L-20,18 L-50,12 Z "
        "M46,-16 L50,12 L20,18 L14,-8 Z "
        "M0,18 L12,44 L-12,44 Z",
        NULL, 5.0, 0
    },
    {
        "common_cross", "Plus / Cross", SYM_CAT_COMMON,
        "M-26,-88 L26,-88 L26,-26 L88,-26 L88,26 L26,26 L26,88 L-26,88 "
        "L-26,26 L-88,26 L-88,-26 L-26,-26 Z",
        NULL, 6.0, 0
    },
    {
        "common_wing", "Emblem Wing", SYM_CAT_COMMON,
        "M-88,68 C-74,10 -34,-54 90,-82 C54,-46 28,-22 6,-8 L80,-22 "
        "C44,8 14,22 -14,26 L56,22 C18,46 -22,60 -58,64 L16,66 "
        "C-20,82 -56,84 -88,68 Z",
        NULL, 5.5, 0
    },
    {
        "common_eye", "Cyber Eye", SYM_CAT_COMMON,
        "M-94,0 C-56,-56 56,-56 94,0 C56,56 -56,56 -94,0 Z "
        "M0,-34 C18.8,-34 34,-18.8 34,0 C34,18.8 18.8,34 0,34 "
        "C-18.8,34 -34,18.8 -34,0 C-34,-18.8 -18.8,-34 0,-34 Z "
        "M0,-14 C7.7,-14 14,-7.7 14,0 C14,7.7 7.7,14 0,14 "
        "C-7.7,14 -14,7.7 -14,0 C-14,-7.7 -7.7,-14 0,-14 Z",
        NULL, 5.5, 0
    },
    {
        "common_arch", "Half Circle", SYM_CAT_COMMON,
        "M-88,44 C-88,-28 -48,-76 0,-76 C48,-76 88,-28 88,44 Z",
        NULL, 6.0, 0
    },

    /* ---------------------- TECHNICAL SYMBOLS (20) ---------------------- */
    {
        "tech_crosshair", "Crosshair", SYM_CAT_TECH,
        "M0,-10 C5.5,-10 10,-5.5 10,0 C10,5.5 5.5,10 0,10 C-5.5,10 -10,5.5 -10,0 C-10,-5.5 -5.5,-10 0,-10 Z",
        "M0,-66 C36.5,-66 66,-36.5 66,0 C66,36.5 36.5,66 0,66 C-36.5,66 -66,36.5 -66,0 C-66,-36.5 -36.5,-66 0,-66 Z "
        "M0,-94 L0,-34 M0,34 L0,94 M-94,0 L-34,0 M34,0 L94,0",
        8.0, 0
    },
    {
        "tech_scope", "Target Scope", SYM_CAT_TECH,
        "M0,-8 C4.4,-8 8,-4.4 8,0 C8,4.4 4.4,8 0,8 C-4.4,8 -8,4.4 -8,0 C-8,-4.4 -4.4,-8 0,-8 Z",
        "M0,-84 C46.4,-84 84,-46.4 84,0 C84,46.4 46.4,84 0,84 C-46.4,84 -84,46.4 -84,0 C-84,-46.4 -46.4,-84 0,-84 Z "
        "M0,-44 C24.3,-44 44,-24.3 44,0 C44,24.3 24.3,44 0,44 C-24.3,44 -44,24.3 -44,0 C-44,-24.3 -24.3,-44 0,-44 Z "
        "M-96,0 L-20,0 M20,0 L96,0 M0,-96 L0,-20 M0,20 L0,96 "
        "M-64,-10 L-64,10 M64,-10 L64,10 M-10,-64 L10,-64 M-10,64 L10,64",
        5.5, 0
    },
    {
        "tech_gear", "Gear / Cog", SYM_CAT_TECH,
        "M-16,-92 L16,-92 L22,-68 L38,-62 L58,-76 L76,-58 L62,-38 L68,-22 L92,-16 L92,16 "
        "L68,22 L62,38 L76,58 L58,76 L38,62 L22,68 L16,92 L-16,92 "
        "L-22,68 L-38,62 L-58,76 L-76,58 L-62,38 L-68,22 L-92,16 L-92,-16 "
        "L-68,-22 L-62,-38 L-76,-58 L-58,-76 L-38,-62 L-22,-68 Z "
        "M0,-32 C17.7,-32 32,-17.7 32,0 C32,17.7 17.7,32 0,32 "
        "C-17.7,32 -32,17.7 -32,0 C-32,-17.7 -17.7,-32 0,-32 Z",
        NULL, 5.5, 0
    },
    {
        "tech_chip", "Microchip IC", SYM_CAT_TECH,
        "M-56,-56 L56,-56 L56,56 L-56,56 Z M-32,-32 L32,-32 L32,32 L-32,32 Z "
        "M-16,-16 L16,-16 L16,16 L-16,16 Z",
        "M-36,-56 L-36,-88 M-12,-56 L-12,-88 M12,-56 L12,-88 M36,-56 L36,-88 "
        "M-36,56 L-36,88 M-12,56 L-12,88 M12,56 L12,88 M36,56 L36,88 "
        "M-56,-36 L-88,-36 M-56,-12 L-88,-12 M-56,12 L-88,12 M-56,36 L-88,36 "
        "M56,-36 L88,-36 M56,-12 L88,-12 M56,12 L88,12 M56,36 L88,36",
        7.5, 0
    },
    {
        "tech_circuit", "Circuit Trace", SYM_CAT_TECH,
        "M-72,-66 C-62,-66 -54,-58 -54,-48 C-54,-38 -62,-30 -72,-30 C-82,-30 -90,-38 -90,-48 C-90,-58 -82,-66 -72,-66 Z "
        "M72,-66 C82,-66 90,-58 90,-48 C90,-38 82,-30 72,-30 C62,-30 54,-38 54,-48 C54,-58 62,-66 72,-66 Z "
        "M0,48 C10,48 18,56 18,66 C18,76 10,84 0,84 C-10,84 -18,76 -18,66 C-18,56 -10,48 0,48 Z "
        "M72,30 C82,30 90,38 90,48 C90,58 82,66 72,66 C62,66 54,58 54,48 C54,38 62,30 72,30 Z",
        "M-54,-48 L-16,-48 L12,-20 L12,48 M54,-48 L24,-48 L24,-10 L54,20 L72,30 M-72,-30 L-72,36 L-30,66 L-18,66",
        8.5, 0
    },
    {
        "tech_radiation", "Radiation", SYM_CAT_TECH,
        "M0,-18 C9.9,-18 18,-9.9 18,0 C18,9.9 9.9,18 0,18 C-9.9,18 -18,9.9 -18,0 C-18,-9.9 -9.9,-18 0,-18 Z "
        "M-15,-26 L-44,-76 C-16,-92 16,-92 44,-76 L15,-26 C6,-31 -6,-31 -15,-26 Z "
        "M30,0 L88,0 C88,32 72,60 44,76 L15,26 C24,21 30,11 30,0 Z "
        "M-15,26 L-44,76 C-72,60 -88,32 -88,0 L-30,0 C-30,11 -24,21 -15,26 Z",
        NULL, 5.0, 0
    },
    {
        "tech_biohazard", "Biohazard", SYM_CAT_TECH,
        "M0,-88 C26,-88 46,-68 46,-42 C46,-16 26,4 0,4 C-26,4 -46,-16 -46,-42 C-46,-68 -26,-88 0,-88 Z "
        "M0,-68 C16,-68 28,-56 28,-40 C28,-24 16,-12 0,-12 C-16,-12 -28,-24 -28,-40 C-28,-56 -16,-68 0,-68 Z "
        "M42,-12 C68,-12 88,8 88,34 C88,60 68,80 42,80 C16,80 -4,60 -4,34 C-4,8 16,-12 42,-12 Z "
        "M40,6 C56,6 68,18 68,34 C68,50 56,62 40,62 C24,62 12,50 12,34 C12,18 24,6 40,6 Z "
        "M-42,-12 C-16,-12 4,8 4,34 C4,60 -16,80 -42,80 C-68,80 -88,60 -88,34 C-88,8 -68,-12 -42,-12 Z "
        "M-40,6 C-24,6 -12,18 -12,34 C-12,50 -24,62 -40,62 C-56,62 -68,50 -68,34 C-68,18 -56,6 -40,6 Z",
        "M0,-28 C15.5,-28 28,-15.5 28,0 C28,15.5 15.5,28 0,28 C-15.5,28 -28,15.5 -28,0 C-28,-15.5 -15.5,-28 0,-28 Z",
        6.0, 0
    },
    {
        "tech_hazard", "Hazard Alert", SYM_CAT_TECH,
        "M0,-88 L90,78 L-90,78 Z "
        "M-10,-32 L10,-32 L7,28 L-7,28 Z "
        "M-10,42 L10,42 L10,60 L-10,60 Z",
        NULL, 6.0, 0
    },
    {
        "tech_power", "Power Symbol", SYM_CAT_TECH,
        NULL,
        "M0,-88 L0,-16 "
        "M-46,-56 C-74,-34 -82,6 -64,40 C-46,74 -4,88 32,74 C68,60 84,18 68,-18 C62,-34 54,-46 46,-56",
        16.0, 0
    },
    {
        "tech_wifi", "Signal Arcs", SYM_CAT_TECH,
        "M0,48 C10,48 18,56 18,66 C18,76 10,84 0,84 C-10,84 -18,76 -18,66 C-18,56 -10,48 0,48 Z",
        "M-36,30 C-16,12 16,12 36,30 "
        "M-62,2 C-28,-28 28,-28 62,2 "
        "M-88,-26 C-40,-68 40,-68 88,-26",
        13.0, 0
    },
    {
        "tech_radar", "Radar Sweep", SYM_CAT_TECH,
        "M0,0 L62,-62 C78,-44 86,-22 86,0 Z",
        "M0,-86 C47.5,-86 86,-47.5 86,0 C86,47.5 47.5,86 0,86 C-47.5,86 -86,47.5 -86,0 C-86,-47.5 -47.5,-86 0,-86 Z "
        "M0,-54 C29.8,-54 54,-29.8 54,0 C54,29.8 29.8,54 0,54 C-29.8,54 -54,29.8 -54,0 C-54,-29.8 -29.8,-54 0,-54 Z "
        "M0,-24 C13.3,-24 24,-13.3 24,0 C24,13.3 13.3,24 0,24 C-13.3,24 -24,13.3 -24,0 C-24,-13.3 -13.3,-24 0,-24 Z "
        "M-86,0 L86,0 M0,-86 L0,86",
        4.5, 0
    },
    {
        "tech_hexgrid", "Hex Honeycomb", SYM_CAT_TECH,
        NULL,
        "M0,-86 L42,-62 L42,-14 L0,10 L-42,-14 L-42,-62 Z "
        "M-42,-14 L0,10 L0,58 L-42,82 L-84,58 L-84,10 Z "
        "M42,-14 L84,10 L84,58 L42,82 L0,58 L0,10 Z",
        8.0, 0
    },
    {
        "tech_brackets", "HUD Brackets", SYM_CAT_TECH,
        NULL,
        "M-86,-42 L-86,-86 L-42,-86 "
        "M42,-86 L86,-86 L86,-42 "
        "M-86,42 L-86,86 L-42,86 "
        "M42,86 L86,86 L86,42",
        11.0, 0
    },
    {
        "tech_plate", "Cyber Plate", SYM_CAT_TECH,
        "M-62,-84 L86,-84 L86,56 L58,84 L-86,84 L-86,-56 Z",
        NULL, 6.0, 0
    },
    {
        "tech_barcode", "Data Barcode", SYM_CAT_TECH,
        "M-88,-66 L-72,-66 L-72,66 L-88,66 Z "
        "M-60,-66 L-52,-66 L-52,66 L-60,66 Z "
        "M-40,-66 L-18,-66 L-18,66 L-40,66 Z "
        "M-6,-66 L4,-66 L4,66 L-6,66 Z "
        "M16,-66 L32,-66 L32,66 L16,66 Z "
        "M44,-66 L52,-66 L52,66 L44,66 Z "
        "M64,-66 L88,-66 L88,66 L64,66 Z",
        NULL, 5.0, 0
    },
    {
        "tech_antenna", "Broadcast Tower", SYM_CAT_TECH,
        "M0,-52 C10,-52 18,-44 18,-34 C18,-24 10,-16 0,-16 C-10,-16 -18,-24 -18,-34 C-18,-44 -10,-52 0,-52 Z",
        "M0,-16 L0,88 M-38,88 L0,6 L38,88 M-22,52 L22,52 "
        "M-36,-66 C-54,-48 -54,-20 -36,-2 M36,-66 C54,-48 54,-20 36,-2 "
        "M-58,-86 C-88,-56 -88,-12 -58,18 M58,-86 C88,-56 88,-12 58,18",
        8.0, 0
    },
    {
        "tech_atom", "Atomic Orbit", SYM_CAT_TECH,
        "M0,-16 C8.8,-16 16,-8.8 16,0 C16,8.8 8.8,16 0,16 C-8.8,16 -16,8.8 -16,0 C-16,-8.8 -8.8,-16 0,-16 Z",
        "M0,-32 C50,-32 90,-18 90,0 C90,18 50,32 0,32 C-50,32 -90,18 -90,0 C-90,-18 -50,-32 0,-32 Z "
        "M-28,-16 C-4,-60 32,-86 48,-76 C64,-66 56,-22 32,20 C8,62 -28,86 -44,76 C-60,66 -52,26 -28,-16 Z "
        "M28,-16 C52,26 60,66 44,76 C28,86 -8,62 -32,20 C-56,-22 -64,-66 -48,-76 C-32,-86 4,-60 28,-16 Z",
        6.0, 0
    },
    {
        "tech_code", "Code Tag </>", SYM_CAT_TECH,
        NULL,
        "M-42,-44 L-88,0 L-42,44 M42,-44 L88,0 L42,44 M18,-68 L-18,68",
        13.0, 0
    },
    {
        "tech_lock", "Encrypted Lock", SYM_CAT_TECH,
        "M-64,-12 L64,-12 L64,86 L-64,86 Z "
        "M0,16 C11,16 18,24 18,34 C18,41 14,47 8,50 L14,70 L-14,70 L-8,50 C-14,47 -18,41 -18,34 C-18,24 -11,16 0,16 Z",
        "M-40,-12 L-40,-46 C-40,-72 -22,-88 0,-88 C22,-88 40,-72 40,-46 L40,-12",
        14.0, 0
    },
    {
        "tech_battery", "Power Cell", SYM_CAT_TECH,
        "M-64,-34 L-32,-34 L-32,34 L-64,34 Z "
        "M-20,-34 L12,-34 L12,34 L-20,34 Z "
        "M24,-34 L56,-34 L56,34 L24,34 Z "
        "M76,-22 L92,-22 L92,22 L76,22 Z",
        "M-80,-52 L76,-52 L76,52 L-80,52 Z",
        9.0, 0
    },

    /* ---------------------- VAPORWAVE SYMBOLS (20) ---------------------- */
    {
        "vapor_sun", "Outrun Sliced Sun", SYM_CAT_VAPOR,
        /* Top solid dome down to y=8 */
        "M-87,8 C-90,-44 -50,-88 0,-88 C50,-88 90,-44 87,8 Z "
        /* Slice 1 (y=16..30) */
        "M-85,16 L85,16 L80,30 L-80,30 Z "
        /* Slice 2 (y=39..52) */
        "M-75,39 L75,39 L67,52 L-67,52 Z "
        /* Slice 3 (y=62..72) */
        "M-58,62 L58,62 L46,72 L-46,72 Z "
        /* Bottom cap (y=81..88) */
        "M-32,81 L32,81 C18,86 8,88 0,88 C-8,88 -18,86 -32,81 Z",
        NULL, 5.0, 0
    },
    {
        "vapor_grid", "Perspective Grid", SYM_CAT_VAPOR,
        NULL,
        "M-94,-78 L94,-78 M-94,-52 L94,-52 M-94,-20 L94,-20 M-94,20 L94,20 M-94,68 L94,68 "
        "M0,-78 L0,84 "
        "M-22,-78 L-48,84 M22,-78 L48,84 "
        "M-46,-78 L-94,84 M46,-78 L94,84 "
        "M-70,-78 L-94,-10 M70,-78 L94,-10",
        5.5, 0
    },
    {
        "vapor_palm", "Palm Tree", SYM_CAT_VAPOR,
        /* Trunk */
        "M-14,92 C-10,44 -2,2 8,-34 L22,-32 C12,6 6,46 8,92 Z "
        /* 5 fronds fanning from crown (14, -34) */
        "M14,-34 C-18,-78 -62,-76 -90,-44 C-56,-56 -24,-48 6,-24 Z "
        "M12,-36 C-28,-48 -68,-26 -86,10 C-56,-12 -24,-22 10,-22 Z "
        "M16,-36 C16,-78 48,-90 88,-72 C56,-72 34,-58 22,-30 Z "
        "M18,-34 C54,-56 84,-42 94,-8 C68,-26 42,-28 16,-24 Z "
        "M14,-38 C-8,-88 18,-96 48,-88 C26,-80 18,-60 18,-32 Z",
        NULL, 5.0, 0
    },
    {
        "vapor_mountains", "Twin Peaks", SYM_CAT_VAPOR,
        "M-94,76 L-34,-66 L6,18 L44,-48 L94,76 Z",
        "M-34,-66 L-24,-10 L-44,24 L-18,76 M44,-48 L36,2 L58,34 L42,76",
        4.5, 0
    },
    {
        "vapor_checker", "Checkerboard", SYM_CAT_VAPOR,
        "M-80,-80 L-40,-80 L-40,-40 L-80,-40 Z M0,-80 L40,-80 L40,-40 L0,-40 Z "
        "M-40,-40 L0,-40 L0,0 L-40,0 Z M40,-40 L80,-40 L80,0 L40,0 Z "
        "M-80,0 L-40,0 L-40,40 L-80,40 Z M0,0 L40,0 L40,40 L0,40 Z "
        "M-40,40 L0,40 L0,80 L-40,80 Z M40,40 L80,40 L80,80 L40,80 Z",
        "M-80,-80 L80,-80 L80,80 L-80,80 Z",
        4.0, 0
    },
    {
        "vapor_column", "Roman Pillar", SYM_CAT_VAPOR,
        /* Capital + abacus */
        "M-72,-88 L72,-88 L72,-72 L-72,-72 Z "
        "M-60,-72 C-76,-72 -82,-54 -66,-44 L66,-44 C82,-54 76,-72 60,-72 Z "
        /* Shaft with 3 fluted cutouts */
        "M-46,-40 L46,-40 L50,62 L-50,62 Z "
        "M-28,-28 L-16,-28 L-18,50 L-30,50 Z "
        "M-6,-28 L6,-28 L6,50 L-6,50 Z "
        "M16,-28 L28,-28 L30,50 L18,50 Z "
        /* Base plinth */
        "M-62,66 L62,66 L62,78 L-62,78 Z "
        "M-74,78 L74,78 L74,90 L-74,90 Z",
        NULL, 4.5, 0
    },
    {
        "vapor_globe", "Wireframe Globe", SYM_CAT_VAPOR,
        NULL,
        "M0,-86 C47.5,-86 86,-47.5 86,0 C86,47.5 47.5,86 0,86 C-47.5,86 -86,47.5 -86,0 C-86,-47.5 -47.5,-86 0,-86 Z "
        "M0,-86 C26,-86 46,-47.5 46,0 C46,47.5 26,86 0,86 C-26,86 -46,47.5 -46,0 C-46,-47.5 -26,-86 0,-86 Z "
        "M0,-86 L0,86 M-86,0 L86,0 "
        "M-75,-42 Q0,-26 75,-42 M-75,42 Q0,26 75,42",
        5.5, 0
    },
    {
        "vapor_crystal", "Synth Crystal", SYM_CAT_VAPOR,
        "M0,-94 L62,-26 L0,94 L-62,-26 Z",
        "M0,-94 L0,94 M-62,-26 L62,-26 M-28,-26 L0,-94 L28,-26 M-28,-26 L0,94 L28,-26",
        4.5, 0
    },
    {
        "vapor_cassette", "Cassette Tape", SYM_CAT_VAPOR,
        "M-88,-58 L88,-58 L88,58 L-88,58 Z "
        "M-72,-42 L72,-42 L72,18 L-72,18 Z "
        "M-36,-22 C-27,-22 -20,-15 -20,-6 C-20,3 -27,10 -36,10 C-45,10 -52,3 -52,-6 C-52,-15 -45,-22 -36,-22 Z "
        "M36,-22 C45,-22 52,-15 52,-6 C52,3 45,10 36,10 C27,10 20,3 20,-6 C20,-15 27,-22 36,-22 Z "
        "M-46,32 L46,32 L58,58 L-58,58 Z",
        "M-18,-6 L18,-6",
        5.5, 0
    },
    {
        "vapor_window", "90s Retro Window", SYM_CAT_VAPOR,
        "M-88,-72 L88,-72 L88,72 L-88,72 Z "
        "M-78,-36 L78,-36 L78,62 L-78,62 Z "
        "M58,-62 L74,-62 L74,-46 L58,-46 Z "
        "M36,-62 L52,-62 L52,-46 L36,-46 Z",
        "M-76,-54 L14,-54",
        6.0, 0
    },
    {
        "vapor_floppy", "Floppy Disk", SYM_CAT_VAPOR,
        "M-80,-82 L54,-82 L80,-56 L80,82 L-80,82 Z "
        "M-42,-82 L36,-82 L36,-28 L-42,-28 Z "
        "M12,-74 L26,-74 L26,-38 L12,-38 Z "
        "M-56,2 L56,2 L56,72 L-56,72 Z",
        "M-42,24 L42,24 M-42,46 L42,46",
        4.5, 0
    },
    {
        "vapor_dolphin", "Vapor Dolphin", SYM_CAT_VAPOR,
        "M-86,44 C-78,6 -52,-38 -10,-52 C14,-60 32,-68 24,-84 C44,-72 52,-54 50,-40 "
        "C72,-30 88,-16 94,-2 C78,-2 68,2 58,8 C48,26 24,42 2,42 "
        "C12,56 20,70 10,82 C0,68 -8,56 -18,46 C-42,48 -62,56 -72,76 "
        "C-82,68 -88,58 -86,44 Z",
        NULL, 5.0, 0
    },
    {
        "vapor_sunburst", "Retro Sunburst", SYM_CAT_VAPOR,
        "M0,-10 L-10,-92 L10,-92 Z "
        "M0,-10 L38,-84 L54,-74 Z "
        "M0,-10 L74,-54 L84,-38 Z "
        "M0,-10 L92,-10 L92,10 Z "
        "M0,-10 L84,38 L74,54 Z "
        "M0,-10 L54,74 L38,84 Z "
        "M0,-10 L10,92 L-10,92 Z "
        "M0,-10 L-38,84 L-54,74 Z "
        "M0,-10 L-74,54 L-84,38 Z "
        "M0,-10 L-92,10 L-92,-10 Z "
        "M0,-10 L-84,-38 L-74,-54 Z "
        "M0,-10 L-54,-74 L-38,-84 Z",
        NULL, 4.5, 0
    },
    {
        "vapor_wave", "Synth Waveform", SYM_CAT_VAPOR,
        NULL,
        "M-92,-38 C-62,-82 -32,-82 0,-38 C32,6 62,6 92,-38 "
        "M-92,0 C-62,-44 -32,-44 0,0 C32,44 62,44 92,0 "
        "M-92,38 C-62,-6 -32,-6 0,38 C32,82 62,82 92,38",
        9.0, 0
    },
    {
        "vapor_portal", "Synth Portal", SYM_CAT_VAPOR,
        NULL,
        "M-84,86 L-84,-6 C-84,-56 -46,-88 0,-88 C46,-88 84,-56 84,-6 L84,86 "
        "M-56,86 L-56,-4 C-56,-38 -32,-60 0,-60 C32,-60 56,-38 56,-4 L56,86 "
        "M-28,86 L-28,-2 C-28,-20 -16,-32 0,-32 C16,-32 28,-20 28,-2 L28,86 "
        "M-92,86 L92,86",
        8.5, 0
    },
    {
        "vapor_sparkles", "Sparkle Trio", SYM_CAT_VAPOR,
        "M-16,-78 Q-6,-14 50,-4 Q-6,6 -16,70 Q-26,6 -82,-4 Q-26,-14 -16,-78 Z "
        "M58,-86 Q63,-54 92,-49 Q63,-44 58,-12 Q53,-44 24,-49 Q53,-54 58,-86 Z "
        "M52,18 Q56,42 80,46 Q56,50 52,74 Q48,50 24,46 Q48,42 52,18 Z",
        NULL, 4.5, 0
    },
    {
        "vapor_bust", "Classical Bust", SYM_CAT_VAPOR,
        "M-62,88 L-56,58 C-40,48 -24,42 -20,26 L-24,10 C-38,-2 -44,-22 -42,-42 "
        "C-40,-70 -18,-90 10,-90 C36,-90 54,-70 50,-44 C56,-38 58,-28 50,-22 "
        "L58,-8 L48,-2 L50,12 C46,24 34,28 24,28 L28,44 C46,50 58,60 64,88 Z",
        NULL, 5.0, 0
    },
    {
        "vapor_pyramid", "Synth Pyramid", SYM_CAT_VAPOR,
        "M0,-88 L22,-48 L-22,-48 Z "
        "M-28,-38 L28,-38 L46,-4 L-46,-4 Z "
        "M-52,6 L52,6 L70,40 L-70,40 Z "
        "M-76,50 L76,50 L92,82 L-92,82 Z",
        NULL, 5.0, 0
    },
    {
        "vapor_car", "Outrun Wedge", SYM_CAT_VAPOR,
        "M-88,22 L-72,-18 L-48,-50 L48,-50 L72,-18 L88,22 L88,52 L68,52 L68,72 L44,72 L44,52 "
        "L-44,52 L-44,72 L-68,72 L-68,52 L-88,52 Z "
        "M-40,-38 L40,-38 L56,-16 L-56,-16 Z "
        "M-74,10 L-26,10 L-26,28 L-74,28 Z "
        "M26,10 L74,10 L74,28 L26,28 Z",
        "M-16,19 L16,19",
        5.0, 0
    },
    {
        "vapor_horizon", "Rising Horizon", SYM_CAT_VAPOR,
        "M-68,6 C-68,-34 -38,-66 0,-66 C38,-66 68,-34 68,6 Z "
        "M-92,16 L92,16 L92,26 L-92,26 Z "
        "M-64,38 L64,38 L64,48 L-64,48 Z "
        "M-40,60 L40,60 L40,70 L-40,70 Z",
        NULL, 5.0, 0
    },

    /* ---------------------- CYBERPUNK 2077 SYMBOLS (24) ---------------------- */
    {
        "cyber_oni", "Cyber Oni Mask", SYM_CAT_CYBER,
        /* Horned demonic samurai mask with glowing eye slits, nose, and fanged jaw cutouts */
        "M-36,-48 L-66,-94 L-18,-62 L0,-68 L18,-62 L66,-94 L36,-48 "
        "L78,-22 L84,22 L56,74 L24,92 L-24,92 L-56,74 L-84,22 L-78,-22 Z "
        /* Left & right angular cyber-eyes */
        "M-56,-14 L-16,-2 L-26,14 L-58,4 Z "
        "M56,-14 L58,4 L26,14 L16,-2 Z "
        /* Nose bridge */
        "M0,12 L10,32 L-10,32 Z "
        /* Snarling fanged mouth cutout */
        "M-46,48 L-28,44 L-22,60 L-12,44 L12,44 L22,60 L28,44 L46,48 "
        "L38,72 L22,68 L14,56 L-14,56 L-22,68 L-38,72 Z",
        "M-30,-40 L0,-28 L30,-40",
        5.0, 0
    },
    {
        "cyber_katana", "Thermal Katana", SYM_CAT_CYBER,
        /* Curved blade + tsuba guard + wrapped hilt */
        "M88,-90 C54,-66 10,-26 -30,18 L-16,32 C26,-8 64,-52 88,-90 Z "
        "M-46,8 L-2,52 L-12,62 L-56,18 Z "
        "M-46,34 L-32,48 L-76,90 L-90,76 Z",
        "M-54,48 L-42,60 M-66,60 L-54,72 M-78,72 L-66,84",
        4.5, 0
    },
    {
        "cyber_mantis", "Mantis Blade", SYM_CAT_CYBER,
        /* Articulated forearm housing + razor curved mantis blade */
        "M-88,58 L-48,18 L-18,34 L-38,68 L-78,86 Z "
        "M-46,12 C-10,-40 38,-78 92,-90 C68,-44 34,-6 -16,28 Z "
        "M-20,-12 L44,-56 L22,-22 Z",
        "M-66,46 L-34,62 M-32,20 L10,-10",
        5.0, 0
    },
    {
        "cyber_shard", "Biochip Shard", SYM_CAT_CYBER,
        /* Chamfered Relic data shard with notch & gold-style contact cutouts */
        "M-54,-88 L34,-88 L64,-58 L64,88 L-64,88 L-64,-52 L-54,-62 Z "
        "M-36,-42 L36,-42 L36,24 L-36,24 Z "
        "M-46,44 L-30,44 L-30,72 L-46,72 Z "
        "M-20,44 L-4,44 L-4,72 L-20,72 Z "
        "M6,44 L22,44 L22,72 L6,72 Z "
        "M32,44 L48,44 L48,72 L32,72 Z",
        "M-18,-24 L18,-24 L18,8 L-18,8 Z",
        5.0, 0
    },
    {
        "cyber_netrunner", "Netrunner Visor", SYM_CAT_CYBER,
        /* Head silhouette with heavy angled BD/Netrunner visor & neural jack ports */
        "M0,-90 C44,-90 68,-60 66,-22 L78,-16 L78,10 L62,16 L54,54 L28,88 L-28,88 L-54,54 L-62,16 L-78,10 L-78,-16 L-66,-22 C-68,-60 -44,-90 0,-90 Z "
        "M-62,-18 L62,-18 L52,16 L14,16 L0,4 L-14,16 L-52,16 Z "
        "M-26,48 L26,48 L18,60 L-18,60 Z",
        "M-38,-2 L-12,-2 M12,-2 L38,-2 M-54,32 L-26,32 M26,32 L54,32",
        5.5, 0
    },
    {
        "cyber_corp_tree", "Arasaka", SYM_CAT_CORPS,
        /* Official Cyberpunk 2077 Arasaka crest: thin outer ring + 3 large solid discs + straight Y-forked trunk */
        "M0,-90 C49.7,-90 90,-49.7 90,0 C90,49.7 49.7,90 0,90 C-49.7,90 -90,49.7 -90,0 C-90,-49.7 -49.7,-90 0,-90 Z "
        "M0,-77 C42.5,-77 77,-42.5 77,0 C77,42.5 42.5,77 0,77 C-42.5,77 -77,42.5 -77,0 C-77,-42.5 -42.5,-77 0,-77 Z "
        "M0,-60 C13.8,-60 25,-48.8 25,-35 C25,-21.2 13.8,-10 0,-10 C-13.8,-10 -25,-21.2 -25,-35 C-25,-48.8 -13.8,-60 0,-60 Z "
        "M-44,-26 C-30.7,-26 -20,-15.3 -20,-2 C-20,11.3 -30.7,22 -44,22 C-57.3,22 -68,11.3 -68,-2 C-68,-15.3 -57.3,-26 -44,-26 Z "
        "M44,-26 C57.3,-26 68,-15.3 68,-2 C68,11.3 57.3,22 44,22 C30.7,22 20,11.3 20,-2 C20,-15.3 30.7,-26 44,-26 Z "
        "M-6.5,-10 L6.5,-10 L6.5,26.5 L23.0,10.5 L31.5,19.0 L6.5,44.0 L6.5,66 L-6.5,66 "
        "L-6.5,44.0 L-31.5,19.0 L-23.0,10.5 L-6.5,26.5 Z",
        NULL, 5.0, 0
    },
    {
        "cyber_merc_wing", "Merc Chevron", SYM_CAT_CYBER,
        /* Sharp tactical winged chevron emblem */
        "M0,-76 L92,-22 L76,0 L0,-44 L-76,0 L-92,-22 Z "
        "M0,-26 L80,22 L66,42 L0,4 L-66,42 L-80,22 Z "
        "M0,24 L54,56 L40,76 L0,52 L-40,76 L-54,56 Z",
        NULL, 5.0, 0
    },
    {
        "cyber_trauma", "Trauma Med", SYM_CAT_CYBER,
        /* Chamfered tactical med cross with ECG heartbeat trace cutout */
        "M-32,-88 L32,-88 L32,-32 L88,-32 L88,32 L32,32 L32,88 L-32,88 L-32,32 L-88,32 L-88,-32 L-32,-32 Z "
        "M-72,-6 L-30,-6 L-18,-36 L-4,26 L12,-52 L26,12 L38,-6 L72,-6 "
        "L72,8 L44,8 L28,36 L14,-18 L-2,54 L-18,-8 L-24,8 L-72,8 Z",
        NULL, 5.0, 0
    },
    {
        "cyber_spine", "Sandevistan Spine", SYM_CAT_CYBER,
        /* Segmented cybernetic spinal implant */
        "M-28,-88 L28,-88 L36,-64 L-36,-64 Z "
        "M-42,-54 L42,-54 L34,-30 L-34,-30 Z "
        "M-48,-20 L48,-20 L40,4 L-40,4 Z "
        "M-42,14 L42,14 L34,38 L-34,38 Z "
        "M-34,48 L34,48 L24,72 L-24,72 Z "
        "M-16,80 L16,80 L10,94 L-10,94 Z",
        "M0,-88 L0,90 M-58,-42 L-42,-42 M42,-42 L58,-42 M-64,-8 L-48,-8 M48,-8 L64,-8 M-58,26 L-42,26 M42,26 L58,26",
        6.0, 0
    },
    {
        "cyber_optics", "Kiroshi Optics", SYM_CAT_CYBER,
        /* Asymmetric targeting cyber-eye iris */
        "M0,-30 C16.6,-30 30,-16.6 30,0 C30,16.6 16.6,30 0,30 C-16.6,30 -30,16.6 -30,0 C-30,-16.6 -16.6,-30 0,-30 Z "
        "M0,-12 C6.6,-12 12,-6.6 12,0 C12,6.6 6.6,12 0,12 C-6.6,12 -12,6.6 -12,0 C-12,-6.6 -6.6,-12 0,-12 Z",
        "M-78,-42 L-42,-78 L42,-78 L78,-42 L78,42 L42,78 L-42,78 L-78,42 Z "
        "M0,-58 C32,-58 58,-32 58,0 C58,32 32,58 0,58 C-32,58 -58,32 -58,0 C-58,-32 -32,-58 0,-58 Z "
        "M-94,0 L-58,0 M58,0 L94,0 M0,-94 L0,-58 M0,58 L0,94",
        6.5, 0
    },
    {
        "cyber_jack", "Neural Link", SYM_CAT_CYBER,
        /* Personal link interface plug & cable */
        "M-22,-92 L22,-92 L22,-58 L-22,-58 Z "
        "M-38,-50 L38,-50 L38,6 L22,26 L-22,26 L-38,6 Z "
        "M-16,-36 L16,-36 L16,-18 L-16,-18 Z "
        "M-14,34 L14,34 L14,52 L-14,52 Z",
        "M-10,-92 L-10,-58 M10,-92 L10,-58 M0,52 L0,92 M-32,72 L32,72",
        7.5, 0
    },
    {
        "cyber_daemon", "Quickhack Glyph", SYM_CAT_CYBER,
        /* Angular Breach Protocol quickhack node */
        "M0,-24 L22,0 L0,24 L-22,0 Z",
        "M0,-90 L78,-45 L78,45 L0,90 L-78,45 L-78,-45 Z "
        "M0,-58 L50,-29 L50,29 L0,58 L-50,29 L-50,-29 Z "
        "M0,-90 L0,-24 M78,45 L22,0 M-78,45 L-22,0",
        7.5, 0
    },
    {
        "cyber_blackwall", "Blackwall Breach", SYM_CAT_CYBER,
        /* Fractured digital firewall barrier with jagged glitch slices */
        "M-88,-76 L88,-76 L88,-54 L-88,-54 Z "
        "M-68,-44 L94,-44 L94,-24 L-68,-24 Z "
        "M-94,-14 L46,-14 L62,8 L-94,8 Z "
        "M-38,18 L92,18 L92,38 L-38,38 Z "
        "M-88,48 L70,48 L70,74 L-88,74 Z "
        "M-18,-76 L14,-76 L-12,74 L-40,74 Z",
        NULL, 5.0, 0
    },
    {
        "cyber_spider", "Flathead Bot", SYM_CAT_CYBER,
        /* Angular tactical cyber-arachnid recon bot */
        "M0,-56 L26,-32 L26,28 L0,56 L-26,28 L-26,-32 Z "
        "M-12,-20 L12,-20 L12,4 L-12,4 Z",
        "M-26,-26 L-64,-68 L-88,-42 "
        "M26,-26 L64,-68 L88,-42 "
        "M-26,-6 L-76,-20 L-92,14 "
        "M26,-6 L76,-20 L92,14 "
        "M-26,14 L-72,30 L-88,72 "
        "M26,14 L72,30 L88,72 "
        "M-18,38 L-48,74 L-38,92 "
        "M18,38 L48,74 L38,92",
        7.5, 0
    },
    {
        "cyber_hand", "Chrome Hand", SYM_CAT_CYBER,
        /* Segmented cybernetic prosthetic hand */
        "M-46,-14 L42,-14 L42,52 L24,88 L-30,88 L-46,52 Z "
        "M-44,-72 L-26,-72 L-26,-22 L-44,-22 Z "
        "M-18,-88 L0,-88 L0,-22 L-18,-22 Z "
        "M8,-84 L26,-84 L26,-22 L8,-22 Z "
        "M34,-66 L50,-66 L50,-14 L34,-14 Z "
        "M-78,8 L-54,-8 L-54,34 L-72,42 Z",
        "M-36,14 L32,14 M-26,38 L22,38",
        5.0, 0
    },
    {
        "cyber_pistol", "Smart Pistol", SYM_CAT_CYBER,
        /* Blocky futuristic Cyberpunk sidearm silhouette */
        "M-88,-48 L72,-48 L90,-30 L90,-4 L20,-4 L10,18 L-20,18 L-40,78 L-78,78 L-56,12 L-88,12 Z "
        "M-14,-4 L2,-4 L-4,12 L-18,12 Z "
        "M-68,-34 L38,-34 L38,-22 L-68,-22 Z",
        NULL, 5.0, 0
    },
    {
        "cyber_bike", "Cyber Superbike", SYM_CAT_CYBER,
        /* Low-slung Akira/Yaiba Kusanagi-style futuristic motorcycle */
        "M-56,22 C-37,22 -22,37 -22,56 C-22,75 -37,90 -56,90 C-75,90 -90,75 -90,56 C-90,37 -75,22 -56,22 Z "
        "M-56,40 C-47,40 -40,47 -40,56 C-40,65 -47,72 -56,72 C-65,72 -72,65 -72,56 C-72,47 -65,40 -56,40 Z "
        "M58,22 C77,22 92,37 92,56 C92,75 77,90 58,90 C39,90 24,75 24,56 C24,37 39,22 58,22 Z "
        "M58,40 C67,40 74,47 74,56 C74,65 67,72 58,72 C49,72 42,65 42,56 C42,47 49,40 58,40 Z "
        "M-82,14 L-36,-18 L12,-14 L46,-46 L86,-10 L62,14 L22,42 L-30,42 L-48,18 Z",
        "M-14,-2 L36,-28",
        5.5, 0
    },
    {
        "cyber_skyline", "Megabuilding", SYM_CAT_CYBER,
        /* Brutalist Night City megabuilding skyline */
        "M-88,88 L-88,-16 L-56,-34 L-56,88 Z "
        "M-46,88 L-46,-62 L-20,-78 L20,-78 L46,-62 L46,88 Z "
        "M-28,-46 L28,-46 L28,-32 L-28,-32 Z "
        "M-28,-16 L28,-16 L28,-2 L-28,-2 Z "
        "M-28,14 L28,14 L28,28 L-28,28 Z "
        "M-28,44 L28,44 L28,58 L-28,58 Z "
        "M56,88 L56,-28 L88,-10 L88,88 Z",
        "M0,-78 L0,-96 M-22,-78 L-22,-90 M22,-78 L22,-90",
        5.5, 0
    },
    {
        "cyber_tarot", "Tarot Frame", SYM_CAT_CYBER,
        /* Geometric Major Arcana card frame with top/bottom stars */
        "M0,-62 L10,-46 L0,-30 L-10,-46 Z "
        "M0,30 L10,46 L0,62 L-10,46 Z",
        "M-66,-90 L66,-90 L66,90 L-66,90 Z "
        "M-54,-78 L54,-78 L54,78 L-54,78 Z "
        "M-54,-52 L-28,-78 M54,-52 L28,-78 M-54,52 L-28,78 M54,52 L28,78 "
        "M0,-24 L26,0 L0,24 L-26,0 Z",
        5.5, 0
    },
    {
        "cyber_wolf", "Nomad Wolf", SYM_CAT_CYBER,
        /* Sharp angular geometric wolf head emblem */
        "M-48,-88 L-16,-44 L16,-44 L48,-88 L64,-24 L82,6 L56,42 L26,88 L0,74 L-26,88 L-56,42 L-82,6 L-64,-24 Z "
        "M-46,-16 L-14,-4 L-26,12 L-50,4 Z "
        "M46,-16 L50,4 L26,12 L14,-4 Z "
        "M0,26 L16,44 L0,58 L-16,44 Z",
        NULL, 5.0, 0
    },
    {
        "cyber_dragon", "Neon Dragon", SYM_CAT_CYBER,
        /* Angular Tyger-style cyber dragon head profile */
        "M-84,-68 L-34,-54 L-12,-86 L8,-48 L48,-40 L90,-10 L62,10 L86,28 L34,36 L44,54 L-8,48 "
        "L-24,86 L-48,46 L-86,58 L-58,12 L-84,-18 L-48,-24 Z "
        "M6,-24 L38,-14 L22,2 L2,-8 Z",
        NULL, 5.0, 0
    },
    {
        "cyber_eddie", "Eurodollar €$", SYM_CAT_CYBER,
        /* Official Cyberpunk 2077 Eurodollar UI icon:
           chunky rounded-geometric €$ (with short top/bottom $ ticks & double € bars)
           inside broken hexagonal bracket frame (supports two-tone cyan+yellow in Fill+Outline mode!) */
        /* Bold € glyph (single non-self-intersecting silhouette) */
        "M-49,17 L-49,11 L-57,11 L-57,3 L-49,3 L-49,-3 L-57,-3 L-57,-11 L-49,-11 L-49,-17 "
        "C-49,-28 -44,-35 -33,-35 L-24,-35 C-14,-35 -8,-30 -8,-21 L-8,-14 L-19,-14 L-19,-20 "
        "C-19,-23 -21,-24 -25,-24 L-32,-24 C-36,-24 -38,-21 -38,-16 L-38,-11 L-24,-11 L-24,-3 "
        "L-38,-3 L-38,3 L-24,3 L-24,11 L-38,11 L-38,16 C-38,21 -36,24 -32,24 L-25,24 "
        "C-21,24 -19,23 -19,20 L-19,14 L-8,14 L-8,21 C-8,30 -14,35 -24,35 L-33,35 C-44,35 -49,28 -49,17 Z "
        /* Bold $ glyph with short top & bottom stem ticks and clean interior */
        "M42,-14 L42,-20 C42,-23 39,-24 35,-24 L25,-24 C21,-24 19,-22 19,-18 L19,-14 "
        "C19,-10 22,-8 28,-6 L37,-4 C49,-1 54,5 54,16 L54,18 C54,29 48,35 37,35 L35,35 "
        "L35,46 L25,46 L25,35 L22,35 C12,35 6,29 6,19 L6,12 L17,12 L17,18 C17,22 20,24 24,24 "
        "L35,24 C40,24 42,22 42,17 L42,14 C42,10 39,8 33,6 L23,4 C12,1 6,-5 6,-15 L6,-18 "
        "C6,-29 12,-35 23,-35 L25,-35 L25,-46 L35,-46 L35,-35 L38,-35 C48,-35 53,-29 53,-20 L53,-14 Z",
        /* Broken hexagonal outer bracket frame + top/bottom chevrons */
        "M-18,-76 L0,-89 L18,-76 "
        "M-18,76 L0,89 L18,76 "
        "M-58,-62 L-82,-47 L-82,47 L-58,62 "
        "M58,-62 L82,-47 L82,47 L58,62",
        9.5, 0
    },
    {
        "cyber_glitch_skull", "Glitch Skull", SYM_CAT_CYBER,
        /* Horizontally sliced/offset cyber-skull */
        "M-4,-90 C44,-90 70,-64 74,-34 L-76,-34 C-72,-64 -48,-90 -4,-90 Z "
        "M-62,-24 L86,-24 L80,20 L-66,20 Z "
        "M-36,-10 L-8,-10 L-12,10 L-40,10 Z "
        "M26,-10 L54,-10 L50,10 L22,10 Z "
        "M-80,30 L52,30 L42,58 L-68,58 Z "
        "M-48,68 L-28,68 L-28,88 L-48,88 Z "
        "M-16,68 L4,68 L4,88 L-16,88 Z "
        "M16,68 L36,68 L36,88 L16,88 Z",
        NULL, 5.0, 0
    },
    {
        "cyber_hud_bar", "HUD Telemetry", SYM_CAT_CYBER,
        /* Slanted Cyberpunk 2077 corner HUD bar + segmented pips */
        "M-90,-36 L68,-36 L88,-16 L88,-4 L-90,-4 Z "
        "M-90,10 L-56,10 L-46,34 L-90,34 Z "
        "M-44,10 L-10,10 L0,34 L-34,34 Z "
        "M2,10 L36,10 L46,34 L12,34 Z "
        "M48,10 L76,10 L86,34 L58,34 Z",
        "M-90,-52 L24,-52 M-90,50 L88,50",
        6.0, 0
    },

    /* ---------------------- CYBERPUNK 2077 CORPORATIONS (13 + Arasaka = 14) ---------------------- */
    {
        "corp_militech", "Militech", SYM_CAT_CORPS,
        /* Official CP2077 Militech square emblem: bold square with tapered V-shield M cutout */
        "M-86,-86 L86,-86 L86,86 L-86,86 Z "
        /* Tapered M cutout matching Militech_Logo_CP2077.png: wide top shoulders angling into V-base */
        "M-64,-62 L-38,-62 L0,-4 L38,-62 L64,-62 L44,58 L18,58 L30,-10 L0,34 L-30,-10 L-18,58 L-44,58 Z",
        NULL, 5.0, 0
    },
    {
        "corp_biotechnica", "Biotechnica", SYM_CAT_CORPS,
        /* Official CP2077 Biotechnica emblem: circular badge with crisp positive twin sprouting leaves */
        /* Left-side dark/hollow crescent ring framing the two bright organic leaves */
        "M0,-90 C-49.7,-90 -90,-49.7 -90,0 C-90,49.7 -49.7,90 0,90 C49.7,90 90,49.7 90,0 C90,-49.7 49.7,-90 0,-90 Z "
        "M0,-76 C-42,-76 -76,-42 -76,0 C-76,42 -42,76 0,76 C42,76 76,42 76,0 C76,-42 42,-76 0,-76 Z "
        /* Left curved sprout leaf */
        "M-62,-26 C-28,-26 -8,-8 -8,22 C-42,22 -62,4 -62,-26 Z "
        /* Top-right sprout tip */
        "M8,-68 C28,-66 44,-54 52,-38 C36,-22 20,-18 8,-18 Z "
        /* Main sweeping right leaf curving smoothly up from bottom stem */
        "M-6,68 C-6,26 14,4 50,-8 C60,-12 66,-18 70,-26 C72,-10 70,8 62,24 C48,50 22,64 -6,68 Z",
        NULL, 5.0, 0
    },
    {
        "corp_netwatch", "NetWatch", SYM_CAT_CORPS,
        /* Official CP2077 NetWatch peaked hexagonal shield + wireframe globe + bold horizontal center banner */
        /* Center solid NETWATCH horizontal bar */
        "M-90,-18 L90,-18 L90,18 L-90,18 Z "
        "M-78,-7 L-66,-7 L-66,7 L-78,7 Z M66,-7 L78,-7 L78,7 L66,7 Z",
        /* Peaked shield outline (broken cleanly around center bar) */
        "M-74,-22 L-74,-62 L0,-92 L74,-62 L74,-22 "
        "M-74,22 L-74,48 L0,92 L74,48 L74,22 "
        /* Upper & lower wireframe globe arcs + meridians */
        "M-56,-22 C-52,-54 -28,-74 0,-74 C28,-74 52,-54 56,-22 "
        "M-56,22 C-52,54 -28,74 0,74 C28,74 52,54 56,22 "
        "M-30,-22 C-26,-50 -14,-70 0,-74 C14,-70 26,-50 30,-22 "
        "M-30,22 C-26,50 -14,70 0,74 C14,70 26,50 30,22 "
        "M0,-74 L0,-22 M0,22 L0,74 "
        "M-46,-46 L46,-46 M-46,46 L46,46",
        6.5, 0
    },
    {
        "corp_petrochem", "Petrochem", SYM_CAT_CORPS,
        /* Official CP2077 Petrochem architectural geometric rectangle/prism logo */
        NULL,
        "M-84,-64 L84,-64 L84,64 L-84,64 Z "
        "M-84,-64 L38,64 "
        "M-84,-22 L-2,64 "
        "M14,26 L84,-42 "
        "M-14,-2 L46,-2",
        9.5, 0
    },
    {
        "corp_zetatech", "Zetatech", SYM_CAT_CORPS,
        /* Official CP2077 Zetatech aggressive razor-sharp italicized Z blade */
        "M-80,-56 L72,-74 L-26,34 L94,22 L-92,72 L24,-46 L-80,-56 Z",
        NULL, 5.0, 0
    },
    {
        "corp_orbital_air", "Orbital Air", SYM_CAT_CORPS,
        /* Official CP2077 Orbital Air soaring delta wing + curved orbital sweep + planet dot */
        /* Planet dot on lower orbit */
        "M-6,48 C2.8,48 10,55.2 10,64 C10,72.8 2.8,80 -6,80 C-14.8,80 -22,72.8 -22,64 C-22,55.2 -14.8,48 -6,48 Z "
        /* Sweeping delta spaceplane wedge pointing up-right */
        "M-6,-18 L86,-88 L56,24 L42,-4 L62,-56 L10,-12 Z",
        /* Sweeping orbital trajectory arcs */
        "M-74,-34 C-16,-48 56,-26 84,8 C72,34 38,54 -6,64 C-26,68 -46,74 -68,84",
        7.5, 0
    },
    {
        "corp_nightcorp", "Night Corp", SYM_CAT_CORPS,
        /* Official CP2077 Night Corp bold brutalist continuous NC monogram */
        "M-88,68 L-88,-68 L-48,-68 L42,26 L90,26 L90,68 L22,68 L-50,-8 L-50,68 Z "
        "M-6,-68 L90,-68 L90,-28 L26,-28 Z",
        NULL, 5.0, 0
    },
    {
        "corp_kiroshi", "Kiroshi Optics", SYM_CAT_CORPS,
        /* Official CP2077 Kiroshi circular optical lens with eccentric inner iris arc & horizontal bars */
        "M0,-62 C34.2,-62 62,-34.2 62,0 C62,34.2 34.2,62 0,62 C-34.2,62 -62,34.2 -62,0 C-62,-34.2 -34.2,-62 0,-62 Z "
        "M0,-44 C24.3,-44 44,-24.3 44,0 C44,24.3 24.3,44 0,44 C-24.3,44 -44,24.3 -44,0 C-44,-24.3 -24.3,-44 0,-44 Z "
        "M16,-30 C23.7,-30 30,-23.7 30,-16 C30,-8.3 23.7,-2 16,-2 C8.3,-2 2,-8.3 2,-16 C2,-23.7 8.3,-30 16,-30 Z",
        "M-94,-62 L-54,-62 M54,-62 L94,-62 "
        "M-94,62 L-54,62 M54,62 L94,62 "
        "M-28,6 C-24,24 -6,34 14,30",
        8.5, 0
    },
    {
        "corp_trauma_team", "Trauma Team", SYM_CAT_CORPS,
        /* Official CP2077 Trauma Team bold paramilitary medical cross + inner heart-pulse frame */
        "M-30,-88 L30,-88 L30,-30 L88,-30 L88,30 L30,30 L30,88 L-30,88 L-30,30 L-88,30 L-88,-30 L-30,-30 Z "
        "M-16,-70 L16,-70 L16,-16 L70,-16 L70,16 L16,16 L16,70 L-16,70 L-16,16 L-70,16 L-70,-16 L-16,-16 Z "
        "M-10,-46 L10,-46 L10,-10 L46,-10 L46,10 L10,10 L10,46 L-10,46 L-10,10 L-46,10 L-46,-10 L-10,-10 Z",
        NULL, 5.0, 0
    },
    {
        "corp_kang_tao", "Kang Tao", SYM_CAT_CORPS,
        /* Official CP2077 Kang Tao rectangular Chinese corporate seal stamp (康陶 clean non-overlapping block) */
        "M-90,-62 L90,-62 L90,46 L-90,46 Z "
        /* Left 康 stylized architectural cutouts (zero self-overlap) */
        "M-76,-48 L-10,-48 L-10,-36 L-62,-36 L-62,32 L-76,32 Z "
        "M-50,-24 L-12,-24 L-12,-12 L-28,-12 L-28,0 L-12,0 L-12,12 L-28,12 L-28,32 L-40,32 L-40,12 L-50,12 L-50,0 L-40,0 L-40,-12 L-50,-12 Z "
        /* Right 陶 stylized architectural cutouts */
        "M8,-48 L22,-48 L22,32 L8,32 Z "
        "M32,-48 L76,-48 L76,32 L62,32 L62,-34 L32,-34 Z "
        "M34,-20 L54,-20 L54,18 L34,18 Z",
        "M-90,66 L-28,66 M28,66 L90,66 M-14,66 L14,66",
        7.5, 0
    },
    {
        "corp_ncpd", "NCPD Badge", SYM_CAT_CORPS,
        /* Official CP2077 NCPD wide chamfered hexagonal badge + center bar + 3 isometric bottom cubes */
        "M-54,-66 L54,-66 L90,-34 L90,26 L0,84 L-90,26 L-90,-34 Z "
        "M-48,-54 L48,-54 L78,-28 L78,20 L0,70 L-78,20 L-78,-28 Z "
        /* Center police banner cutout/bar */
        "M-66,-18 L66,-18 L66,14 L-66,14 Z "
        "M-54,-8 L54,-8 L54,4 L-54,4 Z "
        /* 3 isometric city blocks in lower chevron */
        "M0,24 L14,32 L14,48 L0,56 L-14,48 L-14,32 Z "
        "M-22,22 L-10,28 L-10,42 L-22,48 L-34,42 L-34,28 Z "
        "M22,22 L34,28 L34,42 L22,48 L10,42 L10,28 Z",
        "M-42,-36 L42,-36",
        6.0, 0
    },
    {
        "corp_maxtac", "MaxTac", SYM_CAT_CORPS,
        /* Official CP2077 MaxTac half-organic / half-cybernetic skull + cyber-optic + top diamond reticle */
        /* Skull cranium & jaw (left rounded organic, right angular metallic faceplate) */
        "M-8,-66 C-48,-66 -66,-36 -64,4 C-64,22 -52,32 -44,40 L-40,74 L-26,74 L-26,56 L-14,56 L-14,74 "
        "L-2,74 L-2,56 L10,56 L10,74 L22,74 L22,56 L36,56 L42,40 L64,14 L64,-34 L34,-66 Z "
        /* Left dark organic eye socket */
        "M-48,-8 L-14,-8 L-18,14 L-46,12 Z "
        /* Right concentric circular cyber-optic sensor cutout */
        "M26,-16 C39,-16 48,-6 48,6 C48,18 39,28 26,28 C13,28 4,18 4,6 C4,-6 13,-16 26,-16 Z "
        "M26,-4 C31.5,-4 36,0.5 36,6 C36,11.5 31.5,16 26,16 C20.5,16 16,11.5 16,6 C16,0.5 20.5,-4 26,-4 Z "
        /* Nasal cavity */
        "M-2,24 L8,42 L-10,42 Z",
        /* Cyber seam line + top diamond reticle + HUD brackets */
        "M2,-66 L2,-16 L-8,20 L-8,54 "
        "M-16,-92 L0,-76 L16,-92 L0,-100 Z "
        "M46,-74 L84,-36 M74,18 L34,64 M-8,86 L0,80 L8,86",
        5.5, 0
    },
    {
        "corp_barghest", "BARGHEST", SYM_CAT_CORPS,
        /* Official CP2077 Phantom Liberty BARGHEST snarling angular Dogtown hound crest */
        "M-26,-88 L-6,-44 L16,-52 L60,-88 L50,-22 L62,16 L46,56 L18,86 L12,48 L-8,66 L-16,32 "
        "L-42,48 L-58,28 L-28,10 L-72,18 L-84,2 L-72,-14 L-82,-28 L-42,-42 L-30,-66 Z "
        /* Fierce slanted eye cutout */
        "M-18,-28 L12,-34 L2,-16 L-16,-14 Z "
        /* Snarling open fanged maw cutout */
        "M-66,-2 L-14,-6 L-20,10 L-32,2 L-40,14 L-50,4 L-60,12 Z",
        /* Vertical graffiti drip slashes under jaw */
        "M-24,42 L-24,84 M-4,56 L-4,92 M34,48 L34,88",
        5.5, 0
    },

    /* ---------------------- CYBERPUNK 2077 GANGS & FACTIONS (12) ---------------------- */
    {
        "gang_maelstrom", "Maelstrom", SYM_CAT_GANGS,
        /* Official CP2077 Maelstrom cyber-skull with 6 spider-optic eyes + 8 arched mechanical legs + M frame */
        /* Central cyber skull */
        "M0,-76 C28,-76 42,-52 42,-20 C42,4 32,16 26,28 L24,58 L14,58 L14,42 L4,42 L4,58 L-4,58 L-4,42 L-14,42 L-14,58 L-24,58 L-26,28 C-32,16 -42,4 -42,-20 C-42,-52 -28,-76 0,-76 Z "
        /* 6 clustered Maelstrom spider-optic cutouts */
        "M0,-54 C5,-54 9,-50 9,-45 C9,-40 5,-36 0,-36 C-5,-36 -9,-40 -9,-45 C-9,-50 -5,-54 0,-54 Z "
        "M-22,-42 C-17,-42 -13,-38 -13,-33 C-13,-28 -17,-24 -22,-24 C-27,-24 -31,-28 -31,-33 C-31,-38 -27,-42 -22,-42 Z "
        "M22,-42 C27,-42 31,-38 31,-33 C31,-28 27,-24 22,-24 C17,-24 13,-28 13,-33 C13,-38 17,-42 22,-42 Z "
        "M-14,-18 C-9,-18 -5,-14 -5,-9 C-5,-4 -9,0 -14,0 C-19,0 -23,-4 -23,-9 C-23,-14 -19,-18 -14,-18 Z "
        "M14,-18 C19,-18 23,-14 23,-9 C23,-4 19,0 14,0 C9,0 5,-4 5,-9 C5,-14 9,-18 14,-18 Z "
        "M0,4 L8,22 L-8,22 Z",
        /* 8 arched mechanical spider legs spreading out left & right */
        "M-36,-42 L-72,-66 L-92,-24 "
        "M36,-42 L72,-66 L92,-24 "
        "M-42,-20 L-82,-34 L-94,20 "
        "M42,-20 L82,-34 L94,20 "
        "M-38,2 L-78,6 L-84,64 "
        "M38,2 L78,6 L84,64 "
        "M-28,24 L-58,42 L-54,84 "
        "M28,24 L58,42 L54,84",
        7.5, 0
    },
    {
        "gang_tyger_claws", "Tyger Claws", SYM_CAT_GANGS,
        /* Official CP2077 Tyger Claws roaring Oni-Tiger head with flaring whisker-mane & fanged jaw */
        "M-54,-82 L-24,-54 L0,-66 L24,-54 L54,-82 L58,-38 L94,-24 L70,-4 L92,16 L58,24 "
        "L48,66 L22,90 L-22,90 L-48,66 L-58,24 L-92,16 L-70,-4 L-94,-24 L-58,-38 Z "
        /* Fierce slanted tiger eyes */
        "M-48,-24 L-14,-10 L-24,4 L-50,-6 Z "
        "M48,-24 L50,-6 L24,4 L14,-10 Z "
        /* Tiger nose */
        "M-16,10 L16,10 L0,26 Z "
        /* Roaring fanged mouth cutout */
        "M-36,36 L-22,36 L-16,56 L-8,38 L8,38 L16,56 L22,36 L36,36 "
        "L30,72 L16,68 L10,54 L-10,54 L-16,68 L-30,72 Z",
        /* Forehead stripes */
        "M-18,-44 L18,-44 M0,-56 L0,-22",
        5.5, 0
    },
    {
        "gang_valentinos", "Valentinos", SYM_CAT_GANGS,
        /* Official CP2077 Valentinos crest: tall Gothic V + Cross + twin dove wings + layered Santa Muerte rose */
        /* Central V (cleanly below the cross with zero overlap) */
        "M-46,-76 L-24,-76 L0,-14 L24,-76 L46,-76 L14,10 L-14,10 Z "
        /* Ornate cross seated cleanly inside the top of the V */
        "M-5,-94 L5,-94 L5,-78 L16,-78 L16,-68 L5,-68 L5,-44 L-5,-44 L-5,-68 L-16,-68 L-16,-78 L-5,-78 Z "
        /* Twin dove wings flaring at upper sides */
        "M-48,-36 L-90,-66 L-76,-34 L-92,-18 L-68,-6 L-82,12 L-48,6 Z "
        "M48,-36 L90,-66 L76,-34 L92,-18 L68,-6 L82,12 L48,6 Z "
        /* Layered scalloped Santa Muerte rose blossom at bottom */
        "M0,22 C14,16 32,26 32,42 C42,54 34,76 18,82 C12,94 -12,94 -18,82 C-34,76 -42,54 -32,42 C-32,26 -14,16 0,22 Z "
        "M0,36 C12,36 22,46 22,58 C22,70 12,80 0,80 C-12,80 -22,70 -22,58 C-22,46 -12,36 0,36 Z "
        "M0,46 C6.6,46 12,51.4 12,58 C12,64.6 6.6,70 0,70 C-6.6,70 -12,64.6 -12,58 C-12,51.4 -6.6,46 0,46 Z",
        "M-42,16 C-56,42 -42,74 -26,82 M42,16 C56,42 42,74 26,82",
        6.0, 0
    },
    {
        "gang_mox", "The Mox", SYM_CAT_GANGS,
        /* Official CP2077 The Mox sharp Gothic blackletter MOX monogram + neon underline */
        /* Sharp Gothic M (left) */
        "M-90,-48 L-72,-66 L-56,-48 L-56,-62 L-38,-48 L-38,44 L-54,44 L-54,-28 L-64,-18 L-64,44 L-78,44 L-78,-26 L-90,-14 Z "
        /* Tall faceted diamond O (center) */
        "M-24,-46 L0,-66 L24,-46 L24,28 L0,48 L-24,28 Z "
        "M-10,-32 L0,-44 L10,-32 L10,16 L0,28 L-10,16 Z "
        /* Sweeping crossed Gothic X (right) */
        "M36,-56 L54,-56 L66,-18 L78,-56 L94,-56 L74,0 L94,48 L76,48 L64,12 L52,48 L34,48 L56,-2 Z",
        /* Signature underline slash + top accent */
        "M-78,66 L82,66 M-28,-80 L28,-80",
        8.5, 0
    },
    {
        "gang_voodoo_boys", "Voodoo Boys", SYM_CAT_GANGS,
        /* Official CP2077 Voodoo Boys authentic Vodou Veve:
           central elongated cross-marked skull with cone cap & spine hook,
           flanked by two smaller skulls on crossed horizontal veve arms */
        /* Central elongated skull */
        "M0,-62 C22,-62 34,-44 32,-18 L26,24 L14,34 L-14,34 L-26,24 L-32,-18 C-34,-44 -22,-62 0,-62 Z "
        "M-18,-22 L-4,-22 L-6,-6 L-18,-6 Z "
        "M4,-22 L18,-22 L18,-6 L6,-6 Z "
        "M0,0 L6,14 L-6,14 Z "
        /* Top pointed ritual cone cap */
        "M-12,-64 L0,-92 L12,-64 Z "
        /* Left & right small veve skulls */
        "M-66,-44 C-56,-44 -50,-34 -50,-22 L-54,-4 L-78,-4 L-82,-22 C-82,-34 -76,-44 -66,-44 Z "
        "M66,-44 C76,-44 82,-34 82,-22 L78,-4 L54,-4 L50,-22 C50,-34 56,-44 66,-44 Z",
        /* Veve crossed horizontal arms, crossbars, spine ribs & bottom curl */
        "M-92,10 L-32,10 M32,10 L92,10 "
        "M-66,-4 L-66,38 M66,-4 L66,38 "
        "M-84,-2 L-84,22 M84,-2 L84,22 "
        "M0,34 L0,88 M-16,52 L16,52 M-16,66 L16,66 M-22,86 C-12,78 12,78 22,86 "
        "M0,-54 L0,-34 M-8,-46 L8,-46",
        5.5, 0
    },
    {
        "gang_6th_street", "6th Street", SYM_CAT_GANGS,
        /* Official CP2077 6th Street badge: shield + bold central '6' medallion + lower skull + 6 flanking stars */
        /* Central circular badge with bold '6' cutout */
        "M0,-76 C28,-76 50,-54 50,-26 C50,2 28,24 0,24 C-28,24 -50,2 -50,-26 C-50,-54 -28,-76 0,-76 Z "
        "M-16,-60 L20,-60 L20,-46 L-6,-46 L-6,-32 L18,-32 L26,-24 L26,2 L18,10 L-16,10 L-24,2 L-24,-52 Z "
        "M-6,-18 L8,-18 L8,-4 L-6,-4 Z "
        /* Lower fanged skull jaw below the 6-medallion */
        "M-36,16 L36,16 L28,58 L0,84 L-28,58 Z "
        "M-20,30 L-6,30 L-8,44 L-20,44 Z M6,30 L20,30 L20,44 L8,44 Z "
        /* 6 flanking stars (3 left, 3 right) */
        "M-78,-52 L-74,-40 L-62,-40 L-72,-32 L-68,-20 L-78,-28 L-88,-20 L-84,-32 L-94,-40 L-82,-40 Z "
        "M-82,-4 L-78,8 L-66,8 L-76,16 L-72,28 L-82,20 L-92,28 L-88,16 L-98,8 L-86,8 Z "
        "M-64,46 L-60,58 L-48,58 L-58,66 L-54,78 L-64,70 L-74,78 L-70,66 L-80,58 L-68,58 Z "
        "M78,-52 L82,-40 L94,-40 L84,-32 L88,-20 L78,-28 L68,-20 L72,-32 L62,-40 L74,-40 Z "
        "M82,-4 L86,8 L98,8 L88,16 L92,28 L82,20 L72,28 L76,16 L66,8 L78,8 Z "
        "M64,46 L68,58 L80,58 L70,66 L74,78 L64,70 L54,78 L58,66 L48,58 L60,58 Z",
        "M-48,-82 L48,-82 M-48,-82 L-48,46 L0,90 L48,46 L48,-82",
        5.5, 0
    },
    {
        "gang_animals", "Animals", SYM_CAT_GANGS,
        /* Official CP2077 Animals spiked pentagon shield + snarling fanged gorilla/beast skull */
        /* Spiked outer shield ring (even-odd) */
        "M0,-92 L24,-66 L88,-52 L66,34 L0,92 L-66,34 L-88,-52 L-24,-66 Z "
        "M0,-74 L20,-52 L70,-40 L52,26 L0,74 L-52,26 L-70,-40 L-20,-52 Z "
        /* Snarling gorilla/beast skull & huge curved fangs inside */
        "M-46,-26 L46,-26 L52,-4 L34,12 L38,54 L18,64 L12,38 L-12,38 L-18,64 L-38,54 L-34,12 L-52,-4 Z "
        "M-32,-14 L-8,-14 L-12,4 L-34,0 Z "
        "M8,-14 L32,-14 L34,0 L12,4 Z "
        "M-22,12 L-14,32 L-6,14 L6,14 L14,32 L22,12 L22,46 L14,36 L8,48 L-8,48 L-14,36 L-22,46 Z",
        NULL, 5.0, 0
    },
    {
        "gang_aldecaldos", "Aldecaldos", SYM_CAT_GANGS,
        /* Official CP2077 Aldecaldos emblem: flaming stylized horse skull facing left over blazing Nomad wheel */
        /* Outer flaming ring arc */
        "M-72,-44 C-46,-76 4,-92 48,-76 C84,-62 96,-14 84,32 C72,74 30,92 -16,90 C-62,88 -90,56 -88,16 "
        "C-74,38 -52,66 -12,70 C28,74 62,52 68,16 C74,-22 54,-56 14,-64 C-18,-70 -50,-56 -72,-44 Z "
        /* Iconic elongated horse/mustang skull pointing up-left */
        "M-78,-26 L-12,-46 L34,-34 L52,-6 L26,24 L-16,28 L-58,4 L-26,4 L-6,-8 L-68,-8 Z "
        /* Eye & nostril cutouts on horse skull */
        "M4,-28 L24,-24 L20,-10 L2,-14 Z "
        /* Fiery spinning Nomad wheel hub at bottom */
        "M-20,34 C-2,34 12,46 12,62 C12,78 -2,88 -20,88 C-38,88 -52,78 -52,62 C-52,46 -38,34 -20,34 Z "
        "M-20,48 C-12,48 -6,54 -6,62 C-6,70 -12,76 -20,76 C-28,76 -34,70 -34,62 C-34,54 -28,48 -20,48 Z",
        "M-42,-78 L-18,-62 M16,-92 L24,-66 M68,-64 L54,-46",
        6.0, 0
    },
    {
        "gang_wraiths", "Wraiths", SYM_CAT_GANGS,
        /* Official CP2077 Wraiths (Raffen Shiv) spiked profile skull with 3 dorsal spikes & spectral tail */
        "M-16,-48 L-44,-84 L-4,-58 L2,-92 L20,-56 L54,-82 L44,-46 "
        "C68,-34 80,-12 76,16 L84,26 L72,38 L74,56 L48,54 L36,36 "
        "C12,42 -12,56 -32,78 L-84,92 C-62,62 -52,32 -52,2 C-52,-24 -38,-40 -16,-48 Z "
        /* Profile eye socket & nasal cavity cutouts */
        "M26,-16 L54,-14 L48,6 L24,2 Z "
        "M58,10 L70,22 L54,24 Z "
        "M32,26 L62,28 L58,40 L30,36 Z",
        NULL, 5.0, 0
    },
    {
        "gang_samurai", "Samurai", SYM_CAT_GANGS,
        /* Official CP2077 Samurai flaming asymmetric cyber-Oni mask (sweeping flame mane, left cyber eye, right Oni + tusks) */
        /* Sweeping organic flame mane + bold Oni/cyber mask silhouette */
        "M-62,-8 C-82,-28 -86,-56 -64,-74 C-66,-56 -58,-48 -48,-46 C-56,-70 -44,-90 -20,-94 "
        "C-26,-74 -16,-62 -4,-58 C-4,-78 12,-94 36,-96 C26,-74 34,-62 46,-56 C56,-70 72,-78 82,-64 "
        "C72,-46 68,-34 78,-22 C66,-18 62,-8 68,8 L74,34 L48,74 L18,90 L-18,90 L-48,74 L-66,34 Z "
        /* Left recessed mechanical cybernetic eye socket + glowing circular iris */
        "M-54,-6 L-10,-2 L-14,28 L-52,22 Z "
        "M-32,2 C-25.5,2 -20,7.5 -20,14 C-20,20.5 -25.5,26 -32,26 C-38.5,26 -44,20.5 -44,14 C-44,7.5 -38.5,2 -32,2 Z "
        /* Right fierce slanted Oni eye + brow */
        "M12,2 L54,-14 L52,10 L16,16 Z "
        /* Broad Oni nose */
        "M-2,22 L12,38 L-10,38 Z "
        /* Snarling fanged mouth cutout */
        "M-40,48 L42,48 L34,72 L18,68 L12,56 L-12,56 L-18,68 L-34,72 Z "
        /* Curved upward samurai tusks flaring cleanly outside jaw */
        "M-56,50 L-88,64 L-64,34 Z "
        "M56,50 L88,64 L64,34 Z",
        NULL, 5.0, 0
    },
    {
        "gang_scavs", "Scavengers", SYM_CAT_GANGS,
        /* Night City Scavengers: solid surgical harvest skull-mask + 4 cleanly-clipped crossed cleaver ends (zero overlap) */
        /* Upper-left & upper-right cleaver blades protruding behind skull */
        "M-88,-64 L-44,-86 L-28,-54 L-58,-28 Z "
        "M88,-64 L58,-28 L28,-54 L44,-86 Z "
        /* Lower-left & lower-right cleaver handles protruding below skull */
        "M-42,36 L-28,50 L-62,82 L-78,66 Z "
        "M42,36 L78,66 L62,82 L28,50 Z "
        /* Solid central stitched harvest skull-mask */
        "M0,-62 C32,-62 48,-38 48,-6 C48,26 32,54 0,62 C-32,54 -48,26 -48,-6 C-48,-38 -32,-62 0,-62 Z "
        "M-32,-16 L-8,-16 L-12,6 L-32,2 Z "
        "M8,-16 L32,-16 L32,2 L12,6 Z "
        "M-22,22 L22,22 L18,38 L-18,38 Z",
        "M-12,18 L-12,42 M0,18 L0,42 M12,18 L12,42",
        5.0, 0
    },
    {
        "gang_afterlife", "Afterlife", SYM_CAT_GANGS,
        /* Night City Afterlife legendary merc club winged A + skull emblem */
        "M0,-90 L76,82 L44,82 L28,42 L-28,42 L-44,82 L-76,82 Z "
        "M0,-42 L-18,12 L18,12 Z "
        "M-46,-20 L-92,-46 L-78,-14 L-94,6 L-58,12 Z "
        "M46,-20 L92,-46 L78,-14 L94,6 L58,12 Z",
        "M-56,88 L56,88",
        7.0, 0
    },

    /* ---------------------- NUMBERS & NUMERALS (16) ---------------------- */
    {
        "num_0", "Digit 0", SYM_CAT_NUMBERS,
        "M-36,-86 L36,-86 L58,-64 L58,64 L36,86 L-36,86 L-58,64 L-58,-64 Z "
        "M-28,-58 L28,-58 L28,58 L-28,58 Z",
        "M-26,34 L26,-34",
        9.0, 0
    },
    {
        "num_1", "Digit 1", SYM_CAT_NUMBERS,
        "M-12,-86 L24,-86 L24,58 L54,58 L54,86 L-50,86 L-50,58 L-10,58 L-10,-46 L-44,-26 L-52,-52 Z",
        NULL, 6.0, 0
    },
    {
        "num_2", "Digit 2", SYM_CAT_NUMBERS,
        "M-56,-56 L-32,-86 L36,-86 L58,-62 L58,-22 L38,4 L-18,56 L58,56 L58,86 L-58,86 L-58,54 "
        "L22,-18 L22,-56 L-24,-56 L-34,-40 Z",
        NULL, 6.0, 0
    },
    {
        "num_3", "Digit 3", SYM_CAT_NUMBERS,
        "M-54,-86 L36,-86 L58,-64 L58,-22 L36,-2 L58,18 L58,64 L36,86 L-54,86 L-54,58 "
        "L24,58 L24,14 L-26,14 L-26,-14 L24,-14 L24,-58 L-54,-58 Z",
        NULL, 6.0, 0
    },
    {
        "num_4", "Digit 4", SYM_CAT_NUMBERS,
        "M12,-86 L46,-86 L46,16 L66,16 L66,44 L46,44 L46,86 L14,86 L14,44 L-64,44 L-64,16 Z "
        "M14,-40 L-28,16 L14,16 Z",
        NULL, 6.0, 0
    },
    {
        "num_5", "Digit 5", SYM_CAT_NUMBERS,
        "M-54,-86 L56,-86 L56,-58 L-24,-58 L-24,-16 L36,-16 L58,6 L58,64 L36,86 L-54,86 L-54,58 "
        "L24,58 L24,12 L-54,12 Z",
        NULL, 6.0, 0
    },
    {
        "num_6", "Digit 6", SYM_CAT_NUMBERS,
        "M-36,-86 L52,-86 L52,-58 L-24,-58 L-24,-16 L36,-16 L58,6 L58,64 L36,86 L-36,86 L-58,64 L-58,-64 Z "
        "M-24,12 L24,12 L24,58 L-24,58 Z",
        NULL, 6.0, 0
    },
    {
        "num_7", "Digit 7", SYM_CAT_NUMBERS,
        "M-58,-86 L60,-86 L60,-56 L4,86 L-32,86 L24,-56 L-58,-56 Z",
        NULL, 6.0, 0
    },
    {
        "num_8", "Digit 8", SYM_CAT_NUMBERS,
        "M-36,-86 L36,-86 L58,-64 L58,-18 L40,0 L58,18 L58,64 L36,86 L-36,86 L-58,64 L-58,18 L-40,0 L-58,-18 L-58,-64 Z "
        "M-24,-58 L24,-58 L24,-14 L-24,-14 Z "
        "M-24,14 L24,14 L24,58 L-24,58 Z",
        NULL, 6.0, 0
    },
    {
        "num_9", "Digit 9", SYM_CAT_NUMBERS,
        "M-36,-86 L36,-86 L58,-64 L58,64 L36,86 L-52,86 L-52,58 L24,58 L24,16 L-36,16 L-58,-6 L-58,-64 Z "
        "M-24,-58 L24,-58 L24,-12 L-24,-12 Z",
        NULL, 6.0, 0
    },
    {
        "num_roman_1", "Roman I", SYM_CAT_NUMBERS,
        "M-42,-86 L42,-86 L42,-62 L18,-62 L18,62 L42,62 L42,86 L-42,86 L-42,62 L-18,62 L-18,-62 L-42,-62 Z",
        NULL, 6.0, 0
    },
    {
        "num_roman_2", "Roman II", SYM_CAT_NUMBERS,
        "M-62,-86 L62,-86 L62,-62 L40,-62 L40,62 L62,62 L62,86 L-62,86 L-62,62 L-40,62 L-40,-62 L-62,-62 Z "
        "M-12,-62 L12,-62 L12,62 L-12,62 Z",
        NULL, 6.0, 0
    },
    {
        "num_roman_3", "Roman III", SYM_CAT_NUMBERS,
        "M-78,-86 L78,-86 L78,-62 L60,-62 L60,62 L78,62 L78,86 L-78,86 L-78,62 L-60,62 L-60,-62 L-78,-62 Z "
        "M-36,-62 L-14,-62 L-14,62 L-36,62 Z "
        "M14,-62 L36,-62 L36,62 L14,62 Z",
        NULL, 6.0, 0
    },
    {
        "num_roman_4", "Roman IV", SYM_CAT_NUMBERS,
        "M-84,-86 L-40,-86 L-40,-64 L-50,-64 L-50,64 L-40,64 L-40,86 L-84,86 L-84,64 L-74,64 L-74,-64 L-84,-64 Z "
        "M-32,-86 L2,-86 L28,28 L54,-86 L86,-86 L44,86 L12,86 Z",
        NULL, 6.0, 0
    },
    {
        "num_roman_5", "Roman V", SYM_CAT_NUMBERS,
        "M-72,-86 L-34,-86 L0,36 L34,-86 L72,-86 L20,86 L-20,86 Z",
        NULL, 6.0, 0
    },
    {
        "num_roman_10", "Roman X", SYM_CAT_NUMBERS,
        "M-68,-86 L-30,-86 L0,-28 L30,-86 L68,-86 L22,0 L68,86 L30,86 L0,28 L-30,86 L-68,86 L-22,0 Z",
        NULL, 6.0, 0
    },

    /* ---------------------- EUROPEAN HERALDRY / CRESTS (20) ---------------------- */
    {
        "herald_heater", "Heater Shield", SYM_CAT_HERALDRY,
        "M-78,-88 L78,-88 L78,-12 C78,44 38,76 0,92 C-38,76 -78,44 -78,-12 Z "
        "M-62,-72 L62,-72 L62,-14 C62,32 30,58 0,72 C-30,58 -62,32 -62,-14 Z",
        NULL, 5.5, 0
    },
    {
        "herald_scroll", "Motto Ribbon", SYM_CAT_HERALDRY,
        /* Traditional heraldic motto scroll banner */
        "M-60,-22 Q0,-46 60,-22 L60,26 Q0,2 -60,26 Z "
        "M-92,4 L-60,-6 L-60,36 L-92,48 L-78,24 Z "
        "M92,4 L60,-6 L60,36 L92,48 L78,24 Z",
        "M-60,26 L-50,36 M60,26 L50,36",
        4.5, 0
    },
    {
        "herald_helm", "Knight's Helm", SYM_CAT_HERALDRY,
        /* Classic European closed heraldic helm with visor & gorget */
        "M0,-90 C44,-90 66,-60 66,-20 L74,2 L60,18 L64,58 L84,78 L84,90 L-84,90 L-84,78 L-64,58 L-60,18 L-74,2 L-66,-20 C-66,-60 -44,-90 0,-90 Z "
        "M-48,-14 L48,-14 L42,-2 L-42,-2 Z "
        "M-34,14 L-12,14 L-12,24 L-34,24 Z "
        "M12,14 L34,14 L34,24 L12,24 Z "
        "M-28,34 L-10,34 L-10,44 L-28,44 Z "
        "M10,34 L28,34 L28,44 L10,44 Z",
        "M0,-90 L0,62",
        5.0, 0
    },
    {
        "herald_torse", "Crest Torse", SYM_CAT_HERALDRY,
        /* Twisted 6-twist heraldic wreath (torse) */
        "M-88,-16 L-54,-24 L-38,16 L-72,24 Z "
        "M-46,-24 L-12,-24 L4,16 L-30,24 Z "
        "M-4,-24 L30,-24 L46,16 L12,24 Z "
        "M38,-24 L72,-16 L88,24 L54,16 Z",
        NULL, 4.5, 0
    },
    {
        "herald_fleur", "Fleur-de-Lis", SYM_CAT_HERALDRY,
        /* Classic European Fleur-de-Lis */
        "M0,-94 C22,-66 26,-32 14,10 L-14,10 C-26,-32 -22,-66 0,-94 Z "
        "M-16,8 C-26,-34 -64,-54 -84,-24 C-92,-10 -80,14 -58,8 C-68,-4 -56,-20 -42,-10 C-32,-2 -28,10 -24,18 Z "
        "M16,8 C26,-34 64,-54 84,-24 C92,-10 80,14 58,8 C68,-4 56,-20 42,-10 C32,-2 28,10 24,18 Z "
        "M-48,18 L48,18 L48,34 L-48,34 Z "
        "M-12,38 L12,38 L22,68 L0,92 L-22,68 Z "
        "M-20,38 L-48,38 C-50,58 -36,74 -20,76 C-28,62 -26,50 -20,38 Z "
        "M20,38 L48,38 C50,58 36,74 20,76 C28,62 26,50 20,38 Z",
        NULL, 5.0, 0
    },
    {
        "herald_lion", "Lion Rampant", SYM_CAT_HERALDRY,
        /* Crisp European heraldic Lion Rampant silhouette */
        "M-6,-90 C12,-92 26,-82 32,-68 L48,-62 L32,-52 L44,-44 L22,-42 L18,-26 "
        "L58,-34 L72,-20 L52,-12 L22,-6 L34,14 L64,12 L72,26 L44,30 L22,18 "
        "L20,46 L56,74 L44,90 L10,64 L-6,68 L-26,90 L-44,82 L-22,50 L-26,20 "
        "C-54,22 -74,4 -78,-22 C-82,-48 -64,-74 -40,-76 C-34,-76 -30,-70 -36,-64 "
        "C-54,-58 -62,-36 -56,-14 C-50,2 -38,6 -26,2 L-30,-24 L-58,-30 L-66,-44 "
        "L-40,-44 L-22,-40 L-30,-56 L-20,-62 L-26,-74 L-12,-76 Z",
        NULL, 5.0, 0
    },
    {
        "herald_eagle", "Heraldic Eagle", SYM_CAT_HERALDRY,
        /* Spread-winged European eagle displayed */
        "M-8,-88 L12,-88 L22,-76 L10,-66 L14,-44 L86,-66 L94,-46 L38,-22 L88,-24 L84,-4 L32,6 "
        "L76,16 L66,34 L22,22 L30,52 L52,72 L36,84 L18,64 L12,88 L0,76 L-12,88 L-18,64 "
        "L-36,84 L-52,72 L-30,52 L-22,22 L-66,34 L-76,16 L-32,6 L-84,-4 L-88,-24 L-38,-22 "
        "L-94,-46 L-86,-66 L-14,-44 L-12,-66 L-24,-74 Z",
        NULL, 5.0, 0
    },
    {
        "herald_double_eagle", "Double Eagle", SYM_CAT_HERALDRY,
        /* Imperial Double-Headed Eagle */
        "M-36,-88 L-18,-88 L-12,-74 L-16,-48 L0,-36 L16,-48 L12,-74 L18,-88 L36,-88 L46,-74 L30,-66 L26,-42 "
        "L88,-60 L94,-40 L38,-18 L86,-16 L80,4 L30,10 L70,22 L60,38 L22,26 "
        "L28,54 L46,74 L32,86 L16,66 L8,88 L0,76 L-8,88 L-16,66 L-32,86 L-46,74 L-28,54 "
        "L-22,26 L-60,38 L-70,22 L-30,10 L-80,4 L-86,-16 L-38,-18 L-94,-40 L-88,-60 L-26,-42 L-30,-66 L-46,-74 Z",
        NULL, 5.0, 0
    },
    {
        "herald_griffin", "Heraldic Griffin", SYM_CAT_HERALDRY,
        /* Rampant winged Griffin with eagle beak, arched wings & lion hindquarters */
        "M2,-88 L18,-74 L48,-66 L26,-54 L36,-46 L16,-44 L14,-24 "
        "L56,-34 L70,-20 L44,-12 L20,-6 L48,14 L60,28 L34,30 L16,16 "
        "L22,50 L54,78 L38,90 L8,62 L-10,66 L-28,90 L-46,82 L-22,48 L-26,18 "
        "C-48,16 -64,2 -68,-14 L-88,-8 L-48,-24 L-90,-38 L-42,-36 "
        "L-82,-64 L-34,-48 L-58,-82 L-20,-54 L-12,-76 Z",
        NULL, 5.0, 0
    },
    {
        "herald_cross_pattee", "Cross Pattée", SYM_CAT_HERALDRY,
        /* Traditional flared Templar / Heraldic Cross Pattée */
        "M-46,-88 L46,-88 C28,-54 22,-28 22,-22 C28,-22 54,-28 88,-46 L88,46 "
        "C54,28 28,22 22,22 C22,28 28,54 46,88 L-46,88 "
        "C-28,54 -22,28 -22,22 C-28,22 -54,28 -88,46 L-88,-46 "
        "C-54,-28 -28,-22 -22,-22 C-22,-28 -28,-54 -46,-88 Z",
        NULL, 5.0, 0
    },
    {
        "herald_maltese", "Maltese Cross", SYM_CAT_HERALDRY,
        /* Symmetric 8-pointed notched Maltese Cross (4 clean opposing arms) */
        "M0,-6 L-44,-88 L0,-64 L44,-88 Z "
        "M6,0 L88,-44 L64,0 L88,44 Z "
        "M0,6 L44,88 L0,64 L-44,88 Z "
        "M-6,0 L-88,44 L-64,0 L-88,-44 Z",
        NULL, 5.0, 0
    },
    {
        "herald_laurel", "Laurel Wreath", SYM_CAT_HERALDRY,
        /* Symmetric heraldic laurel wreath framing center emblems */
        "M-54,-66 C-76,-48 -84,-16 -80,18 C-74,52 -46,78 -8,86 L-4,72 C-34,64 -58,42 -62,14 C-66,-14 -58,-40 -42,-56 Z "
        "M54,-66 C76,-48 84,-16 80,18 C74,52 46,78 8,86 L4,72 C34,64 58,42 62,14 C66,-14 58,-40 42,-56 Z "
        /* Outer & inner leaves left */
        "M-62,-44 L-88,-54 L-76,-28 Z M-76,-12 L-96,-14 L-80,10 Z M-74,24 L-92,34 L-68,46 Z M-54,54 L-64,74 L-38,72 Z "
        "M-50,-32 L-34,-46 L-44,-16 Z M-60,0 L-44,-6 L-56,20 Z M-50,34 L-34,32 L-42,54 Z "
        /* Outer & inner leaves right */
        "M62,-44 L88,-54 L76,-28 Z M76,-12 L96,-14 L80,10 Z M74,24 L92,34 L68,46 Z M54,54 L64,74 L38,72 Z "
        "M50,-32 L34,-46 L44,-16 Z M60,0 L44,-6 L56,20 Z M50,34 L34,32 L42,54 Z",
        NULL, 5.0, 0
    },
    {
        "herald_swords", "Crossed Swords", SYM_CAT_HERALDRY,
        /* Saltire crossed medieval broadswords */
        "M-84,-86 L-60,-78 L46,28 L66,8 L76,18 L56,38 L86,68 L70,84 L40,54 L20,74 L10,64 L30,44 L-76,-62 Z "
        "M84,-86 L76,-62 L-30,44 L-10,64 L-20,74 L-40,54 L-70,84 L-86,68 L-56,38 L-76,18 L-66,8 L-46,28 L60,-78 Z",
        NULL, 5.0, 0
    },
    {
        "herald_halberd", "Battle Halberd", SYM_CAT_HERALDRY,
        /* Medieval polearm halberd (pairs with Flip H) */
        "M0,-94 L12,-50 L6,-50 L6,92 L-6,92 L-6,-50 L-12,-50 Z "
        "M6,-46 C44,-46 72,-28 80,-4 C64,-8 52,4 58,20 C40,14 22,12 6,16 Z "
        "M-6,-32 L-54,-40 L-30,-8 L-6,-10 Z",
        NULL, 5.0, 0
    },
    {
        "herald_tower", "Castle Tower", SYM_CAT_HERALDRY,
        /* Crenellated medieval castle turret with portcullis gate */
        "M-66,-86 L-40,-86 L-40,-62 L-16,-62 L-16,-86 L16,-86 L16,-62 L40,-62 L40,-86 L66,-86 L66,-40 "
        "L50,-24 L58,64 L74,76 L74,88 L-74,88 L-74,76 L-58,64 L-50,-24 L-66,-40 Z "
        "M-20,88 L-20,38 C-20,20 20,20 20,38 L20,88 Z "
        "M-26,-16 L-12,-16 L-12,8 L-26,8 Z "
        "M12,-16 L26,-16 L26,8 L12,8 Z",
        NULL, 5.0, 0
    },
    {
        "herald_coronet", "Ducal Coronet", SYM_CAT_HERALDRY,
        /* Ornate European noble coronet with strawberry leaves & pearls */
        "M-84,48 L-88,-22 L-54,10 L-44,-40 L-16,6 L0,-54 L16,6 L44,-40 L54,10 L88,-22 L84,48 Z "
        "M-80,58 L80,58 L80,82 L-80,82 Z "
        "M-56,66 L-42,66 L-42,74 L-56,74 Z M-7,66 L7,66 L7,74 L-7,74 Z M42,66 L56,66 L56,74 L42,74 Z "
        "M0,-76 C6,-76 11,-71 11,-65 C11,-59 6,-54 0,-54 C-6,-54 -11,-59 -11,-65 C-11,-71 -6,-76 0,-76 Z "
        "M-46,-62 C-40,-62 -35,-57 -35,-51 C-35,-45 -40,-40 -46,-40 C-52,-40 -57,-45 -57,-51 C-57,-57 -52,-62 -46,-62 Z "
        "M46,-62 C52,-62 57,-57 57,-51 C57,-45 52,-40 46,-40 C40,-40 35,-45 35,-51 C35,-57 40,-62 46,-62 Z",
        NULL, 5.0, 0
    },
    {
        "herald_sun", "Sun in Splendour", SYM_CAT_HERALDRY,
        /* Heraldic radiant sun with 12 alternating sharp/curved rays */
        "M0,-38 C21,-38 38,-21 38,0 C38,21 21,38 0,38 C-21,38 -38,21 -38,0 C-38,-21 -21,-38 0,-38 Z "
        "M-9,-44 L0,-94 L9,-44 Z M-9,44 L0,94 L9,44 Z M-44,-9 L-94,0 L-44,9 Z M44,-9 L94,0 L44,9 Z "
        "M26,-36 L68,-68 L36,-26 Z M-26,-36 L-68,-68 L-36,-26 Z M26,36 L68,68 L36,26 Z M-26,36 L-68,68 L-36,26 Z "
        "M14,-42 L36,-86 L24,-38 Z M-14,-42 L-36,-86 L-24,-38 Z M14,42 L36,86 L24,38 Z M-14,42 L-36,86 L-24,38 Z",
        NULL, 4.5, 0
    },
    {
        "herald_key", "Heraldic Key", SYM_CAT_HERALDRY,
        /* Ornate trefoil-bow medieval key (pairs with Flip H) */
        "M0,-88 C24,-88 40,-72 40,-52 C40,-34 26,-20 10,-16 L10,88 L-10,88 L-10,-16 C-26,-20 -40,-34 -40,-52 C-40,-72 -24,-88 0,-88 Z "
        "M0,-70 C12,-70 20,-62 20,-52 C20,-42 12,-34 0,-34 C-12,-34 -20,-42 -20,-52 C-20,-62 -12,-70 0,-70 Z "
        "M10,44 L48,44 L48,58 L28,58 L28,68 L48,68 L48,84 L10,84 Z",
        NULL, 5.0, 0
    },
    {
        "herald_anchor", "Naval Anchor", SYM_CAT_HERALDRY,
        /* Classic maritime heraldic anchor */
        "M0,-88 C13,-88 22,-79 22,-66 C22,-55 15,-47 8,-44 L8,58 C34,54 56,36 66,14 L52,14 L78,-12 L84,26 L74,20 "
        "C62,56 34,82 0,88 C-34,82 -62,56 -74,20 L-84,26 L-78,-12 L-52,14 L-66,14 C-56,36 -34,54 -8,58 "
        "L-8,-44 C-15,-47 -22,-55 -22,-66 C-22,-79 -13,-88 0,-88 Z "
        "M0,-76 C6,-76 10,-72 10,-66 C10,-60 6,-56 0,-56 C-6,-56 -10,-60 -10,-66 C-10,-72 -6,-76 0,-76 Z "
        "M-48,-36 L48,-36 L48,-22 L-48,-22 Z",
        NULL, 5.0, 0
    },
    {
        "herald_stag", "Heraldic Stag", SYM_CAT_HERALDRY,
        /* Caboshed antlered stag head */
        "M-20,-18 L20,-18 L28,16 L18,68 L0,88 L-18,68 L-28,16 Z "
        "M-28,6 L-64,-8 L-52,18 L-26,20 Z M28,6 L64,-8 L52,18 L26,20 Z "
        "M-14,18 L-6,24 L-14,30 Z M14,18 L6,24 L14,30 Z",
        "M-14,-18 C-34,-40 -52,-60 -78,-84 M-34,-42 L-30,-80 M-52,-60 L-84,-52 M-42,-50 L-58,-88 "
        "M14,-18 C34,-40 52,-60 78,-84 M34,-42 L30,-80 M52,-60 L84,-52 M42,-50 L58,-88",
        7.5, 0
    },

    /* ---------------------- REGAL & STATE SYMBOLOGY (EU / NA / ASIA) (20) ---------------------- */
    {
        "regal_uk_crown", "Sovereign Crown", SYM_CAT_REGAL,
        /* St. Edward's / Tudor arched royal crown (UK) with monde & cross pattée */
        "M-6,-94 L6,-94 L6,-82 L18,-82 L18,-70 L6,-70 L6,-58 L-6,-58 L-6,-70 L-18,-70 L-18,-82 L-6,-82 Z "
        "M0,-58 C10,-58 18,-50 18,-40 C18,-30 10,-22 0,-22 C-10,-22 -18,-30 -18,-40 C-18,-50 -10,-58 0,-58 Z "
        "M-78,42 L-84,2 C-84,-26 -54,-46 -18,-38 L0,-16 L18,-38 C54,-46 84,-26 84,2 L78,42 Z "
        "M-56,16 C-54,-10 -34,-20 -14,-12 L-14,22 L-56,22 Z "
        "M56,16 C54,-10 34,-20 14,-12 L14,22 L56,22 Z "
        "M-78,52 L78,52 L78,82 L-78,82 Z "
        "M-54,62 L-38,62 L-38,72 L-54,72 Z M-8,62 L8,62 L8,72 L-8,72 Z M38,62 L54,62 L54,72 L38,72 Z",
        NULL, 5.0, 0
    },
    {
        "regal_eu_stars", "EU 12 Stars", SYM_CAT_REGAL,
        /* European Union circle of 12 five-pointed stars */
        "M0,-94 L4,-82 L16,-82 L6,-75 L10,-64 L0,-71 L-10,-64 L-6,-75 L-16,-82 L-4,-82 Z "
        "M40,-83 L44,-71 L56,-71 L46,-64 L50,-53 L40,-60 L30,-53 L34,-64 L24,-71 L36,-71 Z "
        "M69,-54 L73,-42 L85,-42 L75,-35 L79,-24 L69,-31 L59,-24 L63,-35 L53,-42 L65,-42 Z "
        "M80,-14 L84,-2 L96,-2 L86,5 L90,16 L80,9 L70,16 L74,5 L64,-2 L76,-2 Z "
        "M69,26 L73,38 L85,38 L75,45 L79,56 L69,49 L59,56 L63,45 L53,38 L65,38 Z "
        "M40,55 L44,67 L56,67 L46,74 L50,85 L40,78 L30,85 L34,74 L24,67 L36,67 Z "
        "M0,66 L4,78 L16,78 L6,85 L10,96 L0,89 L-10,96 L-6,85 L-16,78 L-4,78 Z "
        "M-40,55 L-36,67 L-24,67 L-34,74 L-30,85 L-40,78 L-50,85 L-46,74 L-56,67 L-44,67 Z "
        "M-69,26 L-65,38 L-53,38 L-63,45 L-59,56 L-69,49 L-79,56 L-75,45 L-85,38 L-73,38 Z "
        "M-80,-14 L-76,-2 L-64,-2 L-74,5 L-70,16 L-80,9 L-90,16 L-86,5 L-96,-2 L-84,-2 Z "
        "M-69,-54 L-65,-42 L-53,-42 L-63,-35 L-59,-24 L-69,-31 L-79,-24 L-75,-35 L-85,-42 L-73,-42 Z "
        "M-40,-83 L-36,-71 L-24,-71 L-34,-64 L-30,-53 L-40,-60 L-50,-53 L-46,-64 L-56,-71 L-44,-71 Z",
        NULL, 4.0, 0
    },
    {
        "regal_bundesadler", "Federal Eagle (DE)", SYM_CAT_REGAL,
        /* Bold geometric German Bundesadler-style federal eagle */
        "M-10,-88 L18,-88 L26,-74 L12,-66 L16,-48 L88,-48 L88,-32 L28,-32 L88,-22 L88,-6 L28,-6 "
        "L82,4 L82,20 L26,20 L70,30 L70,44 L22,40 L26,64 L48,76 L38,88 L14,72 L8,92 L0,80 L-8,92 "
        "L-14,72 L-38,88 L-48,76 L-26,64 L-22,40 L-70,44 L-70,30 L-26,20 L-82,20 L-82,4 L-28,-6 "
        "L-88,-6 L-88,-22 L-28,-32 L-88,-32 L-88,-48 L-16,-48 L-14,-66 L-28,-74 Z",
        NULL, 5.0, 0
    },
    {
        "regal_fasces", "Republic Fasces (FR)", SYM_CAT_REGAL,
        /* French Republic ceremonial lictor fasces with axe blade & bands */
        "M-20,-88 L20,-88 L20,88 L-20,88 Z "
        "M20,-54 C54,-54 78,-36 86,-8 C74,-12 66,-4 68,14 C50,8 34,8 20,14 Z "
        "M-20,-42 L20,-22 M-20,-2 L20,18 M-20,38 L20,58",
        "M-28,-62 L28,-62 M-28,-22 L28,-22 M-28,18 L28,18 M-28,58 L28,58 "
        "M-46,-46 C-74,-20 -74,26 -46,56 M-38,56 L-64,66",
        7.0, 0
    },
    {
        "regal_pillars", "Pillars of Hercules", SYM_CAT_REGAL,
        /* Spanish royal twin crowned columns + center escutcheon & Plus Ultra scroll */
        /* Left pillar + cap + base */
        "M-80,-76 L-44,-76 L-44,-62 L-80,-62 Z M-72,-56 L-52,-56 L-52,66 L-72,66 Z M-82,72 L-42,72 L-42,86 L-82,86 Z "
        /* Right pillar + cap + base */
        "M44,-76 L80,-76 L80,-62 L44,-62 Z M52,-56 L72,-56 L72,66 L52,66 Z M42,72 L82,72 L82,86 L42,86 Z "
        /* Center crown + shield */
        "M-24,-58 L-28,-82 L-12,-68 L0,-86 L12,-68 L28,-82 L24,-58 Z "
        "M-26,-48 L26,-48 L26,4 C26,30 12,46 0,54 C-12,46 -26,30 -26,4 Z "
        /* Bottom Plus Ultra banner */
        "M-36,68 L36,68 L36,84 L-36,84 Z",
        NULL, 4.5, 0
    },
    {
        "regal_tre_kronor", "Tre Kronor (SE)", SYM_CAT_REGAL,
        /* Nordic Three Crowns (2 over 1) */
        "M-76,-20 L-82,-64 L-58,-44 L-44,-74 L-30,-44 L-6,-64 L-12,-20 Z M-76,-12 L-12,-12 L-12,-2 L-76,-2 Z "
        "M12,-20 L6,-64 L30,-44 L44,-74 L58,-44 L82,-64 L76,-20 Z M12,-12 L76,-12 L76,-2 L12,-2 Z "
        "M-32,62 L-38,18 L-14,38 L0,8 L14,38 L38,18 L32,62 Z M-32,70 L32,70 L32,80 L-32,80 Z",
        NULL, 4.5, 0
    },
    {
        "regal_swiss", "Helvetic Shield (CH)", SYM_CAT_REGAL,
        /* Swiss Federal escutcheon with equilateral Greek cross cutout */
        "M-76,-88 L76,-88 L76,-10 C76,46 38,76 0,92 C-38,76 -76,46 -76,-10 Z "
        "M-18,-54 L18,-54 L18,-18 L54,-18 L54,18 L18,18 L18,54 L-18,54 L-18,18 L-54,18 L-54,-18 L-18,-18 Z",
        NULL, 5.0, 0
    },
    {
        "regal_stella_it", "Stella d'Italia (IT)", SYM_CAT_REGAL,
        /* Italian Republic cogwheel + 5-point Stella d'Italia */
        "M-14,-88 L14,-88 L18,-66 L36,-58 L54,-72 L72,-54 L58,-36 L66,-18 L88,-14 L88,14 "
        "L66,18 L58,36 L72,54 L54,72 L36,58 L18,66 L14,88 L-14,88 "
        "L-18,66 L-36,58 L-54,72 L-72,54 L-58,36 L-66,18 L-88,14 L-88,-14 "
        "L-66,-18 L-58,-36 L-72,-54 L-54,-72 L-36,-58 L-18,-66 Z "
        "M0,-54 L13,-16 L52,-16 L20,8 L32,46 L0,22 L-32,46 L-20,8 L-52,-16 L-13,-16 Z",
        NULL, 5.0, 0
    },
    {
        "regal_us_eagle", "American Eagle (US)", SYM_CAT_REGAL,
        /* US Great Seal bald eagle with striped breast shield */
        "M-10,-88 L12,-88 L22,-76 L10,-66 L12,-46 L88,-74 L94,-52 L36,-22 L88,-24 L82,-4 L30,4 "
        "L72,14 L60,30 L24,22 L24,52 L44,74 L30,86 L12,68 L8,90 L0,78 L-8,90 L-12,68 L-30,86 L-44,74 L-24,52 "
        "L-24,22 L-60,30 L-72,14 L-30,4 L-82,-4 L-88,-24 L-36,-22 L-94,-52 L-88,-74 L-12,-46 L-10,-66 L-22,-76 Z "
        /* Breast shield cutout */
        "M-20,-24 L20,-24 L20,10 C20,26 10,38 0,44 C-10,38 -20,26 -20,10 Z",
        "M-10,-6 L-10,32 M0,-6 L0,40 M10,-6 L10,32 M-20,-8 L20,-8",
        4.0, 0
    },
    {
        "regal_capitol", "Capitol Dome (US)", SYM_CAT_REGAL,
        /* Neoclassical US Capitol Dome silhouette */
        "M-4,-94 L4,-94 L4,-76 L-4,-76 Z "
        "M-14,-74 L14,-74 L18,-56 L-18,-56 Z "
        "M-44,-14 C-44,-44 -26,-56 0,-56 C26,-56 44,-44 44,-14 Z "
        "M-56,-10 L56,-10 L56,4 L-56,4 Z "
        "M-50,8 L50,8 L50,42 L-50,42 Z "
        "M-34,14 L-24,14 L-24,36 L-34,36 Z M-12,14 L-2,14 L-2,36 L-12,36 Z "
        "M2,14 L12,14 L12,36 L2,36 Z M24,14 L34,14 L34,36 L24,36 Z "
        "M-86,46 L86,46 L86,86 L-86,86 Z "
        "M-66,56 L-50,56 L-50,76 L-66,76 Z M-24,56 L-8,56 L-8,76 L-24,76 Z "
        "M8,56 L24,56 L24,76 L8,76 Z M50,56 L66,56 L66,76 L50,76 Z",
        NULL, 4.5, 0
    },
    {
        "regal_maple", "Maple Leaf (CA)", SYM_CAT_REGAL,
        /* Iconic crisp 11-point Canadian Maple Leaf */
        "M0,-92 L14,-56 L30,-64 L22,-22 L52,-44 L56,-28 L86,-34 L74,-6 L88,4 L46,34 L52,50 "
        "L6,42 L8,92 L-8,92 L-6,42 L-52,50 L-46,34 L-88,4 L-74,-6 L-86,-34 L-56,-28 L-52,-44 "
        "L-22,-22 L-30,-64 L-14,-56 Z",
        NULL, 5.0, 0
    },
    {
        "regal_mexico_eagle", "Golden Eagle (MX)", SYM_CAT_REGAL,
        /* Mexican Coat of Arms silhouette: perched eagle on nopal grasping serpent */
        "M-12,-86 L12,-84 L26,-70 L10,-62 L18,-44 L80,-68 L88,-46 L36,-18 L82,-12 L74,10 L26,12 "
        "L18,46 L46,56 L36,68 L8,60 L-2,84 L-14,62 L-44,68 L-54,54 L-24,42 L-28,14 "
        "L-74,10 L-82,-12 L-36,-18 L-88,-46 L-80,-68 L-18,-44 L-16,-66 Z",
        "M26,-70 C48,-62 56,-44 40,-34 C24,-24 34,-8 58,-16 "
        "M-56,74 C-24,90 24,90 56,74",
        6.5, 0
    },
    {
        "regal_liberty_torch", "Liberty Torch", SYM_CAT_REGAL,
        /* North American Liberty Torch & radiant crown rays */
        "M0,-92 C22,-66 26,-42 14,-24 L-14,-24 C-26,-42 -22,-66 0,-92 Z "
        "M-36,-16 L36,-16 L28,2 L-28,2 Z "
        "M-20,6 L20,6 L14,88 L-14,88 Z",
        "M-48,-52 L-86,-66 M48,-52 L86,-66 M-42,-80 L-72,-92 M42,-80 L72,-92 "
        "M-46,-24 L-82,-24 M46,-24 L82,-24",
        6.5, 0
    },
    {
        "regal_chrysanthemum", "Imperial Seal (JP)", SYM_CAT_REGAL,
        /* Imperial Seal of Japan (16-petal Kikukamon) */
        "M0,-22 C12.2,-22 22,-12.2 22,0 C22,12.2 12.2,22 0,22 C-12.2,22 -22,12.2 -22,0 C-22,-12.2 -12.2,-22 0,-22 Z "
        "M-7,-26 C-12,-66 -12,-90 0,-90 C12,-90 12,-66 7,-26 Z "
        "M7,26 C12,66 12,90 0,90 C-12,90 -12,66 -7,26 Z "
        "M26,-7 C66,-12 90,-12 90,0 C90,12 66,12 26,7 Z "
        "M-26,7 C-66,12 -90,12 -90,0 C-90,-12 -66,-12 -26,-7 Z "
        "M14,-22 C38,-56 54,-72 64,-64 C72,-54 56,-38 22,-14 Z "
        "M-14,22 C-38,56 -54,72 -64,64 C-72,54 -56,38 -22,14 Z "
        "M22,14 C56,38 72,54 64,64 C54,72 38,56 14,22 Z "
        "M-22,-14 C-56,-38 -72,-54 -64,-64 C-54,-72 -38,-56 -14,-22 Z "
        "M6,-25 C18,-64 28,-86 38,-82 C48,-78 40,-54 16,-21 Z "
        "M-6,25 C-18,64 -28,86 -38,82 C-48,78 -40,54 -16,21 Z "
        "M25,6 C64,18 86,28 82,38 C78,48 54,40 21,16 Z "
        "M-25,-6 C-64,-18 -86,-28 -82,-38 C-78,-48 -54,-40 -21,-16 Z "
        "M21,-16 C54,-40 78,-48 82,-38 C86,-28 64,-18 25,-6 Z "
        "M-21,16 C-54,40 -78,48 -82,38 C-86,28 -64,18 -25,6 Z "
        "M16,21 C40,54 48,78 38,82 C28,86 18,64 6,25 Z "
        "M-16,-21 C-40,-54 -48,-78 -38,-82 C-28,-86 -18,-64 -6,-25 Z",
        NULL, 4.0, 0
    },
    {
        "regal_paulownia", "Paulownia Seal (JP)", SYM_CAT_REGAL,
        /* Japanese Government Paulownia Seal (Go-Shichi no Kiri) */
        /* 3 stylized leaves below */
        "M0,4 C28,4 44,32 34,66 C20,84 -20,84 -34,66 C-44,32 -28,4 0,4 Z "
        "M-36,12 C-68,6 -92,28 -86,58 C-74,78 -46,80 -34,64 Z "
        "M36,12 C68,6 92,28 86,58 C74,78 46,80 34,64 Z "
        /* Center 7-blossom stalk + side 5-blossom stalks */
        "M0,-90 C9,-90 14,-82 10,-74 L-10,-74 C-14,-82 -9,-90 0,-90 Z "
        "M-16,-68 L-4,-68 L-4,-54 L-16,-54 Z M4,-68 L16,-68 L16,-54 L4,-54 Z "
        "M-18,-48 L-4,-48 L-4,-34 L-18,-34 Z M4,-48 L18,-48 L18,-34 L4,-34 Z "
        "M-18,-28 L-4,-28 L-4,-14 L-18,-14 Z M4,-28 L18,-28 L18,-14 L4,-14 Z "
        "M-56,-64 C-47,-64 -42,-56 -46,-48 L-66,-48 C-70,-56 -65,-64 -56,-64 Z "
        "M-72,-42 L-58,-42 L-58,-28 L-72,-28 Z M-52,-42 L-38,-42 L-38,-28 L-52,-28 Z "
        "M-72,-22 L-58,-22 L-58,-8 L-72,-8 Z M-52,-22 L-38,-22 L-38,-8 L-52,-8 Z "
        "M56,-64 C65,-64 70,-56 66,-48 L46,-48 C42,-56 47,-64 56,-64 Z "
        "M38,-42 L52,-42 L52,-28 L38,-28 Z M58,-42 L72,-42 L72,-28 L58,-28 Z "
        "M38,-22 L52,-22 L52,-8 L38,-8 Z M58,-22 L72,-22 L72,-8 L58,-8 Z",
        "M0,-74 L0,6 M-56,-48 L-56,12 M56,-48 L56,12",
        5.5, 0
    },
    {
        "regal_taegeuk", "Taegeuk Seal (KR)", SYM_CAT_REGAL,
        /* South Korean National Emblem: swirling Taegeuk inside 5-petal Mugunghwa blossom */
        "M-42,0 C-42,-23.2 -23.2,-42 0,-42 C23.2,-42 42,-23.2 42,0 "
        "C42,11.6 32.6,21 21,21 C9.4,21 0,11.6 0,0 C0,-11.6 -9.4,-21 -21,-21 C-32.6,-21 -42,-11.6 -42,0 Z",
        "M0,-42 C23.2,-42 42,-23.2 42,0 C42,23.2 23.2,42 0,42 C-23.2,42 -42,23.2 -42,0 C-42,-23.2 -23.2,-42 0,-42 Z "
        "M-28,-46 C-30,-84 30,-84 28,-46 "
        "M34,-36 C72,-48 88,6 54,24 "
        "M40,32 C62,64 20,92 -2,64 "
        "M2,64 C-20,92 -62,64 -40,32 "
        "M-54,24 C-88,6 -72,-48 -34,-36",
        7.0, 0
    },
    {
        "regal_ashoka", "Ashoka Chakra (IN)", SYM_CAT_REGAL,
        /* Dharmachakra / Ashoka Chakra wheel (India) */
        "M0,-20 C11,-20 20,-11 20,0 C20,11 11,20 0,20 C-11,20 -20,11 -20,0 C-20,-11 -11,-20 0,-20 Z",
        "M0,-88 C48.6,-88 88,-48.6 88,0 C88,48.6 48.6,88 0,88 C-48.6,88 -88,48.6 -88,0 C-88,-48.6 -48.6,-88 0,-88 Z "
        "M0,-74 C40.9,-74 74,-40.9 74,0 C74,40.9 40.9,74 0,74 C-40.9,74 -74,40.9 -74,0 C-74,-40.9 -40.9,-74 0,-74 Z "
        "M0,-74 L0,74 M-74,0 L74,0 M-52,-52 L52,52 M-52,52 L52,-52 "
        "M-28,-68 L28,68 M28,-68 L-28,68 M-68,-28 L68,28 M-68,28 L68,-28",
        5.5, 0
    },
    {
        "regal_garuda", "Royal Garuda (TH/ID)", SYM_CAT_REGAL,
        /* Stylized winged Southeast Asian Garuda emblem */
        "M0,-92 L12,-66 L26,-56 L16,-40 L86,-66 L94,-42 L42,-16 L88,-10 L76,12 L34,12 "
        "L68,26 L56,44 L22,30 L28,60 L48,80 L30,90 L14,68 L0,88 L-14,68 L-30,90 L-48,80 "
        "L-28,60 L-22,30 L-56,44 L-68,26 L-34,12 L-76,12 L-88,-10 L-42,-16 L-94,-42 L-86,-66 "
        "L-16,-40 L-26,-56 L-12,-66 Z "
        "M0,-28 L16,-8 L0,18 L-16,-8 Z",
        NULL, 5.0, 0
    },
    {
        "regal_imperial_dragon", "Imperial Dragon Seal", SYM_CAT_REGAL,
        /* Traditional East Asian circular Dragon medallion */
        "M0,-88 C48.6,-88 88,-48.6 88,0 C88,48.6 48.6,88 0,88 C-48.6,88 -88,48.6 -88,0 C-88,-48.6 -48.6,-88 0,-88 Z "
        "M0,-70 C38.7,-70 70,-38.7 70,0 C70,38.7 38.7,70 0,70 C-38.7,70 -70,38.7 -70,0 C-70,-38.7 -38.7,-70 0,-70 Z "
        "M-36,-46 L-10,-58 L20,-50 L48,-24 L30,-10 L50,8 L24,22 L42,46 L6,58 L-28,48 L-52,22 "
        "L-28,12 L-48,-8 L-18,-22 Z "
        "M-12,-28 L14,-24 L4,-8 L-16,-14 Z "
        "M-16,14 L12,18 L2,36 L-22,28 Z",
        NULL, 5.0, 0
    },
    {
        "regal_crescent_star", "Crescent & Star", SYM_CAT_REGAL,
        /* Asian / Eurasian sovereign Crescent & 8-pt Star emblem */
        "M-14,-82 C-58,-82 -90,-46 -90,0 C-90,46 -58,82 -14,82 C10,82 32,70 46,52 "
        "C26,58 4,56 -14,44 C-44,24 -44,-24 -14,-44 C4,-56 26,-58 46,-52 C32,-70 10,-82 -14,-82 Z "
        "M42,-42 L50,-16 L76,-24 L58,0 L76,24 L50,16 L42,42 L34,16 L8,24 L26,0 L8,-24 L34,-16 Z",
        NULL, 5.0, 0
    }
};

int symbols_count(void) {
    return (int)(sizeof(SYMBOLS) / sizeof(SYMBOLS[0]));
}

const SymbolDef *symbols_get(int index) {
    if (index < 0 || index >= symbols_count()) return NULL;
    return &SYMBOLS[index];
}

const SymbolDef *symbols_find(const char *id) {
    if (!id) return NULL;
    int n = symbols_count();
    for (int i = 0; i < n; i++) {
        if (strcmp(SYMBOLS[i].id, id) == 0) return &SYMBOLS[i];
    }
    return NULL;
}

const char *symbols_category_name(SymbolCategory cat) {
    switch (cat) {
        case SYM_CAT_COMMON:   return "Common";
        case SYM_CAT_TECH:     return "Tech";
        case SYM_CAT_VAPOR:    return "Vapor";
        case SYM_CAT_CYBER:    return "Cyber";
        case SYM_CAT_CORPS:    return "Corps";
        case SYM_CAT_GANGS:    return "Gangs";
        case SYM_CAT_NUMBERS:  return "0-9";
        case SYM_CAT_HERALDRY: return "Crests";
        case SYM_CAT_REGAL:    return "Regal";
        default:               return "Other";
    }
}

/* ============================================================================
 * Compact SVG path parser -> Cairo (M/m, L/l, H/h, V/v, C/c, Q/q, Z/z)
 * ========================================================================== */

static void skip_sep(const char **p) {
    while (**p && (isspace((unsigned char)**p) || **p == ',')) (*p)++;
}

static int read_num(const char **p, double *out) {
    skip_sep(p);
    if (!**p) return 0;
    char *end = NULL;
    double v = strtod(*p, &end);
    if (end == *p) return 0;
    *p = end;
    *out = v;
    return 1;
}

void cairo_append_svg_path(cairo_t *cr, const char *d) {
    if (!d || !*d) return;
    const char *p = d;
    char cmd = 0;
    double cx = 0, cy = 0, sx = 0, sy = 0;

    while (*p) {
        skip_sep(&p);
        if (!*p) break;
        if (isalpha((unsigned char)*p)) {
            cmd = *p++;
        } else if (!cmd) {
            break;
        }

        if (cmd == 'Z' || cmd == 'z') {
            cairo_close_path(cr);
            cx = sx; cy = sy;
            cmd = 0;
        } else if (cmd == 'M' || cmd == 'm') {
            double x, y;
            if (!read_num(&p, &x) || !read_num(&p, &y)) break;
            if (cmd == 'm') { x += cx; y += cy; }
            cairo_move_to(cr, x, y);
            cx = sx = x; cy = sy = y;
            cmd = (cmd == 'M') ? 'L' : 'l';
        } else if (cmd == 'L' || cmd == 'l') {
            double x, y;
            if (!read_num(&p, &x) || !read_num(&p, &y)) break;
            if (cmd == 'l') { x += cx; y += cy; }
            cairo_line_to(cr, x, y);
            cx = x; cy = y;
        } else if (cmd == 'H' || cmd == 'h') {
            double x;
            if (!read_num(&p, &x)) break;
            if (cmd == 'h') x += cx;
            cairo_line_to(cr, x, cy);
            cx = x;
        } else if (cmd == 'V' || cmd == 'v') {
            double y;
            if (!read_num(&p, &y)) break;
            if (cmd == 'v') y += cy;
            cairo_line_to(cr, cx, y);
            cy = y;
        } else if (cmd == 'C' || cmd == 'c') {
            double x1, y1, x2, y2, x, y;
            if (!read_num(&p, &x1) || !read_num(&p, &y1) ||
                !read_num(&p, &x2) || !read_num(&p, &y2) ||
                !read_num(&p, &x)  || !read_num(&p, &y)) break;
            if (cmd == 'c') {
                x1 += cx; y1 += cy;
                x2 += cx; y2 += cy;
                x  += cx; y  += cy;
            }
            cairo_curve_to(cr, x1, y1, x2, y2, x, y);
            cx = x; cy = y;
        } else if (cmd == 'Q' || cmd == 'q') {
            double qx, qy, x, y;
            if (!read_num(&p, &qx) || !read_num(&p, &qy) ||
                !read_num(&p, &x)  || !read_num(&p, &y)) break;
            if (cmd == 'q') {
                qx += cx; qy += cy;
                x  += cx; y  += cy;
            }
            /* Elevate quadratic Bezier to cubic */
            double c1x = cx + (2.0 / 3.0) * (qx - cx);
            double c1y = cy + (2.0 / 3.0) * (qy - cy);
            double c2x = x  + (2.0 / 3.0) * (qx - x);
            double c2y = y  + (2.0 / 3.0) * (qy - y);
            cairo_curve_to(cr, c1x, c1y, c2x, c2y, x, y);
            cx = x; cy = y;
        } else {
            p++;
        }
    }
}

void symbol_draw_cairo(cairo_t *cr, const SymbolDef *sym, LayerStyle style,
                       double r, double g, double b,
                       double sr, double sg, double sb,
                       double stroke_w_norm, double alpha) {
    if (!sym) return;
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_MITER);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);

    if (sym->fill_path && sym->fill_path[0]) {
        cairo_new_path(cr);
        cairo_append_svg_path(cr, sym->fill_path);
        cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);

        if (style == STYLE_FILL) {
            cairo_set_source_rgba(cr, r, g, b, alpha);
            cairo_fill(cr);
        } else if (style == STYLE_OUTLINE) {
            cairo_set_source_rgba(cr, r, g, b, alpha);
            cairo_set_line_width(cr, stroke_w_norm);
            cairo_stroke(cr);
        } else { /* STYLE_BOTH */
            cairo_set_source_rgba(cr, r, g, b, alpha);
            cairo_fill_preserve(cr);
            cairo_set_source_rgba(cr, sr, sg, sb, alpha);
            cairo_set_line_width(cr, stroke_w_norm);
            cairo_stroke(cr);
        }
    }

    if (sym->stroke_path && sym->stroke_path[0]) {
        cairo_new_path(cr);
        cairo_append_svg_path(cr, sym->stroke_path);
        double sw = sym->default_stroke > 0 ? sym->default_stroke : stroke_w_norm;
        if (style == STYLE_OUTLINE) sw = fmax(2.5, stroke_w_norm);
        else if (style == STYLE_BOTH) {
            /* Keep detail lines crisp using stroke color if symbol has fill_path, else primary */
            if (sym->fill_path && sym->fill_path[0]) {
                cairo_set_source_rgba(cr, sr, sg, sb, alpha);
            } else {
                cairo_set_source_rgba(cr, r, g, b, alpha);
            }
            cairo_set_line_width(cr, sw);
            cairo_stroke(cr);
            return;
        }
        cairo_set_source_rgba(cr, r, g, b, alpha);
        cairo_set_line_width(cr, sw);
        cairo_stroke(cr);
    }
}

void layer_draw_cairo(cairo_t *cr, const Layer *layer) {
    if (!layer || !layer->visible || layer->opacity <= 0.001) return;

    double r = 1.0, g = 1.0, b = 1.0;
    double sr = 0.0, sg = 0.0, sb = 0.0;
    parse_hex_rgb(layer->color, &r, &g, &b);
    parse_hex_rgb(layer->stroke_color, &sr, &sg, &sb);

    cairo_save(cr);
    cairo_translate(cr, layer->x, layer->y);
    cairo_rotate(cr, layer->angle * (M_PI / 180.0));
    double sx = (layer->sx < 1.0 ? 1.0 : layer->sx) * (layer->flip_h ? -1.0 : 1.0);
    double sy = (layer->sy < 1.0 ? 1.0 : layer->sy) * (layer->flip_v ? -1.0 : 1.0);

    if (strcmp(layer->symbol_id, "text") == 0) {
        const char *txt = layer->text[0] ? layer->text : "CYBER";
        cairo_scale(cr, sx / 100.0, sy / 100.0);
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 92.0);
        cairo_text_extents_t ext;
        cairo_text_extents(cr, txt, &ext);
        double tx = -(ext.x_bearing + ext.width * 0.5);
        double ty = -(ext.y_bearing + ext.height * 0.5);
        cairo_move_to(cr, tx, ty);
        cairo_text_path(cr, txt);
        double avg_s = (fabs(sx) + fabs(sy)) * 0.5;
        double sw_norm = (layer->stroke_width * 100.0) / (avg_s > 1.0 ? avg_s : 1.0);

        if (layer->style == STYLE_FILL) {
            cairo_set_source_rgba(cr, r, g, b, layer->opacity);
            cairo_fill(cr);
        } else if (layer->style == STYLE_OUTLINE) {
            cairo_set_source_rgba(cr, r, g, b, layer->opacity);
            cairo_set_line_width(cr, sw_norm);
            cairo_stroke(cr);
        } else {
            cairo_set_source_rgba(cr, r, g, b, layer->opacity);
            cairo_fill_preserve(cr);
            cairo_set_source_rgba(cr, sr, sg, sb, layer->opacity);
            cairo_set_line_width(cr, sw_norm);
            cairo_stroke(cr);
        }
        cairo_restore(cr);
        return;
    }

    const SymbolDef *sym = symbols_find(layer->symbol_id);
    if (!sym) sym = symbols_get(0);

    cairo_scale(cr, sx / 100.0, sy / 100.0);
    double avg_s = (fabs(sx) + fabs(sy)) * 0.5;
    double sw_norm = (layer->stroke_width * 100.0) / (avg_s > 1.0 ? avg_s : 1.0);
    symbol_draw_cairo(cr, sym, layer->style, r, g, b, sr, sg, sb, sw_norm, layer->opacity);
    cairo_restore(cr);
}

void project_draw_logo_cairo(cairo_t *cr, const LogoProject *proj, int w, int h, int draw_bg) {
    cairo_save(cr);
    if (draw_bg && proj->bg_color[0]) {
        double r, g, b;
        if (parse_hex_rgb(proj->bg_color, &r, &g, &b)) {
            cairo_set_source_rgb(cr, r, g, b);
            cairo_paint(cr);
        }
    }
    double scale_x = (double)w / (double)LOGO_CANVAS_SIZE;
    double scale_y = (double)h / (double)LOGO_CANVAS_SIZE;
    cairo_scale(cr, scale_x, scale_y);
    for (int i = 0; i < proj->layer_count; i++) {
        layer_draw_cairo(cr, &proj->layers[i]);
    }
    cairo_restore(cr);
}

int project_hit_test(const LogoProject *proj, double cx, double cy) {
    for (int i = proj->layer_count - 1; i >= 0; i--) {
        const Layer *l = &proj->layers[i];
        if (!l->visible || l->locked) continue;
        /* Transform click point into layer local [-100..+100] coordinates */
        double dx = cx - l->x;
        double dy = cy - l->y;
        double rad = -l->angle * (M_PI / 180.0);
        double cs = cos(rad), sn = sin(rad);
        double lx = dx * cs - dy * sn;
        double ly = dx * sn + dy * cs;
        double sx = l->sx < 8.0 ? 8.0 : l->sx;
        double sy = l->sy < 8.0 ? 8.0 : l->sy;
        double nx = lx / sx;
        double ny = ly / sy;
        if (fabs(nx) <= 1.02 && fabs(ny) <= 1.02) {
            return i;
        }
    }
    return -1;
}
