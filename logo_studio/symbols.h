#ifndef HOLO_SYMBOLS_H
#define HOLO_SYMBOLS_H

#include <cairo.h>
#include <stddef.h>
#include "model.h"

typedef struct {
    char *id;               /* unique symbol slug (e.g. "common_square") */
    char *name;             /* human display name */
    char *pack_id;          /* owning IconPack id (e.g. "common") */
    /* SVG path d strings in normalized [-100, +100] x [-100, +100] coordinate space.
       fill_path uses even-odd fill rule so inner holes punch out cleanly.
       stroke_path is always stroked (wireframes, grids, arcs, crosshairs). */
    char *fill_path;
    char *stroke_path;
    double default_stroke;  /* stroke width in [-100..100] space for stroke_path */
    int default_outline;    /* 1 if symbol defaults to STYLE_OUTLINE when added */
} SymbolDef;

typedef struct {
    char *id;               /* unique pack slug (e.g. "common", "my_pack") */
    char *name;             /* tab label / display name (e.g. "Common") */
    char *description;      /* optional human description */
    char *author;           /* optional author */
    char *version;          /* optional version string */
    char *source_path;      /* filesystem path it was loaded from (may be NULL) */
    int order;              /* display sort priority (lower first; default 100) */
    int builtin;            /* 1 if loaded from bundled icon_packs/, 0 if user-imported */
    int enabled;            /* 1 if visible in the symbol palette */
    SymbolDef *symbols;     /* dynamically allocated array of symbols */
    int symbol_count;
} IconPack;

/* Pack registry lifecycle & discovery */
void icon_packs_clear(void);
void icon_pack_free_contents(IconPack *pack);
void icon_packs_set_user_dir(const char *dir_path);
void icon_packs_get_user_dir(char *out, size_t out_sz);
int  icon_packs_load_dir(const char *dir_path, int builtin);
int  icon_packs_load_default(const char *argv0);

/* Pack inspection & management */
int             icon_packs_count(void);
const IconPack *icon_packs_get(int index);
const IconPack *icon_packs_find(const char *pack_id);
int             icon_packs_set_enabled(const char *pack_id, int enabled);
int             icon_packs_remove(const char *pack_id, int delete_user_file,
                                  char *errbuf, size_t errsz);
int             icon_packs_register_take(IconPack *pack, char *errbuf, size_t errsz);

/* Modular pack import/export (.holopack.json) */
int icon_pack_import_file(const char *path, int persist_to_user_dir,
                          char *out_pack_id, size_t out_id_sz,
                          char *errbuf, size_t errsz);
int icon_pack_export_file(const char *pack_id, const char *path,
                          char *errbuf, size_t errsz);

/* Symbol queries across all loaded packs */
int              symbols_count(void);
const SymbolDef *symbols_get(int index);
const SymbolDef *symbols_find(const char *id);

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
