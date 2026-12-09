#ifndef HOLO_SYMBOLS_H
#define HOLO_SYMBOLS_H

#include <cairo.h>
#include <stddef.h>
#include "model.h"

typedef enum {
    ORIGIN_UNKNOWN = 0,
    ORIGIN_HUMAN   = 1,
    ORIGIN_AI      = 2
} SymbolOrigin;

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
    SymbolOrigin origin;    /* provenance: human-made, AI-generated, or unknown */
} SymbolDef;

typedef struct {
    char *id;               /* unique pack slug (e.g. "common", "my_pack") */
    char *name;             /* tab label / display name (e.g. "Common") */
    char *description;      /* optional human description */
    char *author;           /* optional author / attribution */
    char *version;          /* optional version string */
    char *license;          /* optional license (e.g. "CC BY 3.0", "MIT", "CC0 1.0") */
    char *source_url;       /* optional upstream attribution URL */
    char *source_path;      /* filesystem path it was loaded from (may be NULL) */
    int order;              /* display sort priority (lower first; default 100) */
    int builtin;            /* 1 if loaded from bundled icon_packs/, 0 if user-imported */
    int enabled;            /* 1 if visible in the symbol palette */
    SymbolOrigin default_origin; /* pack-level fallback origin */
    SymbolDef *symbols;     /* dynamically allocated array of symbols */
    int symbol_count;
} IconPack;

/* Opaque registry for isolated testing (plus default global registry API below) */
typedef struct PackRegistry PackRegistry;

PackRegistry   *pack_registry_new(void);
void            pack_registry_free(PackRegistry *reg);
void            pack_registry_clear(PackRegistry *reg);
int             pack_registry_register_take(PackRegistry *reg, IconPack *pack,
                                            char *errbuf, size_t errsz);
int             pack_registry_count(const PackRegistry *reg);
const IconPack *pack_registry_get(const PackRegistry *reg, int index);
const IconPack *pack_registry_find(const PackRegistry *reg, const char *pack_id);
const SymbolDef *pack_registry_find_symbol(const PackRegistry *reg, const char *id);
int             pack_registry_symbol_count(const PackRegistry *reg);
const SymbolDef *pack_registry_get_symbol(const PackRegistry *reg, int index);

/* Default registry lifecycle & discovery */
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

/* Symbol queries across all loaded packs (O(1) indexed) */
int              symbols_count(void);
const SymbolDef *symbols_get(int index);
const SymbolDef *symbols_find(const char *id);

/* Provenance helpers */
const char *symbol_origin_to_str(SymbolOrigin o);   /* "human" | "ai" | "unknown" */
const char *symbol_origin_badge(SymbolOrigin o);    /* "HUMAN" | "AI" | "?" */
const char *symbol_origin_label(SymbolOrigin o);    /* "Human-made" | "AI-generated" | "Origin unspecified" */
int         symbol_origin_parse(const char *s, SymbolOrigin *out);
void        icon_pack_count_origins(const IconPack *pack, int *n_human, int *n_ai, int *n_unknown);
void        icon_pack_format_origin_summary(const IconPack *pack, char *out, size_t out_sz);

/* Strict SVG path safety allowlist validator (blocks XML injection & unknown tokens) */
int svg_path_is_safe(const char *d);

/* Parse a path string (M/L/H/V/C/S/Q/T/A/Z) onto a Cairo context */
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
