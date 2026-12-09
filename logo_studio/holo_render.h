#ifndef HOLO_RENDER_H
#define HOLO_RENDER_H

#include <cairo.h>
#include "model.h"

/* Stateful real-time hologram renderer that caches the filtered #holo stack
   so live playback runs at 400+ FPS and interactive editing at 100+ FPS. */
typedef struct {
    int width;
    int height;
    int bx, by, bw, bh;
    cairo_surface_t *holo_stack; /* cached ARGB32 (bw x bh) filtered logo + chroma */
    int dirty;                   /* 1 when logo or filter params changed */
} HoloRenderer;

void holo_renderer_init(HoloRenderer *r);
void holo_renderer_invalidate(HoloRenderer *r);
void holo_renderer_free(HoloRenderer *r);

/* Compute output (out_w, out_h) for a requested target width given layout */
void holo_layout_dimensions(HoloLayout layout, int target_w, int *out_w, int *out_h);

/* Render one frame of the holocall onto an ARGB32 cairo_t (target_w x target_h).
   t = time in seconds (0..4), noise_seed = seed + frame/10, show_scan = 1 for anim / 0 for still. */
void holo_renderer_draw_frame(HoloRenderer *r, cairo_t *dst_cr,
                              const LogoProject *proj,
                              int target_w, int target_h,
                              double t, int noise_seed, int show_scan);

/* Build malloc'd SVG strings (caller must free()) */
char *project_build_raw_svg(const LogoProject *proj);
char *project_build_holocall_svg(const LogoProject *proj);

/* Export functions (return 1 on success, 0 on error) */
int export_raw_logo_svg(const LogoProject *proj, const char *path, char *errbuf, size_t errsz);
int export_holocall_svg(const LogoProject *proj, const char *path, char *errbuf, size_t errsz);
int export_raw_logo_png(const LogoProject *proj, int size, const char *path, char *errbuf, size_t errsz);
int export_holocall_png(const LogoProject *proj, const char *path, char *errbuf, size_t errsz);

typedef void (*ExportProgressFn)(double fraction, void *userdata);
int export_holocall_gif(const LogoProject *proj, const char *path,
                        ExportProgressFn progress_cb, void *userdata,
                        char *errbuf, size_t errsz);

#endif /* HOLO_RENDER_H */
