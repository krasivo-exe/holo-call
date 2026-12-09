#ifndef HOLO_SYMBOLS_H
#define HOLO_SYMBOLS_H

#include <cairo.h>
#include "model.h"

typedef enum {
    SYM_CAT_COMMON   = 0,
    SYM_CAT_TECH     = 1,
    SYM_CAT_VAPOR    = 2,
    SYM_CAT_CYBER    = 3,
    SYM_CAT_CORPS    = 4,
    SYM_CAT_GANGS    = 5,
    SYM_CAT_NUMBERS  = 6,
    SYM_CAT_HERALDRY = 7,
    SYM_CAT_REGAL    = 8,
    SYM_CAT_COUNT    = 9
} SymbolCategory;

typedef struct {
    const char *id;
    const char *name;
    SymbolCategory category;
    /* SVG path d strings in normalized [-100, +100] x [-100, +100] coordinate space.
       fill_path uses even-odd fill rule so inner holes punch out cleanly.
       stroke_path is always stroked (wireframes, grids, arcs, crosshairs). */
    const char *fill_path;
    const char *stroke_path;
    double default_stroke;  /* stroke width in [-100..100] space for stroke_path */
    int default_outline;    /* 1 if symbol defaults to STYLE_OUTLINE when added */
} SymbolDef;

int              symbols_count(void);
const SymbolDef *symbols_get(int index);
const SymbolDef *symbols_find(const char *id);
const char      *symbols_category_name(SymbolCategory cat);

/* Parse a path string (M/L/H/V/C/Q/Z) onto a Cairo context */
void cairo_append_svg_path(cairo_t *cr, const char *d);

/* Render a single symbol centered in (0,0) scaled to [-100..100] */
void symbol_draw_cairo(cairo_t *cr, const SymbolDef *sym, LayerStyle style,
                       double r, double g, double b,
                       double sr, double sg, double sb,
                       double stroke_w_norm, double alpha);

/* Render a full Layer onto a 512x512 (or scaled) Cairo context */
void layer_draw_cairo(cairo_t *cr, const Layer *layer);

/* Render an entire LogoProject onto a Cairo context of target (w, h) */
void project_draw_logo_cairo(cairo_t *cr, const LogoProject *proj, int w, int h, int draw_bg);

/* Hit-test canvas coordinates (cx, cy in 0..512) against layers top-to-bottom.
   Returns layer index or -1. */
int project_hit_test(const LogoProject *proj, double cx, double cy);

#endif /* HOLO_SYMBOLS_H */
