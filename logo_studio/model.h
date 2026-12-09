#ifndef HOLO_MODEL_H
#define HOLO_MODEL_H

#include <stdint.h>
#include <stddef.h>

#define LOGO_CANVAS_SIZE  512
#define MAX_LAYERS        128
#define MAX_HISTORY       64
#define MAX_BANDS         16

#define HOLO_LOOP_SEC     4.0

/* Canonical parameter bounds shared across C, Python CLI, and Web Studio */
#define HOLO_MIN_SIZE     64
#define HOLO_MAX_SIZE     4096
#define HOLO_MIN_GIF_SIZE 64
#define HOLO_MAX_GIF_SIZE 1024
#define HOLO_MIN_FPS      1
#define HOLO_MAX_FPS      30
#define HOLO_MAX_BANDS    10
#define HOLO_MAX_GLITCH   200
#define HOLO_MIN_CONTRAST 0.5
#define HOLO_MAX_CONTRAST 2.5
#define HOLO_MAX_GLOW     12.0
#define HOLO_MAX_CHROMA   20.0

typedef enum {
    STYLE_FILL    = 0,
    STYLE_OUTLINE = 1,
    STYLE_BOTH    = 2
} LayerStyle;

typedef enum {
    LAYOUT_CALL = 0,
    LAYOUT_PFP  = 1
} HoloLayout;

typedef enum {
    FIT_COVER   = 0,
    FIT_CONTAIN = 1
} HoloFit;

typedef struct {
    char symbol_id[64];     /* symbol slug or "text" */
    char name[64];          /* display name in layer stack */
    char text[128];         /* used when symbol_id == "text" */
    double x;               /* center X in 0..512 */
    double y;               /* center Y in 0..512 */
    double sx;              /* half-width scale in px (default 120) */
    double sy;              /* half-height scale in px (default 120) */
    double angle;           /* rotation in degrees (-180..180) */
    int flip_h;             /* 0 or 1 */
    int flip_v;             /* 0 or 1 */
    LayerStyle style;       /* fill, outline, or both */
    char color[16];         /* primary #RRGGBB */
    char stroke_color[16];  /* outline #RRGGBB (used in STYLE_BOTH) */
    double stroke_width;    /* stroke width in canvas px */
    double opacity;         /* 0.0 .. 1.0 */
    int visible;            /* 0 or 1 */
    int locked;             /* 0 or 1 */
} Layer;

/* All 18 shared holocall.py / studio.html / presets JSON parameters */
typedef struct {
    HoloLayout layout;
    char name[64];
    char header[64];
    char footer[64];
    int signal;             /* 0..100 */
    char color[16];         /* #RRGGBB */
    char accent[16];        /* #RRGGBB */
    HoloFit fit;
    double contrast;        /* 0.5..2.5 */
    double glow;            /* 0.0..12.0 */
    double chroma;          /* 0.0..20.0 */
    int glitch;             /* 0..200 */
    int bands;              /* 0..10 */
    double noise;           /* 0.0..1.0 */
    int seed;
    int size;               /* PNG output width (64..4096) */
    int gif_size;           /* GIF output width (64..1024) */
    int fps;                /* GIF fps (1..30) */
} HoloConfig;

typedef struct {
    char title[128];
    int canvas_w;
    int canvas_h;
    char bg_color[16];      /* optional background for raw PNG; "" = transparent */
    Layer layers[MAX_LAYERS];
    int layer_count;
    int selected;           /* -1 if none */
    HoloConfig holo;
} LogoProject;

/* Deterministic Mulberry32 PRNG matching holocall.py & studio.html bit-for-bit */
typedef struct {
    uint32_t state;
} Mulberry32;

typedef struct {
    int y;
    int h;
    int vals[16];
    int n_vals;
    double dur;
} GlitchBand;

typedef struct {
    GlitchBand bands[MAX_BANDS];
    int band_count;
    double flicker[10];
    double flicker_dur;
} HoloPlan;

/* Heap-backed ring buffer undo/redo stack (eliminates 3MB memmove & stack pressure) */
typedef struct {
    LogoProject *slots;     /* heap array of cap entries */
    uint64_t    *revs;      /* monotonic revision id per slot */
    int          cap;       /* MAX_HISTORY */
    int          head;      /* physical index of oldest state */
    int          count;     /* number of valid states (0..cap) */
    int          cursor;    /* logical offset from head (0..count-1) */
    uint64_t     next_rev;  /* next revision id to assign */
} HistoryStack;

/* Inline helpers for Mulberry32 */
static inline void m32_init(Mulberry32 *rng, int seed) {
    rng->state = (uint32_t)seed;
}

static inline double m32_rand(Mulberry32 *rng) {
    rng->state = (uint32_t)(rng->state + 0x6D2B79F5u);
    uint32_t a = rng->state;
    uint32_t t = (a ^ (a >> 15)) * (1u | a);
    uint32_t u = (t ^ (t >> 7)) * (61u | t);
    t = (t + u) ^ t;
    return (double)(t ^ (t >> 14)) / 4294967296.0;
}

static inline int m32_randint(Mulberry32 *rng, int lo, int hi) {
    return lo + (int)(m32_rand(rng) * (double)(hi - lo + 1));
}

void holo_config_defaults(HoloConfig *cfg);
void holo_config_clamp(HoloConfig *cfg);
void logo_project_init_empty(LogoProject *proj);
void logo_project_init_starter(LogoProject *proj);
void layer_init_default(Layer *layer, const char *symbol_id, const char *display_name);
int  logo_project_equals(const LogoProject *a, const LogoProject *b);

int  parse_hex_rgb(const char *hex, double *r, double *g, double *b);
void format_hex_rgb(double r, double g, double b, char out[16]);

void holo_make_plan(const HoloConfig *cfg, int bx, int by, int bw, int bh, HoloPlan *plan);
double holo_discrete_double(const double *vals, int n, double dur, double t);
int    holo_discrete_int(const int *vals, int n, double dur, double t);

/* History helpers */
void     history_init(HistoryStack *h, const LogoProject *initial);
void     history_free(HistoryStack *h);
void     history_push(HistoryStack *h, const LogoProject *state);
int      history_can_undo(const HistoryStack *h);
int      history_can_redo(const HistoryStack *h);
int      history_undo(HistoryStack *h, LogoProject *out);
int      history_redo(HistoryStack *h, LogoProject *out);
uint64_t history_current_rev(const HistoryStack *h);

/* Cross-platform executable & bundled resource discovery (returns g_malloc'd string or NULL) */
char *holo_get_exe_dir(const char *argv0);
char *holo_find_bundled_dir(const char *argv0, const char *env_var, const char *subdir);

#endif /* HOLO_MODEL_H */
