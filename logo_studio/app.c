#include <gtk/gtk.h>
#include <cairo.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "model.h"
#include "symbols.h"
#include "holo_render.h"
#include "project_io.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ============================================================================
 * Interaction state for BO2-style direct canvas manipulation
 * ========================================================================== */

typedef enum {
    DRAG_NONE = 0,
    DRAG_MOVE,
    DRAG_SCALE_TL,
    DRAG_SCALE_TR,
    DRAG_SCALE_BL,
    DRAG_SCALE_BR,
    DRAG_SCALE_L,
    DRAG_SCALE_R,
    DRAG_SCALE_T,
    DRAG_SCALE_B,
    DRAG_ROTATE
} DragMode;

typedef struct {
    GtkWidget *window;
    GtkWidget *sym_notebook;
    GtkWidget *canvas_area;
    GtkWidget *preview_area;
    GtkWidget *canvas_frame;
    GtkWidget *preview_frame;
    GtkWidget *layer_listbox;
    GtkWidget *layer_count_label;
    GtkWidget *status_label;
    GtkWidget *progress_bar;
    GtkWidget *btn_undo;
    GtkWidget *btn_redo;

    /* Layer inspector widgets */
    GtkWidget *insp_box;
    GtkWidget *e_layer_name;
    GtkWidget *row_layer_text;
    GtkWidget *e_layer_text;
    GtkWidget *sp_x, *sp_y, *sp_sx, *sp_sy;
    GtkWidget *chk_fixed_scale;
    GtkWidget *sc_angle;
    GtkWidget *cb_style;
    GtkWidget *sc_stroke;
    GtkWidget *sc_opacity;
    GtkWidget *btn_color;
    GtkWidget *btn_stroke_color;
    GtkWidget *chk_visible;
    GtkWidget *chk_locked;

    /* Holocall FX inspector widgets */
    GtkWidget *cb_preset;
    GtkWidget *cb_layout;
    GtkWidget *cb_fit;
    GtkWidget *e_holo_name;
    GtkWidget *e_holo_header;
    GtkWidget *e_holo_footer;
    GtkWidget *sc_signal;
    GtkWidget *btn_holo_color;
    GtkWidget *btn_holo_accent;
    GtkWidget *sc_contrast;
    GtkWidget *sc_glow;
    GtkWidget *sc_chroma;
    GtkWidget *sc_glitch;
    GtkWidget *sc_bands;
    GtkWidget *sc_noise;
    GtkWidget *sp_seed;
    GtkWidget *sp_png_size;
    GtkWidget *sp_gif_size;
    GtkWidget *sp_gif_fps;

    /* App state */
    LogoProject proj;
    HistoryStack history;
    HoloRenderer renderer;
    Layer clipboard;
    int has_clipboard;
    char current_path[1024];
    int dirty;
    int saved_cursor;

    /* View & guide flags */
    int show_grid;
    int snap_grid;
    int show_pfp_guide;
    int preview_playing;
    int fixed_scale;
    int updating_ui;
    double anim_t;

    /* Canvas coordinate mapping */
    double cv_ox, cv_oy, cv_scale;

    /* Active drag */
    DragMode drag_mode;
    double drag_start_cx, drag_start_cy;
    Layer drag_orig_layer;
    int snap_guide_x, snap_guide_y;

    /* Preset paths discovered in ./presets */
    char preset_paths[32][512];
    int preset_count;
    char argv0[1024];
} App;

/* Forward declarations */
static void sync_all_ui(App *app);
static void refresh_layer_list(App *app);
static void sync_layer_inspector(App *app);
static void sync_holo_inspector(App *app);
static void mark_project_changed(App *app, int push_history);
static void update_window_title(App *app);
static void set_status(App *app, const char *fmt, ...);
static char *run_file_dialog(App *app, const char *title, GtkFileChooserAction action,
                             const char *default_name, const char *filter_name, const char *pattern);
static void rebuild_symbol_palette(App *app, const char *focus_pack_id);
static void action_import_icon_pack(App *app, GtkWindow *parent_win);
static void action_export_icon_pack(App *app, const char *pack_id, GtkWindow *parent_win);
static void open_pack_manager_dialog(App *app);

/* ============================================================================
 * Utility helpers
 * ========================================================================== */

static void set_status(App *app, const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (app->status_label) {
        gtk_label_set_text(GTK_LABEL(app->status_label), buf);
    }
}

static void set_rgba_from_hex(GdkRGBA *rgba, const char *hex) {
    double r = 1.0, g = 1.0, b = 1.0;
    parse_hex_rgb(hex, &r, &g, &b);
    rgba->red = r; rgba->green = g; rgba->blue = b; rgba->alpha = 1.0;
}

static Layer *get_selected_layer(App *app) {
    if (app->proj.selected >= 0 && app->proj.selected < app->proj.layer_count) {
        return &app->proj.layers[app->proj.selected];
    }
    return NULL;
}

static void mark_project_changed(App *app, int push_history) {
    if (push_history) {
        if (app->history.cursor < app->history.count - 1 && app->saved_cursor > app->history.cursor) {
            app->saved_cursor = -1;
        }
        if (app->history.count >= MAX_HISTORY && app->saved_cursor >= 0) {
            app->saved_cursor--;
        }
        history_push(&app->history, &app->proj);
        app->dirty = 1;
        if (app->window) update_window_title(app);
    }
    holo_renderer_invalidate(&app->renderer);
    gtk_widget_set_sensitive(app->btn_undo, history_can_undo(&app->history));
    gtk_widget_set_sensitive(app->btn_redo, history_can_redo(&app->history));
    gtk_widget_queue_draw(app->canvas_area);
    gtk_widget_queue_draw(app->preview_area);
}

static void update_window_title(App *app) {
    char title[256];
    char *base = app->current_path[0] ? g_path_get_basename(app->current_path) : NULL;
    const char *name = base ? base : app->proj.title;
    snprintf(title, sizeof(title), "Holocall Emblem Studio — %s%.200s",
             app->dirty ? "*" : "", name);
    gtk_window_set_title(GTK_WINDOW(app->window), title);
    g_free(base);
}

static void snapshot_current_before_replace(App *app) {
    if (app->history.count <= 0 ||
        memcmp(&app->history.states[app->history.cursor], &app->proj, sizeof(LogoProject)) != 0) {
        if (app->history.count >= MAX_HISTORY && app->saved_cursor >= 0) {
            app->saved_cursor--;
        }
        history_push(&app->history, &app->proj);
    }
}

static void action_undo(App *app) {
    if (history_undo(&app->history, &app->proj)) {
        app->dirty = (app->saved_cursor < 0 || app->history.cursor != app->saved_cursor) ? 1 : 0;
        sync_all_ui(app);
        mark_project_changed(app, 0);
        update_window_title(app);
    }
}

static void action_redo(App *app) {
    if (history_redo(&app->history, &app->proj)) {
        app->dirty = (app->saved_cursor < 0 || app->history.cursor != app->saved_cursor) ? 1 : 0;
        sync_all_ui(app);
        mark_project_changed(app, 0);
        update_window_title(app);
    }
}

/* ============================================================================
 * Canvas coordinate conversion & BO2 Gizmo Geometry
 * ========================================================================== */

static void canvas_compute_viewport(App *app, int alloc_w, int alloc_h) {
    double pad = 18.0;
    double avail_w = fmax(64.0, (double)alloc_w - pad * 2.0);
    double avail_h = fmax(64.0, (double)alloc_h - pad * 2.0);
    double side = fmin(avail_w, avail_h);
    app->cv_scale = side / (double)LOGO_CANVAS_SIZE;
    app->cv_ox = (alloc_w - side) * 0.5;
    app->cv_oy = (alloc_h - side) * 0.5;
}

static void widget_to_canvas(const App *app, double wx, double wy, double *cx, double *cy) {
    *cx = (wx - app->cv_ox) / app->cv_scale;
    *cy = (wy - app->cv_oy) / app->cv_scale;
}

static void layer_local_to_canvas(const Layer *l, double lx, double ly, double *cx, double *cy) {
    double rad = l->angle * (M_PI / 180.0);
    double cs = cos(rad), sn = sin(rad);
    *cx = l->x + lx * cs - ly * sn;
    *cy = l->y + lx * sn + ly * cs;
}

static DragMode hit_test_handles(const App *app, const Layer *l, double cx, double cy) {
    if (!l || l->locked) return DRAG_NONE;
    double tol = 11.0 / app->cv_scale;
    if (tol < 8.0) tol = 8.0;

    double sx = fmax(8.0, l->sx);
    double sy = fmax(8.0, l->sy);

    struct { DragMode mode; double lx, ly; } pts[] = {
        { DRAG_ROTATE,   0.0, -(sy + 26.0 / app->cv_scale) },
        { DRAG_SCALE_TL, -sx, -sy },
        { DRAG_SCALE_TR,  sx, -sy },
        { DRAG_SCALE_BL, -sx,  sy },
        { DRAG_SCALE_BR,  sx,  sy },
        { DRAG_SCALE_T,   0.0, -sy },
        { DRAG_SCALE_B,   0.0,  sy },
        { DRAG_SCALE_L,  -sx,  0.0 },
        { DRAG_SCALE_R,   sx,  0.0 }
    };
    for (size_t i = 0; i < sizeof(pts) / sizeof(pts[0]); i++) {
        double hx, hy;
        layer_local_to_canvas(l, pts[i].lx, pts[i].ly, &hx, &hy);
        if (hypot(cx - hx, cy - hy) <= tol) {
            return pts[i].mode;
        }
    }
    return DRAG_NONE;
}

/* ============================================================================
 * Interactive Vector Editor Canvas Drawing & Mouse Events
 * ========================================================================== */

static gboolean on_canvas_draw(GtkWidget *widget, cairo_t *cr, gpointer userdata) {
    App *app = (App *)userdata;
    int aw = gtk_widget_get_allocated_width(widget);
    int ah = gtk_widget_get_allocated_height(widget);
    canvas_compute_viewport(app, aw, ah);

    /* Outer workspace surround */
    cairo_set_source_rgb(cr, 0.025, 0.038, 0.055);
    cairo_rectangle(cr, 0, 0, aw, ah);
    cairo_fill(cr);

    double side = LOGO_CANVAS_SIZE * app->cv_scale;

    /* Checkerboard backdrop inside 512x512 canvas */
    cairo_save(cr);
    cairo_rectangle(cr, app->cv_ox, app->cv_oy, side, side);
    cairo_clip(cr);

    int cell = 16;
    for (int y = 0; y < (int)ceil(side); y += cell) {
        for (int x = 0; x < (int)ceil(side); x += cell) {
            int dark = ((x / cell) + (y / cell)) & 1;
            if (dark) cairo_set_source_rgb(cr, 0.045, 0.075, 0.105);
            else      cairo_set_source_rgb(cr, 0.065, 0.102, 0.140);
            cairo_rectangle(cr, app->cv_ox + x, app->cv_oy + y, cell, cell);
            cairo_fill(cr);
        }
    }

    /* Optional subtle grid */
    if (app->show_grid) {
        cairo_set_line_width(cr, 1.0);
        for (int g = 32; g < LOGO_CANVAS_SIZE; g += 32) {
            double pos = g * app->cv_scale;
            int major = (g % 128 == 0);
            cairo_set_source_rgba(cr, 0.37, 0.96, 1.0, major ? 0.18 : 0.07);
            cairo_move_to(cr, app->cv_ox + pos, app->cv_oy);
            cairo_line_to(cr, app->cv_ox + pos, app->cv_oy + side);
            cairo_move_to(cr, app->cv_ox, app->cv_oy + pos);
            cairo_line_to(cr, app->cv_ox + side, app->cv_oy + pos);
            cairo_stroke(cr);
        }
    }

    /* Draw all vector layers */
    cairo_save(cr);
    cairo_translate(cr, app->cv_ox, app->cv_oy);
    project_draw_logo_cairo(cr, &app->proj, (int)lround(side), (int)lround(side), 1);
    cairo_restore(cr);

    /* Optional PFP circular crop safe guide */
    if (app->show_pfp_guide) {
        double cx = app->cv_ox + side * 0.5;
        double cy = app->cv_oy + side * 0.5;
        double dashes[2] = {6.0, 5.0};
        cairo_set_dash(cr, dashes, 2, 0.0);
        cairo_set_line_width(cr, 1.25);
        cairo_set_source_rgba(cr, 0.37, 0.96, 1.0, 0.42);
        cairo_arc(cr, cx, cy, side * 0.49, 0, 2.0 * M_PI);
        cairo_stroke(cr);
        cairo_set_dash(cr, NULL, 0, 0.0);
    }

    /* Active magnetic snap guidelines */
    if (app->snap_guide_x) {
        cairo_set_source_rgba(cr, 1.0, 0.36, 0.36, 0.85);
        cairo_set_line_width(cr, 1.2);
        double mx = app->cv_ox + side * 0.5;
        cairo_move_to(cr, mx, app->cv_oy);
        cairo_line_to(cr, mx, app->cv_oy + side);
        cairo_stroke(cr);
    }
    if (app->snap_guide_y) {
        cairo_set_source_rgba(cr, 1.0, 0.36, 0.36, 0.85);
        cairo_set_line_width(cr, 1.2);
        double my = app->cv_oy + side * 0.5;
        cairo_move_to(cr, app->cv_ox, my);
        cairo_line_to(cr, app->cv_ox + side, my);
        cairo_stroke(cr);
    }

    cairo_restore(cr); /* end canvas clip so handles stay visible outside edges */

    /* Canvas border */
    cairo_set_source_rgba(cr, 0.37, 0.96, 1.0, 0.45);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, app->cv_ox + 0.5, app->cv_oy + 0.5, side - 1.0, side - 1.0);
    cairo_stroke(cr);

    /* Selection Gizmo (BO2 bounding box + 8 scale handles + rotation lollipop) */
    const Layer *sel = get_selected_layer(app);
    if (sel && sel->visible) {
        double sx = fmax(8.0, sel->sx);
        double sy = fmax(8.0, sel->sy);
        double wx = app->cv_ox + sel->x * app->cv_scale;
        double wy = app->cv_oy + sel->y * app->cv_scale;
        double wsx = sx * app->cv_scale;
        double wsy = sy * app->cv_scale;

        cairo_save(cr);
        cairo_translate(cr, wx, wy);
        cairo_rotate(cr, sel->angle * (M_PI / 180.0));

        /* Dashed bounding box */
        double dashes[2] = {5.0, 4.0};
        cairo_set_dash(cr, dashes, 2, 0.0);
        cairo_set_line_width(cr, 1.4);
        if (sel->locked) cairo_set_source_rgba(cr, 1.0, 0.65, 0.2, 0.9);
        else             cairo_set_source_rgba(cr, 0.37, 0.96, 1.0, 0.95);
        cairo_rectangle(cr, -wsx, -wsy, wsx * 2.0, wsy * 2.0);
        cairo_stroke(cr);
        cairo_set_dash(cr, NULL, 0, 0.0);

        if (!sel->locked) {
            /* Rotation stem + handle */
            cairo_set_source_rgba(cr, 1.0, 0.36, 0.36, 0.95);
            cairo_set_line_width(cr, 1.6);
            cairo_move_to(cr, 0, -wsy);
            cairo_line_to(cr, 0, -wsy - 26.0);
            cairo_stroke(cr);

            cairo_arc(cr, 0, -wsy - 26.0, 6.0, 0, 2.0 * M_PI);
            cairo_fill_preserve(cr);
            cairo_set_source_rgb(cr, 0.03, 0.05, 0.08);
            cairo_set_line_width(cr, 1.5);
            cairo_stroke(cr);

            /* 8 Scale handles (4 corners + 4 edges) */
            double hpts[8][2] = {
                {-wsx, -wsy}, {wsx, -wsy}, {-wsx, wsy}, {wsx, wsy},
                {0, -wsy},    {0, wsy},    {-wsx, 0},   {wsx, 0}
            };
            for (int i = 0; i < 8; i++) {
                double sz = (i < 4) ? 5.0 : 4.0;
                cairo_rectangle(cr, hpts[i][0] - sz, hpts[i][1] - sz, sz * 2.0, sz * 2.0);
                if (i < 4) cairo_set_source_rgb(cr, 0.37, 0.96, 1.0);
                else       cairo_set_source_rgb(cr, 0.95, 0.85, 0.38);
                cairo_fill_preserve(cr);
                cairo_set_source_rgb(cr, 0.03, 0.05, 0.08);
                cairo_set_line_width(cr, 1.2);
                cairo_stroke(cr);
            }
        }
        cairo_restore(cr);
    }

    return FALSE;
}

static gboolean on_canvas_button_press(GtkWidget *widget, GdkEventButton *ev, gpointer userdata) {
    App *app = (App *)userdata;
    if (ev->button != 1) return FALSE;
    gtk_widget_grab_focus(widget);

    double cx, cy;
    widget_to_canvas(app, ev->x, ev->y, &cx, &cy);

    Layer *sel = get_selected_layer(app);
    DragMode hm = hit_test_handles(app, sel, cx, cy);
    if (hm != DRAG_NONE && sel) {
        app->drag_mode = hm;
        app->drag_start_cx = cx;
        app->drag_start_cy = cy;
        app->drag_orig_layer = *sel;
        return TRUE;
    }

    int hit = project_hit_test(&app->proj, cx, cy);
    if (hit != app->proj.selected) {
        app->proj.selected = hit;
        sync_all_ui(app);
    }
    sel = get_selected_layer(app);
    if (sel && !sel->locked) {
        app->drag_mode = DRAG_MOVE;
        app->drag_start_cx = cx;
        app->drag_start_cy = cy;
        app->drag_orig_layer = *sel;
    }
    gtk_widget_queue_draw(app->canvas_area);
    return TRUE;
}

static gboolean on_canvas_motion(GtkWidget *widget, GdkEventMotion *ev, gpointer userdata) {
    (void)widget;
    App *app = (App *)userdata;
    if (app->drag_mode == DRAG_NONE) return FALSE;
    Layer *sel = get_selected_layer(app);
    if (!sel) return FALSE;

    double cx, cy;
    widget_to_canvas(app, ev->x, ev->y, &cx, &cy);
    int shift = (ev->state & GDK_SHIFT_MASK) != 0;
    app->snap_guide_x = 0;
    app->snap_guide_y = 0;

    if (app->drag_mode == DRAG_MOVE) {
        double nx = app->drag_orig_layer.x + (cx - app->drag_start_cx);
        double ny = app->drag_orig_layer.y + (cy - app->drag_start_cy);
        if (app->snap_grid) {
            if (fabs(nx - 256.0) < 9.0) { nx = 256.0; app->snap_guide_x = 1; }
            else nx = round(nx / 8.0) * 8.0;
            if (fabs(ny - 256.0) < 9.0) { ny = 256.0; app->snap_guide_y = 1; }
            else ny = round(ny / 8.0) * 8.0;
        }
        sel->x = fmax(-128.0, fmin(LOGO_CANVAS_SIZE + 128.0, nx));
        sel->y = fmax(-128.0, fmin(LOGO_CANVAS_SIZE + 128.0, ny));
    } else if (app->drag_mode == DRAG_ROTATE) {
        double ang = atan2(cy - sel->y, cx - sel->x) * (180.0 / M_PI) + 90.0;
        while (ang > 180.0) ang -= 360.0;
        while (ang < -180.0) ang += 360.0;
        if (shift || app->snap_grid) {
            double step = shift ? 15.0 : 5.0;
            ang = round(ang / step) * step;
        }
        sel->angle = ang;
    } else {
        /* Transform cursor into layer's local unrotated space */
        double dx = cx - app->drag_orig_layer.x;
        double dy = cy - app->drag_orig_layer.y;
        double rad = -app->drag_orig_layer.angle * (M_PI / 180.0);
        double cs = cos(rad), sn = sin(rad);
        double lx = fabs(dx * cs - dy * sn);
        double ly = fabs(dx * sn + dy * cs);
        if (lx < 6.0) lx = 6.0;
        if (ly < 6.0) ly = 6.0;
        if (lx > 400.0) lx = 400.0;
        if (ly > 400.0) ly = 400.0;

        int is_corner = (app->drag_mode == DRAG_SCALE_TL || app->drag_mode == DRAG_SCALE_TR ||
                         app->drag_mode == DRAG_SCALE_BL || app->drag_mode == DRAG_SCALE_BR);
        if (is_corner) {
            int uniform = app->fixed_scale ? !shift : shift;
            if (uniform) {
                double ratio = app->drag_orig_layer.sy / fmax(1.0, app->drag_orig_layer.sx);
                double base = fmax(lx, ly / fmax(0.1, ratio));
                sel->sx = fmax(6.0, fmin(400.0, base));
                sel->sy = fmax(6.0, fmin(400.0, base * ratio));
            } else {
                sel->sx = lx;
                sel->sy = ly;
            }
        } else if (app->drag_mode == DRAG_SCALE_L || app->drag_mode == DRAG_SCALE_R) {
            sel->sx = lx;
        } else if (app->drag_mode == DRAG_SCALE_T || app->drag_mode == DRAG_SCALE_B) {
            sel->sy = ly;
        }
    }

    sync_layer_inspector(app);
    mark_project_changed(app, 0);
    return TRUE;
}

static gboolean on_canvas_button_release(GtkWidget *widget, GdkEventButton *ev, gpointer userdata) {
    (void)widget; (void)ev;
    App *app = (App *)userdata;
    if (app->drag_mode != DRAG_NONE) {
        app->drag_mode = DRAG_NONE;
        app->snap_guide_x = 0;
        app->snap_guide_y = 0;
        mark_project_changed(app, 1);
        refresh_layer_list(app);
    }
    return TRUE;
}

static gboolean on_canvas_scroll(GtkWidget *widget, GdkEventScroll *ev, gpointer userdata) {
    (void)widget;
    App *app = (App *)userdata;
    Layer *sel = get_selected_layer(app);
    if (!sel || sel->locked) return FALSE;

    int up = (ev->direction == GDK_SCROLL_UP || (ev->direction == GDK_SCROLL_SMOOTH && ev->delta_y < 0));
    int down = (ev->direction == GDK_SCROLL_DOWN || (ev->direction == GDK_SCROLL_SMOOTH && ev->delta_y > 0));
    if (!up && !down) return FALSE;

    if (ev->state & GDK_SHIFT_MASK) {
        sel->angle += up ? -5.0 : 5.0;
        if (sel->angle > 180.0) sel->angle -= 360.0;
        if (sel->angle < -180.0) sel->angle += 360.0;
    } else {
        double f = up ? 1.06 : 1.0 / 1.06;
        sel->sx = fmax(6.0, fmin(400.0, sel->sx * f));
        sel->sy = fmax(6.0, fmin(400.0, sel->sy * f));
    }
    sync_layer_inspector(app);
    mark_project_changed(app, 1);
    return TRUE;
}

/* ============================================================================
 * Live Animated Holocall Preview Drawing & Timer
 * ========================================================================== */

static gboolean on_preview_draw(GtkWidget *widget, cairo_t *cr, gpointer userdata) {
    App *app = (App *)userdata;
    int aw = gtk_widget_get_allocated_width(widget);
    int ah = gtk_widget_get_allocated_height(widget);

    cairo_set_source_rgb(cr, 0.02, 0.03, 0.047);
    cairo_rectangle(cr, 0, 0, aw, ah);
    cairo_fill(cr);

    double aspect = (app->proj.holo.layout == LAYOUT_PFP) ? 1.0 : (720.0 / 600.0);
    double pad = 14.0;
    double avail_w = fmax(64.0, (double)aw - pad * 2.0);
    double avail_h = fmax(64.0, (double)ah - pad * 2.0);

    int tw, th;
    if (avail_w * aspect <= avail_h) {
        tw = (int)avail_w;
        th = (int)lround(avail_w * aspect);
    } else {
        th = (int)avail_h;
        tw = (int)lround(avail_h / aspect);
    }
    /* Cap preview render width at 520px for blazing 60fps responsiveness */
    double draw_scale = 1.0;
    int rw = tw, rh = th;
    if (rw > 520) {
        draw_scale = (double)tw / 520.0;
        rw = 520;
        rh = (int)lround(520.0 * aspect);
    }

    double ox = (aw - tw) * 0.5;
    double oy = (ah - th) * 0.5;

    cairo_save(cr);
    cairo_translate(cr, ox, oy);
    if (draw_scale != 1.0) cairo_scale(cr, draw_scale, draw_scale);

    int frame_idx = (int)floor(app->anim_t * (double)(app->proj.holo.fps > 0 ? app->proj.holo.fps : 12));
    int nseed = app->proj.holo.seed + (frame_idx / 10);
    holo_renderer_draw_frame(&app->renderer, cr, &app->proj, rw, rh, app->anim_t, nseed, 1);
    cairo_restore(cr);

    /* Subtle frame outline */
    cairo_set_source_rgba(cr, 0.37, 0.96, 1.0, 0.3);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, ox + 0.5, oy + 0.5, tw - 1.0, th - 1.0);
    cairo_stroke(cr);
    return FALSE;
}

static gboolean on_anim_tick(gpointer userdata) {
    App *app = (App *)userdata;
    if (app->preview_playing && gtk_widget_get_visible(app->preview_frame)) {
        app->anim_t += 0.033;
        if (app->anim_t >= HOLO_LOOP_SEC) app->anim_t -= HOLO_LOOP_SEC;
        gtk_widget_queue_draw(app->preview_area);
    }
    return G_SOURCE_CONTINUE;
}

/* ============================================================================
 * Layer Operations (Add, Duplicate, Delete, Reorder, Copy/Paste, Flip)
 * ========================================================================== */

static void add_symbol_layer(App *app, const char *symbol_id, const char *display_name) {
    if (app->proj.layer_count >= MAX_LAYERS) {
        set_status(app, "Maximum layer limit (%d) reached", MAX_LAYERS);
        return;
    }
    Layer *l = &app->proj.layers[app->proj.layer_count];
    layer_init_default(l, symbol_id, display_name);
    if (strcmp(symbol_id, "text") == 0) {
        snprintf(l->text, sizeof(l->text), "CYBER");
        l->sx = 150.0; l->sy = 80.0;
    }
    app->proj.selected = app->proj.layer_count;
    app->proj.layer_count++;
    sync_all_ui(app);
    mark_project_changed(app, 1);
    set_status(app, "Added layer: %s", l->name);
}

static void duplicate_selected_layer(App *app) {
    Layer *sel = get_selected_layer(app);
    if (!sel || app->proj.layer_count >= MAX_LAYERS) return;
    Layer copy = *sel;
    copy.x = fmin(LOGO_CANVAS_SIZE - 16.0, copy.x + 14.0);
    copy.y = fmin(LOGO_CANVAS_SIZE - 16.0, copy.y + 14.0);
    copy.locked = 0;
    int pos = app->proj.selected + 1;
    memmove(&app->proj.layers[pos + 1], &app->proj.layers[pos],
            sizeof(Layer) * (size_t)(app->proj.layer_count - pos));
    app->proj.layers[pos] = copy;
    app->proj.layer_count++;
    app->proj.selected = pos;
    sync_all_ui(app);
    mark_project_changed(app, 1);
    set_status(app, "Duplicated layer: %s", copy.name);
}

static void delete_selected_layer(App *app) {
    if (app->proj.selected < 0 || app->proj.selected >= app->proj.layer_count) return;
    int idx = app->proj.selected;
    memmove(&app->proj.layers[idx], &app->proj.layers[idx + 1],
            sizeof(Layer) * (size_t)(app->proj.layer_count - idx - 1));
    app->proj.layer_count--;
    if (app->proj.layer_count == 0) app->proj.selected = -1;
    else if (idx >= app->proj.layer_count) app->proj.selected = app->proj.layer_count - 1;
    sync_all_ui(app);
    mark_project_changed(app, 1);
    set_status(app, "Deleted layer");
}

static void move_selected_layer(App *app, int delta) {
    int idx = app->proj.selected;
    int dst = idx + delta;
    if (idx < 0 || dst < 0 || dst >= app->proj.layer_count) return;
    Layer tmp = app->proj.layers[idx];
    app->proj.layers[idx] = app->proj.layers[dst];
    app->proj.layers[dst] = tmp;
    app->proj.selected = dst;
    sync_all_ui(app);
    mark_project_changed(app, 1);
}

/* ============================================================================
 * Symbol Picker & Layer Stack Thumbnail Rendering
 * ========================================================================== */

static gboolean on_symbol_thumb_draw(GtkWidget *w, cairo_t *cr, gpointer userdata) {
    (void)userdata;
    const char *sym_id = (const char *)g_object_get_data(G_OBJECT(w), "sym-id");
    const SymbolDef *sym = symbols_find(sym_id);
    if (!sym) return FALSE;
    int aw = gtk_widget_get_allocated_width(w);
    int ah = gtk_widget_get_allocated_height(w);
    cairo_save(cr);
    cairo_translate(cr, aw * 0.5, ah * 0.5);
    double s = fmin(aw, ah) * 0.42 / 100.0;
    cairo_scale(cr, s, s);
    LayerStyle st = sym->default_outline ? STYLE_OUTLINE : STYLE_FILL;
    symbol_draw_cairo(cr, sym, st, 0.72, 0.96, 1.0, 0.0, 0.0, 0.0, 8.0, 0.96);
    cairo_restore(cr);
    return FALSE;
}

static void on_symbol_btn_clicked(GtkButton *btn, gpointer userdata) {
    App *app = (App *)userdata;
    const char *sym_id = (const char *)g_object_get_data(G_OBJECT(btn), "sym-id");
    const SymbolDef *sym = symbols_find(sym_id);
    if (sym) add_symbol_layer(app, sym->id, sym->name);
}

static const char *get_active_pack_id(App *app) {
    if (!app || !app->sym_notebook) return NULL;
    int page = gtk_notebook_get_current_page(GTK_NOTEBOOK(app->sym_notebook));
    if (page < 0) return NULL;
    GtkWidget *child = gtk_notebook_get_nth_page(GTK_NOTEBOOK(app->sym_notebook), page);
    if (!child) return NULL;
    return (const char *)g_object_get_data(G_OBJECT(child), "pack-id");
}

static void rebuild_symbol_palette(App *app, const char *focus_pack_id) {
    if (!app || !app->sym_notebook) return;

    char prev_pack[128] = "";
    if (!focus_pack_id) {
        const char *cur = get_active_pack_id(app);
        if (cur) snprintf(prev_pack, sizeof(prev_pack), "%s", cur);
    }
    const char *want_pack = focus_pack_id ? focus_pack_id : (prev_pack[0] ? prev_pack : NULL);

    while (gtk_notebook_get_n_pages(GTK_NOTEBOOK(app->sym_notebook)) > 0) {
        gtk_notebook_remove_page(GTK_NOTEBOOK(app->sym_notebook), -1);
    }

    int target_page = 0;
    int added_pages = 0;
    int npacks = icon_packs_count();
    for (int p = 0; p < npacks; p++) {
        const IconPack *pack = icon_packs_get(p);
        if (!pack || !pack->enabled) continue;

        GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                       GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        g_object_set_data_full(G_OBJECT(scroll), "pack-id", g_strdup(pack->id), g_free);

        GtkWidget *flow = gtk_flow_box_new();
        gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
        gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), 4);
        gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(flow), 3);
        gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow), 4);
        gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow), 4);
        gtk_container_set_border_width(GTK_CONTAINER(flow), 6);

        for (int i = 0; i < pack->symbol_count; i++) {
            const SymbolDef *sym = &pack->symbols[i];
            GtkWidget *btn = gtk_button_new();
            gtk_widget_set_tooltip_text(btn, sym->name);
            gtk_style_context_add_class(gtk_widget_get_style_context(btn), "sym-btn");

            GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
            GtkWidget *da = gtk_drawing_area_new();
            gtk_widget_set_size_request(da, 44, 38);
            g_object_set_data_full(G_OBJECT(da), "sym-id", g_strdup(sym->id), g_free);
            g_signal_connect(da, "draw", G_CALLBACK(on_symbol_thumb_draw), NULL);

            GtkWidget *lbl = gtk_label_new(sym->name);
            gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_END);
            gtk_label_set_max_width_chars(GTK_LABEL(lbl), 9);
            gtk_style_context_add_class(gtk_widget_get_style_context(lbl), "sym-lbl");

            gtk_box_pack_start(GTK_BOX(vbox), da, TRUE, TRUE, 0);
            gtk_box_pack_start(GTK_BOX(vbox), lbl, FALSE, FALSE, 0);
            gtk_container_add(GTK_CONTAINER(btn), vbox);

            g_object_set_data_full(G_OBJECT(btn), "sym-id", g_strdup(sym->id), g_free);
            g_signal_connect(btn, "clicked", G_CALLBACK(on_symbol_btn_clicked), app);
            gtk_container_add(GTK_CONTAINER(flow), btn);
        }

        gtk_container_add(GTK_CONTAINER(scroll), flow);

        GtkWidget *tab_lbl = gtk_label_new(pack->name);
        char tip[512];
        snprintf(tip, sizeof(tip), "%s (%d icons)%s%s%s",
                 pack->name, pack->symbol_count,
                 (pack->description && pack->description[0]) ? "\n" : "",
                 (pack->description && pack->description[0]) ? pack->description : "",
                 pack->builtin ? "\n[Built-in pack]" : "\n[Custom imported pack]");
        gtk_widget_set_tooltip_text(tab_lbl, tip);

        gtk_notebook_append_page(GTK_NOTEBOOK(app->sym_notebook), scroll, tab_lbl);
        if (want_pack && strcmp(pack->id, want_pack) == 0) {
            target_page = added_pages;
        }
        added_pages++;
    }

    if (added_pages == 0) {
        GtkWidget *empty = gtk_label_new("No icon packs enabled.\nClick Import… or Manage… above.");
        gtk_label_set_justify(GTK_LABEL(empty), GTK_JUSTIFY_CENTER);
        gtk_notebook_append_page(GTK_NOTEBOOK(app->sym_notebook), empty, gtk_label_new("Empty"));
    }

    gtk_widget_show_all(app->sym_notebook);
    gtk_notebook_set_current_page(GTK_NOTEBOOK(app->sym_notebook), target_page);
}

static void on_btn_import_pack(GtkButton *b, gpointer userdata) {
    (void)b;
    App *app = (App *)userdata;
    action_import_icon_pack(app, GTK_WINDOW(app->window));
}

static void on_btn_export_active_pack(GtkButton *b, gpointer userdata) {
    (void)b;
    App *app = (App *)userdata;
    const char *pid = get_active_pack_id(app);
    if (!pid) {
        set_status(app, "No active icon pack selected to export");
        return;
    }
    action_export_icon_pack(app, pid, GTK_WINDOW(app->window));
}

static void on_btn_manage_packs(GtkButton *b, gpointer userdata) {
    (void)b;
    open_pack_manager_dialog((App *)userdata);
}

static GtkWidget *build_symbol_palette(App *app) {
    GtkWidget *vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);

    GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(hdr), 4);
    GtkWidget *lbl = gtk_label_new("ICON PACKS");
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(lbl), "section-hdr");

    GtkWidget *b_imp = gtk_button_new_with_label("Import…");
    GtkWidget *b_exp = gtk_button_new_with_label("Export…");
    GtkWidget *b_mgr = gtk_button_new_with_label("Packs…");
    gtk_widget_set_tooltip_text(b_imp, "Import a modular icon pack (.holopack.json)");
    gtk_widget_set_tooltip_text(b_exp, "Export the active icon pack tab to .holopack.json");
    gtk_widget_set_tooltip_text(b_mgr, "Manage installed icon packs (enable, export, remove, reload)");
    g_signal_connect(b_imp, "clicked", G_CALLBACK(on_btn_import_pack), app);
    g_signal_connect(b_exp, "clicked", G_CALLBACK(on_btn_export_active_pack), app);
    g_signal_connect(b_mgr, "clicked", G_CALLBACK(on_btn_manage_packs), app);

    gtk_box_pack_start(GTK_BOX(hdr), lbl, TRUE, TRUE, 2);
    gtk_box_pack_start(GTK_BOX(hdr), b_imp, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hdr), b_exp, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hdr), b_mgr, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hdr, FALSE, FALSE, 0);

    app->sym_notebook = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(app->sym_notebook), TRUE);
    rebuild_symbol_palette(app, NULL);
    gtk_box_pack_start(GTK_BOX(vb), app->sym_notebook, TRUE, TRUE, 0);
    return vb;
}

static gboolean on_layer_thumb_draw(GtkWidget *w, cairo_t *cr, gpointer userdata) {
    App *app = (App *)userdata;
    int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "layer-idx"));
    if (idx < 0 || idx >= app->proj.layer_count) return FALSE;
    const Layer *l = &app->proj.layers[idx];

    int aw = gtk_widget_get_allocated_width(w);
    int ah = gtk_widget_get_allocated_height(w);
    cairo_set_source_rgb(cr, 0.04, 0.07, 0.10);
    cairo_rectangle(cr, 0, 0, aw, ah);
    cairo_fill(cr);

    /* Render layer centered inside mini-preview */
    Layer mini = *l;
    mini.x = LOGO_CANVAS_SIZE * 0.5;
    mini.y = LOGO_CANVAS_SIZE * 0.5;
    double m = fmax(mini.sx, mini.sy);
    if (m > 0.1) {
        double k = 190.0 / m;
        mini.sx *= k;
        mini.sy *= k;
    }
    mini.visible = 1;
    mini.opacity = 1.0;

    cairo_save(cr);
    cairo_scale(cr, (double)aw / LOGO_CANVAS_SIZE, (double)ah / LOGO_CANVAS_SIZE);
    layer_draw_cairo(cr, &mini);
    cairo_restore(cr);
    return FALSE;
}

static void on_layer_row_selected(GtkListBox *box, GtkListBoxRow *row, gpointer userdata) {
    (void)box;
    App *app = (App *)userdata;
    if (app->updating_ui || !row) return;
    int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "layer-idx"));
    app->proj.selected = idx;
    sync_layer_inspector(app);
    gtk_widget_queue_draw(app->canvas_area);
}

static void refresh_layer_list(App *app) {
    app->updating_ui = 1;
    GList *children = gtk_container_get_children(GTK_CONTAINER(app->layer_listbox));
    for (GList *it = children; it; it = it->next) {
        gtk_widget_destroy(GTK_WIDGET(it->data));
    }
    g_list_free(children);

    char cnt[64];
    snprintf(cnt, sizeof(cnt), "LAYERS (%d / %d)", app->proj.layer_count, MAX_LAYERS);
    gtk_label_set_text(GTK_LABEL(app->layer_count_label), cnt);

    GtkListBoxRow *sel_row = NULL;
    /* Display top layer first (reverse order of draw stack) */
    for (int i = app->proj.layer_count - 1; i >= 0; i--) {
        const Layer *l = &app->proj.layers[i];
        GtkWidget *row = gtk_list_box_row_new();
        g_object_set_data(G_OBJECT(row), "layer-idx", GINT_TO_POINTER(i));

        GtkWidget *hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_container_set_border_width(GTK_CONTAINER(hb), 3);

        GtkWidget *thumb = gtk_drawing_area_new();
        gtk_widget_set_size_request(thumb, 28, 28);
        g_object_set_data(G_OBJECT(thumb), "layer-idx", GINT_TO_POINTER(i));
        g_signal_connect(thumb, "draw", G_CALLBACK(on_layer_thumb_draw), app);

        char label_txt[128];
        snprintf(label_txt, sizeof(label_txt), "%02d  %s%s%s",
                 i + 1, l->name,
                 l->visible ? "" : " [hidden]",
                 l->locked ? " [lock]" : "");
        GtkWidget *lbl = gtk_label_new(label_txt);
        gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_END);

        gtk_box_pack_start(GTK_BOX(hb), thumb, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(hb), lbl, TRUE, TRUE, 0);
        gtk_container_add(GTK_CONTAINER(row), hb);
        gtk_list_box_insert(GTK_LIST_BOX(app->layer_listbox), row, -1);

        if (i == app->proj.selected) sel_row = GTK_LIST_BOX_ROW(row);
    }

    gtk_widget_show_all(app->layer_listbox);
    if (sel_row) {
        gtk_list_box_select_row(GTK_LIST_BOX(app->layer_listbox), sel_row);
    }
    app->updating_ui = 0;
}

/* ============================================================================
 * Layer Inspector & Holocall FX Inspector Sync + Signal Callbacks
 * ========================================================================== */

static void sync_layer_inspector(App *app) {
    app->updating_ui = 1;
    Layer *l = get_selected_layer(app);
    gtk_widget_set_sensitive(app->insp_box, l != NULL);
    if (l) {
        gtk_entry_set_text(GTK_ENTRY(app->e_layer_name), l->name);
        int is_text = (strcmp(l->symbol_id, "text") == 0);
        gtk_widget_set_visible(app->row_layer_text, is_text);
        if (is_text) gtk_entry_set_text(GTK_ENTRY(app->e_layer_text), l->text);

        gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->sp_x), l->x);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->sp_y), l->y);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->sp_sx), l->sx);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->sp_sy), l->sy);
        gtk_range_set_value(GTK_RANGE(app->sc_angle), l->angle);
        gtk_combo_box_set_active(GTK_COMBO_BOX(app->cb_style), (int)l->style);
        gtk_range_set_value(GTK_RANGE(app->sc_stroke), l->stroke_width);
        gtk_range_set_value(GTK_RANGE(app->sc_opacity), l->opacity * 100.0);

        GdkRGBA col;
        set_rgba_from_hex(&col, l->color);
        gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(app->btn_color), &col);
        set_rgba_from_hex(&col, l->stroke_color);
        gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(app->btn_stroke_color), &col);

        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app->chk_visible), l->visible);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app->chk_locked), l->locked);
    }
    app->updating_ui = 0;
}

static void sync_holo_inspector(App *app) {
    app->updating_ui = 1;
    const HoloConfig *c = &app->proj.holo;
    gtk_combo_box_set_active(GTK_COMBO_BOX(app->cb_layout), c->layout == LAYOUT_PFP ? 1 : 0);
    gtk_combo_box_set_active(GTK_COMBO_BOX(app->cb_fit), c->fit == FIT_CONTAIN ? 1 : 0);
    gtk_entry_set_text(GTK_ENTRY(app->e_holo_name), c->name);
    gtk_entry_set_text(GTK_ENTRY(app->e_holo_header), c->header);
    gtk_entry_set_text(GTK_ENTRY(app->e_holo_footer), c->footer);
    gtk_range_set_value(GTK_RANGE(app->sc_signal), c->signal);

    GdkRGBA col;
    set_rgba_from_hex(&col, c->color);
    gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(app->btn_holo_color), &col);
    set_rgba_from_hex(&col, c->accent);
    gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(app->btn_holo_accent), &col);

    gtk_range_set_value(GTK_RANGE(app->sc_contrast), c->contrast);
    gtk_range_set_value(GTK_RANGE(app->sc_glow), c->glow);
    gtk_range_set_value(GTK_RANGE(app->sc_chroma), c->chroma);
    gtk_range_set_value(GTK_RANGE(app->sc_glitch), c->glitch);
    gtk_range_set_value(GTK_RANGE(app->sc_bands), c->bands);
    gtk_range_set_value(GTK_RANGE(app->sc_noise), c->noise);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->sp_seed), c->seed);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->sp_png_size), c->size);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->sp_gif_size), c->gif_size);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->sp_gif_fps), c->fps);
    app->updating_ui = 0;
}

static void sync_all_ui(App *app) {
    refresh_layer_list(app);
    sync_layer_inspector(app);
    sync_holo_inspector(app);
    update_window_title(app);
}

static void on_layer_prop_changed(GtkWidget *w, gpointer userdata) {
    App *app = (App *)userdata;
    if (app->updating_ui) return;
    Layer *l = get_selected_layer(app);
    if (!l) return;

    if (w == app->e_layer_name) {
        snprintf(l->name, sizeof(l->name), "%s", gtk_entry_get_text(GTK_ENTRY(w)));
        refresh_layer_list(app);
        return;
    } else if (w == app->e_layer_text) {
        snprintf(l->text, sizeof(l->text), "%s", gtk_entry_get_text(GTK_ENTRY(w)));
    } else if (w == app->sp_x) {
        l->x = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w));
    } else if (w == app->sp_y) {
        l->y = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w));
    } else if (w == app->sp_sx) {
        double nv = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w));
        if (app->fixed_scale && l->sx > 0.1) {
            l->sy = fmax(6.0, fmin(400.0, l->sy * (nv / l->sx)));
            app->updating_ui = 1;
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->sp_sy), l->sy);
            app->updating_ui = 0;
        }
        l->sx = nv;
    } else if (w == app->sp_sy) {
        double nv = gtk_spin_button_get_value(GTK_SPIN_BUTTON(w));
        if (app->fixed_scale && l->sy > 0.1) {
            l->sx = fmax(6.0, fmin(400.0, l->sx * (nv / l->sy)));
            app->updating_ui = 1;
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(app->sp_sx), l->sx);
            app->updating_ui = 0;
        }
        l->sy = nv;
    } else if (w == app->sc_angle) {
        l->angle = gtk_range_get_value(GTK_RANGE(w));
    } else if (w == app->cb_style) {
        l->style = (LayerStyle)gtk_combo_box_get_active(GTK_COMBO_BOX(w));
    } else if (w == app->sc_stroke) {
        l->stroke_width = gtk_range_get_value(GTK_RANGE(w));
    } else if (w == app->sc_opacity) {
        l->opacity = gtk_range_get_value(GTK_RANGE(w)) / 100.0;
    } else if (w == app->btn_color) {
        GdkRGBA c;
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(w), &c);
        format_hex_rgb(c.red, c.green, c.blue, l->color);
        refresh_layer_list(app);
    } else if (w == app->btn_stroke_color) {
        GdkRGBA c;
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(w), &c);
        format_hex_rgb(c.red, c.green, c.blue, l->stroke_color);
        refresh_layer_list(app);
    } else if (w == app->chk_visible) {
        l->visible = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)) ? 1 : 0;
        refresh_layer_list(app);
    } else if (w == app->chk_locked) {
        l->locked = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)) ? 1 : 0;
        refresh_layer_list(app);
    }

    mark_project_changed(app, 1);
}

static void on_swatch_clicked(GtkButton *btn, gpointer userdata) {
    App *app = (App *)userdata;
    Layer *l = get_selected_layer(app);
    if (!l) return;
    const char *hex = (const char *)g_object_get_data(G_OBJECT(btn), "hex");
    if (!hex) return;
    snprintf(l->color, sizeof(l->color), "%s", hex);
    sync_layer_inspector(app);
    refresh_layer_list(app);
    mark_project_changed(app, 1);
}

static void on_holo_prop_changed(GtkWidget *w, gpointer userdata) {
    App *app = (App *)userdata;
    if (app->updating_ui) return;
    HoloConfig *c = &app->proj.holo;

    if (w == app->cb_layout)       c->layout = gtk_combo_box_get_active(GTK_COMBO_BOX(w)) == 1 ? LAYOUT_PFP : LAYOUT_CALL;
    else if (w == app->cb_fit)     c->fit = gtk_combo_box_get_active(GTK_COMBO_BOX(w)) == 1 ? FIT_CONTAIN : FIT_COVER;
    else if (w == app->e_holo_name)   snprintf(c->name, sizeof(c->name), "%s", gtk_entry_get_text(GTK_ENTRY(w)));
    else if (w == app->e_holo_header) snprintf(c->header, sizeof(c->header), "%s", gtk_entry_get_text(GTK_ENTRY(w)));
    else if (w == app->e_holo_footer) snprintf(c->footer, sizeof(c->footer), "%s", gtk_entry_get_text(GTK_ENTRY(w)));
    else if (w == app->sc_signal)  c->signal = (int)lround(gtk_range_get_value(GTK_RANGE(w)));
    else if (w == app->btn_holo_color) {
        GdkRGBA rgba;
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(w), &rgba);
        format_hex_rgb(rgba.red, rgba.green, rgba.blue, c->color);
    } else if (w == app->btn_holo_accent) {
        GdkRGBA rgba;
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(w), &rgba);
        format_hex_rgb(rgba.red, rgba.green, rgba.blue, c->accent);
    }
    else if (w == app->sc_contrast) c->contrast = gtk_range_get_value(GTK_RANGE(w));
    else if (w == app->sc_glow)     c->glow     = gtk_range_get_value(GTK_RANGE(w));
    else if (w == app->sc_chroma)   c->chroma   = gtk_range_get_value(GTK_RANGE(w));
    else if (w == app->sc_glitch)   c->glitch   = (int)lround(gtk_range_get_value(GTK_RANGE(w)));
    else if (w == app->sc_bands)    c->bands    = (int)lround(gtk_range_get_value(GTK_RANGE(w)));
    else if (w == app->sc_noise)    c->noise    = gtk_range_get_value(GTK_RANGE(w));
    else if (w == app->sp_seed)     c->seed     = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w));
    else if (w == app->sp_png_size) c->size     = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w));
    else if (w == app->sp_gif_size) c->gif_size = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w));
    else if (w == app->sp_gif_fps)  c->fps      = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w));

    app->dirty = 1;
    app->saved_cursor = -1;
    update_window_title(app);
    mark_project_changed(app, 0);
}

static void on_preset_combo_changed(GtkComboBox *cb, gpointer userdata) {
    App *app = (App *)userdata;
    if (app->updating_ui) return;
    int idx = gtk_combo_box_get_active(cb);
    if (idx <= 0 || idx > app->preset_count) return;
    char err[256];
    if (holo_preset_load_json(&app->proj.holo, app->preset_paths[idx - 1], err, sizeof(err))) {
        sync_holo_inspector(app);
        mark_project_changed(app, 1);
        set_status(app, "Loaded preset: %s", app->preset_paths[idx - 1]);
    } else {
        set_status(app, "%s", err);
    }
}

/* ============================================================================
 * File Dialogs: Project Open/Save, Preset Open/Save, PNG/GIF/SVG Export
 * ========================================================================== */

static char *run_file_dialog(App *app, const char *title, GtkFileChooserAction action,
                             const char *default_name, const char *filter_name, const char *pattern) {
    GtkWidget *dlg = gtk_file_chooser_dialog_new(
        title, GTK_WINDOW(app->window), action,
        "_Cancel", GTK_RESPONSE_CANCEL,
        action == GTK_FILE_CHOOSER_ACTION_SAVE ? "_Save" : "_Open", GTK_RESPONSE_ACCEPT,
        NULL);
    if (action == GTK_FILE_CHOOSER_ACTION_SAVE) {
        gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dlg), TRUE);
        if (default_name) gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dlg), default_name);
    }
    if (pattern) {
        GtkFileFilter *flt = gtk_file_filter_new();
        gtk_file_filter_set_name(flt, filter_name);
        gtk_file_filter_add_pattern(flt, pattern);
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), flt);

        GtkFileFilter *all = gtk_file_filter_new();
        gtk_file_filter_set_name(all, "All Files");
        gtk_file_filter_add_pattern(all, "*");
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), all);
    }

    char *out = NULL;
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        out = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
    }
    gtk_widget_destroy(dlg);
    return out;
}

static void on_gif_progress(double frac, void *userdata) {
    App *app = (App *)userdata;
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app->progress_bar), frac);
    while (gtk_events_pending()) gtk_main_iteration();
}

static int action_save_project(App *app, int force_dialog) {
    char *path = NULL;
    if (!force_dialog && app->current_path[0]) {
        path = g_strdup(app->current_path);
    } else {
        path = run_file_dialog(app, "Save Raw Logo Project", GTK_FILE_CHOOSER_ACTION_SAVE,
                               "emblem.holologo.json", "Holocall Logo Project (*.holologo.json)", "*.json");
    }
    if (!path) return 0;
    char err[256];
    int ok = project_save_json(&app->proj, path, err, sizeof(err));
    if (ok) {
        snprintf(app->current_path, sizeof(app->current_path), "%s", path);
        snapshot_current_before_replace(app);
        app->dirty = 0;
        app->saved_cursor = app->history.cursor;
        update_window_title(app);
        set_status(app, "Saved project: %s", path);
    } else {
        set_status(app, "Save error: %s", err);
    }
    g_free(path);
    return ok;
}

static int confirm_discard_or_save(App *app, const char *action_verb, int undoable) {
    if (!app->dirty) return 1;

    GtkWidget *dlg = gtk_message_dialog_new(
        GTK_WINDOW(app->window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
        "Save changes before %s?", action_verb);
    gtk_message_dialog_format_secondary_text(
        GTK_MESSAGE_DIALOG(dlg),
        "%s",
        undoable
            ? "You have unsaved changes. You can save them first, discard them (Ctrl+Z can still undo back to this emblem), or cancel."
            : "Your unsaved changes will be lost if you don't save them.");
    gtk_dialog_add_buttons(
        GTK_DIALOG(dlg),
        "_Cancel",  GTK_RESPONSE_CANCEL,
        "_Discard", GTK_RESPONSE_NO,
        "_Save…",   GTK_RESPONSE_YES,
        NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_YES);

    int resp = gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);

    if (resp == GTK_RESPONSE_YES) {
        return action_save_project(app, 0);
    }
    return resp == GTK_RESPONSE_NO;
}

static void action_open_project(App *app) {
    if (!confirm_discard_or_save(app, "opening another project", 1)) return;
    char *path = run_file_dialog(app, "Open Raw Logo Project", GTK_FILE_CHOOSER_ACTION_OPEN,
                                 NULL, "Holocall Logo Project (*.json)", "*.json");
    if (!path) return;
    LogoProject loaded;
    char err[256];
    if (project_load_json(&loaded, path, err, sizeof(err))) {
        snapshot_current_before_replace(app);
        app->proj = loaded;
        snprintf(app->current_path, sizeof(app->current_path), "%s", path);
        mark_project_changed(app, 1);
        app->dirty = 0;
        app->saved_cursor = app->history.cursor;
        sync_all_ui(app);
        update_window_title(app);
        set_status(app, "Opened project: %s (%d layers — Ctrl+Z to restore previous)", path, app->proj.layer_count);
    } else {
        set_status(app, "Open error: %s", err);
    }
    g_free(path);
}

static void on_export_holo_png(GtkButton *b, gpointer userdata) {
    (void)b;
    App *app = (App *)userdata;
    char *path = run_file_dialog(app, "Export Holocall Static PNG", GTK_FILE_CHOOSER_ACTION_SAVE,
                                 "emblem_holocall.png", "PNG Image (*.png)", "*.png");
    if (!path) return;
    char err[256];
    if (export_holocall_png(&app->proj, path, err, sizeof(err))) {
        set_status(app, "Exported Holocall PNG (%dpx): %s", app->proj.holo.size, path);
    } else {
        set_status(app, "Export failed: %s", err);
    }
    g_free(path);
}

static void on_export_raw_png(GtkButton *b, gpointer userdata) {
    (void)b;
    App *app = (App *)userdata;
    char *path = run_file_dialog(app, "Export Raw Transparent Logo PNG", GTK_FILE_CHOOSER_ACTION_SAVE,
                                 "emblem_raw.png", "PNG Image (*.png)", "*.png");
    if (!path) return;
    char err[256];
    if (export_raw_logo_png(&app->proj, app->proj.holo.size, path, err, sizeof(err))) {
        set_status(app, "Exported Raw Logo PNG (%dx%d): %s", app->proj.holo.size, app->proj.holo.size, path);
    } else {
        set_status(app, "Export failed: %s", err);
    }
    g_free(path);
}

static void on_export_gif(GtkButton *b, gpointer userdata) {
    (void)b;
    App *app = (App *)userdata;
    char *path = run_file_dialog(app, "Export Animated Holocall GIF", GTK_FILE_CHOOSER_ACTION_SAVE,
                                 "emblem_holocall.gif", "Animated GIF (*.gif)", "*.gif");
    if (!path) return;

    gtk_widget_show(app->progress_bar);
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app->progress_bar), 0.05);
    set_status(app, "Exporting animated GIF (%dpx @ %d fps)...", app->proj.holo.gif_size, app->proj.holo.fps);
    while (gtk_events_pending()) gtk_main_iteration();

    gint64 t0 = g_get_monotonic_time();
    char err[256];
    int ok = export_holocall_gif(&app->proj, path, on_gif_progress, app, err, sizeof(err));
    double ms = (double)(g_get_monotonic_time() - t0) / 1000.0;

    gtk_widget_hide(app->progress_bar);
    if (ok) {
        set_status(app, "Exported GIF in %.0f ms: %s", ms, path);
    } else {
        set_status(app, "GIF export failed: %s", err);
    }
    g_free(path);
}

static void on_export_holo_svg(GtkButton *b, gpointer userdata) {
    (void)b;
    App *app = (App *)userdata;
    char *path = run_file_dialog(app, "Export Animated Holocall SVG", GTK_FILE_CHOOSER_ACTION_SAVE,
                                 "emblem_holocall.svg", "SVG Vector (*.svg)", "*.svg");
    if (!path) return;
    char err[256];
    if (export_holocall_svg(&app->proj, path, err, sizeof(err))) {
        set_status(app, "Exported Holocall SVG (holocall.py compatible): %s", path);
    } else {
        set_status(app, "SVG export failed: %s", err);
    }
    g_free(path);
}

static void on_export_raw_svg(GtkButton *b, gpointer userdata) {
    (void)b;
    App *app = (App *)userdata;
    char *path = run_file_dialog(app, "Export Raw Vector Logo SVG", GTK_FILE_CHOOSER_ACTION_SAVE,
                                 "emblem_raw.svg", "SVG Vector (*.svg)", "*.svg");
    if (!path) return;
    char err[256];
    if (export_raw_logo_svg(&app->proj, path, err, sizeof(err))) {
        set_status(app, "Exported Raw Logo SVG: %s", path);
    } else {
        set_status(app, "Raw SVG export failed: %s", err);
    }
    g_free(path);
}

/* ============================================================================
 * Modular Icon Pack Import / Export & Pack Manager Dialog
 * ========================================================================== */

static char *run_file_dialog_for_parent(GtkWindow *parent, const char *title,
                                        GtkFileChooserAction action,
                                        const char *default_name,
                                        const char *filter_name, const char *pattern) {
    GtkWidget *dlg = gtk_file_chooser_dialog_new(
        title, parent, action,
        "_Cancel", GTK_RESPONSE_CANCEL,
        action == GTK_FILE_CHOOSER_ACTION_SAVE ? "_Save" : "_Open", GTK_RESPONSE_ACCEPT,
        NULL);
    if (action == GTK_FILE_CHOOSER_ACTION_SAVE) {
        gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dlg), TRUE);
        if (default_name) gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dlg), default_name);
    }
    if (pattern) {
        GtkFileFilter *flt = gtk_file_filter_new();
        gtk_file_filter_set_name(flt, filter_name);
        gtk_file_filter_add_pattern(flt, pattern);
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), flt);

        GtkFileFilter *all = gtk_file_filter_new();
        gtk_file_filter_set_name(all, "All Files");
        gtk_file_filter_add_pattern(all, "*");
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), all);
    }

    char *out = NULL;
    if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
        out = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
    }
    gtk_widget_destroy(dlg);
    return out;
}

static void action_import_icon_pack(App *app, GtkWindow *parent_win) {
    GtkWindow *win = parent_win ? parent_win : GTK_WINDOW(app->window);
    char *path = run_file_dialog_for_parent(
        win, "Import Modular Icon Pack", GTK_FILE_CHOOSER_ACTION_OPEN,
        NULL, "Holocall Icon Pack (*.holopack.json)", "*.json");
    if (!path) return;

    char pack_id[128] = "";
    char err[256] = "";
    if (icon_pack_import_file(path, 1, pack_id, sizeof(pack_id), err, sizeof(err))) {
        const IconPack *p = icon_packs_find(pack_id);
        rebuild_symbol_palette(app, pack_id);
        set_status(app, "Imported icon pack '%s' (%d icons) from %s",
                   p ? p->name : pack_id, p ? p->symbol_count : 0, path);
    } else {
        set_status(app, "Pack import failed: %s", err);
        GtkWidget *md = gtk_message_dialog_new(
            win, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE,
            "Failed to import icon pack:\n%s", err);
        gtk_dialog_run(GTK_DIALOG(md));
        gtk_widget_destroy(md);
    }
    g_free(path);
}

static void action_export_icon_pack(App *app, const char *pack_id, GtkWindow *parent_win) {
    const IconPack *pack = icon_packs_find(pack_id);
    if (!pack) {
        set_status(app, "Icon pack not found: %s", pack_id ? pack_id : "(none)");
        return;
    }
    char defname[160];
    snprintf(defname, sizeof(defname), "%s.holopack.json", pack->id);
    GtkWindow *win = parent_win ? parent_win : GTK_WINDOW(app->window);
    char *path = run_file_dialog_for_parent(
        win, "Export Icon Pack", GTK_FILE_CHOOSER_ACTION_SAVE,
        defname, "Holocall Icon Pack (*.holopack.json)", "*.json");
    if (!path) return;

    char err[256] = "";
    if (icon_pack_export_file(pack->id, path, err, sizeof(err))) {
        set_status(app, "Exported icon pack '%s' (%d icons) to %s",
                   pack->name, pack->symbol_count, path);
    } else {
        set_status(app, "Pack export failed: %s", err);
    }
    g_free(path);
}

typedef struct {
    App *app;
    GtkWidget *dialog;
    GtkWidget *listbox;
    GtkWidget *summary_label;
} PackMgrCtx;

static void pack_mgr_refresh(PackMgrCtx *ctx);

static void on_pack_mgr_toggle(GtkToggleButton *tb, gpointer userdata) {
    PackMgrCtx *ctx = (PackMgrCtx *)userdata;
    const char *pid = (const char *)g_object_get_data(G_OBJECT(tb), "pack-id");
    if (!pid) return;
    icon_packs_set_enabled(pid, gtk_toggle_button_get_active(tb) ? 1 : 0);
    rebuild_symbol_palette(ctx->app, NULL);
}

static void on_pack_mgr_export(GtkButton *btn, gpointer userdata) {
    PackMgrCtx *ctx = (PackMgrCtx *)userdata;
    const char *pid = (const char *)g_object_get_data(G_OBJECT(btn), "pack-id");
    if (!pid) return;
    action_export_icon_pack(ctx->app, pid, GTK_WINDOW(ctx->dialog));
}

static void on_pack_mgr_remove(GtkButton *btn, gpointer userdata) {
    PackMgrCtx *ctx = (PackMgrCtx *)userdata;
    const char *pid = (const char *)g_object_get_data(G_OBJECT(btn), "pack-id");
    if (!pid) return;
    char err[256] = "";
    if (icon_packs_remove(pid, 1, err, sizeof(err))) {
        rebuild_symbol_palette(ctx->app, NULL);
        mark_project_changed(ctx->app, 0);
        set_status(ctx->app, "Removed custom icon pack: %s", pid);
        pack_mgr_refresh(ctx);
    } else {
        set_status(ctx->app, "Remove pack failed: %s", err);
    }
}

static void on_pack_mgr_import(GtkButton *btn, gpointer userdata) {
    (void)btn;
    PackMgrCtx *ctx = (PackMgrCtx *)userdata;
    action_import_icon_pack(ctx->app, GTK_WINDOW(ctx->dialog));
    pack_mgr_refresh(ctx);
}

static void on_pack_mgr_reload(GtkButton *btn, gpointer userdata) {
    (void)btn;
    PackMgrCtx *ctx = (PackMgrCtx *)userdata;
    icon_packs_clear();
    int n = icon_packs_load_default(ctx->app->argv0);
    rebuild_symbol_palette(ctx->app, NULL);
    mark_project_changed(ctx->app, 0);
    set_status(ctx->app, "Reloaded %d icon packs (%d symbols)", n, symbols_count());
    pack_mgr_refresh(ctx);
}

static void pack_mgr_refresh(PackMgrCtx *ctx) {
    GList *children = gtk_container_get_children(GTK_CONTAINER(ctx->listbox));
    for (GList *l = children; l; l = l->next) {
        gtk_widget_destroy(GTK_WIDGET(l->data));
    }
    g_list_free(children);

    int npacks = icon_packs_count();
    char user_dir[1024];
    icon_packs_get_user_dir(user_dir, sizeof(user_dir));
    char summary[1280];
    snprintf(summary, sizeof(summary),
             "%d packs loaded (%d total icons)  •  User packs folder: %s",
             npacks, symbols_count(), user_dir);
    gtk_label_set_text(GTK_LABEL(ctx->summary_label), summary);

    for (int i = 0; i < npacks; i++) {
        const IconPack *p = icon_packs_get(i);
        GtkWidget *row_hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_container_set_border_width(GTK_CONTAINER(row_hb), 6);

        GtkWidget *chk = gtk_check_button_new();
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chk), p->enabled ? TRUE : FALSE);
        gtk_widget_set_tooltip_text(chk, "Show or hide this pack in the symbol palette");
        g_object_set_data_full(G_OBJECT(chk), "pack-id", g_strdup(p->id), g_free);
        g_signal_connect(chk, "toggled", G_CALLBACK(on_pack_mgr_toggle), ctx);

        GtkWidget *info_vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        char title_txt[256];
        snprintf(title_txt, sizeof(title_txt), "%s  (%s)  —  %d icons  [%s]",
                 p->name, p->id, p->symbol_count, p->builtin ? "Built-in" : "Custom");
        GtkWidget *lbl_title = gtk_label_new(title_txt);
        gtk_label_set_xalign(GTK_LABEL(lbl_title), 0.0f);
        gtk_style_context_add_class(gtk_widget_get_style_context(lbl_title), "section-hdr");

        char sub_txt[512];
        snprintf(sub_txt, sizeof(sub_txt), "%s%s%s%s%s",
                 (p->description && p->description[0]) ? p->description : "Modular vector icon pack",
                 (p->author && p->author[0]) ? "  •  " : "",
                 (p->author && p->author[0]) ? p->author : "",
                 (p->version && p->version[0]) ? "  •  v" : "",
                 (p->version && p->version[0]) ? p->version : "");
        GtkWidget *lbl_sub = gtk_label_new(sub_txt);
        gtk_label_set_xalign(GTK_LABEL(lbl_sub), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(lbl_sub), PANGO_ELLIPSIZE_END);
        gtk_style_context_add_class(gtk_widget_get_style_context(lbl_sub), "prop-lbl");

        gtk_box_pack_start(GTK_BOX(info_vb), lbl_title, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(info_vb), lbl_sub, FALSE, FALSE, 0);

        GtkWidget *b_exp = gtk_button_new_with_label("Export…");
        g_object_set_data_full(G_OBJECT(b_exp), "pack-id", g_strdup(p->id), g_free);
        g_signal_connect(b_exp, "clicked", G_CALLBACK(on_pack_mgr_export), ctx);

        gtk_box_pack_start(GTK_BOX(row_hb), chk, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row_hb), info_vb, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(row_hb), b_exp, FALSE, FALSE, 0);

        if (!p->builtin) {
            GtkWidget *b_rm = gtk_button_new_with_label("Remove");
            gtk_widget_set_tooltip_text(b_rm, "Unload and delete this custom icon pack");
            g_object_set_data_full(G_OBJECT(b_rm), "pack-id", g_strdup(p->id), g_free);
            g_signal_connect(b_rm, "clicked", G_CALLBACK(on_pack_mgr_remove), ctx);
            gtk_box_pack_start(GTK_BOX(row_hb), b_rm, FALSE, FALSE, 0);
        }

        gtk_container_add(GTK_CONTAINER(ctx->listbox), row_hb);
    }
    gtk_widget_show_all(ctx->listbox);
}

static void open_pack_manager_dialog(App *app) {
    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        "Modular Icon Packs", GTK_WINDOW(app->window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "_Close", GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 680, 460);

    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(content), 10);
    gtk_box_set_spacing(GTK_BOX(content), 8);

    PackMgrCtx ctx;
    ctx.app = app;
    ctx.dialog = dlg;

    GtkWidget *top_hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    ctx.summary_label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(ctx.summary_label), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(ctx.summary_label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_style_context_add_class(gtk_widget_get_style_context(ctx.summary_label), "prop-lbl");

    GtkWidget *b_imp = gtk_button_new_with_label("Import Pack…");
    GtkWidget *b_rel = gtk_button_new_with_label("Reload All");
    g_signal_connect(b_imp, "clicked", G_CALLBACK(on_pack_mgr_import), &ctx);
    g_signal_connect(b_rel, "clicked", G_CALLBACK(on_pack_mgr_reload), &ctx);

    gtk_box_pack_start(GTK_BOX(top_hb), ctx.summary_label, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(top_hb), b_imp, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(top_hb), b_rel, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), top_hb, FALSE, FALSE, 0);

    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    ctx.listbox = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(ctx.listbox), GTK_SELECTION_NONE);
    gtk_container_add(GTK_CONTAINER(scroll), ctx.listbox);
    gtk_box_pack_start(GTK_BOX(content), scroll, TRUE, TRUE, 0);

    pack_mgr_refresh(&ctx);
    gtk_widget_show_all(dlg);
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

/* ============================================================================
 * Keyboard Shortcuts (BO2 Fast Emblem Editing)
 * ========================================================================== */

static gboolean on_window_key_press(GtkWidget *win, GdkEventKey *ev, gpointer userdata) {
    App *app = (App *)userdata;
    GtkWidget *focused = gtk_window_get_focus(GTK_WINDOW(win));
    int typing = focused && (GTK_IS_ENTRY(focused) || GTK_IS_TEXT_VIEW(focused));
    int ctrl = (ev->state & GDK_CONTROL_MASK) != 0;
    int shift = (ev->state & GDK_SHIFT_MASK) != 0;

    if (ctrl) {
        switch (ev->keyval) {
            case GDK_KEY_z: case GDK_KEY_Z:
                if (shift) {
                    action_redo(app);
                } else {
                    action_undo(app);
                }
                return TRUE;
            case GDK_KEY_y: case GDK_KEY_Y:
                action_redo(app);
                return TRUE;
            case GDK_KEY_s: case GDK_KEY_S:
                action_save_project(app, shift);
                return TRUE;
            case GDK_KEY_o: case GDK_KEY_O:
                action_open_project(app);
                return TRUE;
            case GDK_KEY_d: case GDK_KEY_D:
                if (!typing) { duplicate_selected_layer(app); return TRUE; }
                break;
            case GDK_KEY_c: case GDK_KEY_C:
                if (!typing && get_selected_layer(app)) {
                    app->clipboard = *get_selected_layer(app);
                    app->has_clipboard = 1;
                    set_status(app, "Copied layer: %s", app->clipboard.name);
                    return TRUE;
                }
                break;
            case GDK_KEY_v: case GDK_KEY_V:
                if (!typing && app->has_clipboard && app->proj.layer_count < MAX_LAYERS) {
                    Layer paste = app->clipboard;
                    paste.x = fmin(LOGO_CANVAS_SIZE - 16.0, paste.x + 14.0);
                    paste.y = fmin(LOGO_CANVAS_SIZE - 16.0, paste.y + 14.0);
                    paste.locked = 0;
                    app->proj.layers[app->proj.layer_count] = paste;
                    app->proj.selected = app->proj.layer_count++;
                    sync_all_ui(app);
                    mark_project_changed(app, 1);
                    set_status(app, "Pasted layer: %s", paste.name);
                    return TRUE;
                }
                break;
        }
        return FALSE;
    }

    if (typing) return FALSE;
    Layer *sel = get_selected_layer(app);
    if (!sel || sel->locked) return FALSE;

    double step = shift ? 10.0 : 1.0;
    switch (ev->keyval) {
        case GDK_KEY_Left:  sel->x -= step; break;
        case GDK_KEY_Right: sel->x += step; break;
        case GDK_KEY_Up:    sel->y -= step; break;
        case GDK_KEY_Down:  sel->y += step; break;
        case GDK_KEY_q: case GDK_KEY_Q:
            sel->angle -= shift ? 15.0 : 5.0;
            if (sel->angle < -180.0) sel->angle += 360.0;
            break;
        case GDK_KEY_e: case GDK_KEY_E:
            sel->angle += shift ? 15.0 : 5.0;
            if (sel->angle > 180.0) sel->angle -= 360.0;
            break;
        case GDK_KEY_bracketleft: case GDK_KEY_minus:
            sel->sx = fmax(6.0, sel->sx * 0.94);
            sel->sy = fmax(6.0, sel->sy * 0.94);
            break;
        case GDK_KEY_bracketright: case GDK_KEY_plus: case GDK_KEY_equal:
            sel->sx = fmin(400.0, sel->sx * 1.06);
            sel->sy = fmin(400.0, sel->sy * 1.06);
            break;
        case GDK_KEY_f: case GDK_KEY_F:
            sel->flip_h = !sel->flip_h;
            break;
        case GDK_KEY_v: case GDK_KEY_V:
            sel->flip_v = !sel->flip_v;
            break;
        case GDK_KEY_o: case GDK_KEY_O:
            sel->style = (LayerStyle)(((int)sel->style + 1) % 3);
            break;
        case GDK_KEY_Page_Up:
            move_selected_layer(app, +1);
            return TRUE;
        case GDK_KEY_Page_Down:
            move_selected_layer(app, -1);
            return TRUE;
        case GDK_KEY_Delete: case GDK_KEY_BackSpace:
            delete_selected_layer(app);
            return TRUE;
        default:
            return FALSE;
    }

    sync_layer_inspector(app);
    mark_project_changed(app, 1);
    return TRUE;
}

/* ============================================================================
 * Toolbar & Inspector Button Callbacks
 * ========================================================================== */

static void on_btn_new(GtkButton *b, gpointer u) {
    (void)b; App *app = (App *)u;
    if (!confirm_discard_or_save(app, "starting a new project", 1)) return;
    snapshot_current_before_replace(app);
    logo_project_init_empty(&app->proj);
    app->current_path[0] = '\0';
    mark_project_changed(app, 1);
    app->dirty = 0;
    app->saved_cursor = app->history.cursor;
    sync_all_ui(app);
    update_window_title(app);
    set_status(app, "New empty project (press Ctrl+Z to restore previous)");
}

static void on_btn_starter(GtkButton *b, gpointer u) {
    (void)b; App *app = (App *)u;
    if (!confirm_discard_or_save(app, "loading the starter emblem", 1)) return;
    snapshot_current_before_replace(app);
    logo_project_init_starter(&app->proj);
    app->current_path[0] = '\0';
    mark_project_changed(app, 1);
    app->dirty = 0;
    app->saved_cursor = app->history.cursor;
    sync_all_ui(app);
    update_window_title(app);
    set_status(app, "Loaded Cyber Horizon starter emblem (press Ctrl+Z to restore previous)");
}

static void on_btn_open(GtkButton *b, gpointer u)    { (void)b; action_open_project((App *)u); }
static void on_btn_save(GtkButton *b, gpointer u)    { (void)b; action_save_project((App *)u, 0); }
static void on_btn_save_as(GtkButton *b, gpointer u) { (void)b; action_save_project((App *)u, 1); }

static void on_btn_undo(GtkButton *b, gpointer u) {
    (void)b; action_undo((App *)u);
}

static void on_btn_redo(GtkButton *b, gpointer u) {
    (void)b; action_redo((App *)u);
}

static gboolean on_window_delete_event(GtkWidget *w, GdkEvent *ev, gpointer u) {
    (void)w; (void)ev;
    return confirm_discard_or_save((App *)u, "closing Holocall Studio", 0) ? FALSE : TRUE;
}

static void on_btn_add_text(GtkButton *b, gpointer u) {
    (void)b; add_symbol_layer((App *)u, "text", "Text Label");
}

static void on_toggle_grid(GtkToggleButton *tb, gpointer u) {
    App *app = (App *)u;
    app->show_grid = gtk_toggle_button_get_active(tb);
    gtk_widget_queue_draw(app->canvas_area);
}

static void on_toggle_snap(GtkToggleButton *tb, gpointer u) {
    App *app = (App *)u;
    app->snap_grid = gtk_toggle_button_get_active(tb);
}

static void on_toggle_pfp(GtkToggleButton *tb, gpointer u) {
    App *app = (App *)u;
    app->show_pfp_guide = gtk_toggle_button_get_active(tb);
    gtk_widget_queue_draw(app->canvas_area);
}

static void on_toggle_play(GtkToggleButton *tb, gpointer u) {
    App *app = (App *)u;
    app->preview_playing = gtk_toggle_button_get_active(tb);
}

static void on_toggle_fixed_scale(GtkToggleButton *tb, gpointer u) {
    App *app = (App *)u;
    app->fixed_scale = gtk_toggle_button_get_active(tb);
}

static void on_layer_up(GtkButton *b, gpointer u)   { (void)b; move_selected_layer((App *)u, +1); }
static void on_layer_down(GtkButton *b, gpointer u) { (void)b; move_selected_layer((App *)u, -1); }
static void on_layer_dup(GtkButton *b, gpointer u)  { (void)b; duplicate_selected_layer((App *)u); }
static void on_layer_del(GtkButton *b, gpointer u)  { (void)b; delete_selected_layer((App *)u); }

static void on_layer_flip_h(GtkButton *b, gpointer u) {
    (void)b; App *app = (App *)u;
    Layer *l = get_selected_layer(app);
    if (!l || l->locked) return;
    l->flip_h = !l->flip_h;
    mark_project_changed(app, 1);
    refresh_layer_list(app);
}

static void on_layer_flip_v(GtkButton *b, gpointer u) {
    (void)b; App *app = (App *)u;
    Layer *l = get_selected_layer(app);
    if (!l || l->locked) return;
    l->flip_v = !l->flip_v;
    mark_project_changed(app, 1);
    refresh_layer_list(app);
}

static void on_layer_center(GtkButton *b, gpointer u) {
    (void)b; App *app = (App *)u;
    Layer *l = get_selected_layer(app);
    if (!l || l->locked) return;
    l->x = LOGO_CANVAS_SIZE * 0.5;
    l->y = LOGO_CANVAS_SIZE * 0.5;
    sync_layer_inspector(app);
    mark_project_changed(app, 1);
}

static void on_rot_quick(GtkButton *b, gpointer u) {
    App *app = (App *)u;
    Layer *l = get_selected_layer(app);
    if (!l || l->locked) return;
    int delta = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "rot"));
    if (delta == 999) l->angle = 0.0;
    else {
        l->angle += (double)delta;
        while (l->angle > 180.0) l->angle -= 360.0;
        while (l->angle < -180.0) l->angle += 360.0;
    }
    sync_layer_inspector(app);
    mark_project_changed(app, 1);
}

static void on_rand_seed(GtkButton *b, gpointer u) {
    (void)b; App *app = (App *)u;
    app->proj.holo.seed = (rand() % 99999) + 1;
    sync_holo_inspector(app);
    mark_project_changed(app, 0);
}

static void on_load_preset_file(GtkButton *b, gpointer u) {
    (void)b; App *app = (App *)u;
    char *path = run_file_dialog(app, "Load Holocall Preset JSON", GTK_FILE_CHOOSER_ACTION_OPEN,
                                 NULL, "Preset JSON (*.json)", "*.json");
    if (!path) return;
    char err[256];
    if (holo_preset_load_json(&app->proj.holo, path, err, sizeof(err))) {
        sync_holo_inspector(app);
        mark_project_changed(app, 1);
        set_status(app, "Loaded preset: %s", path);
    } else {
        set_status(app, "%s", err);
    }
    g_free(path);
}

static void on_save_preset_file(GtkButton *b, gpointer u) {
    (void)b; App *app = (App *)u;
    char *path = run_file_dialog(app, "Save Holocall Preset JSON", GTK_FILE_CHOOSER_ACTION_SAVE,
                                 "custom_preset.json", "Preset JSON (*.json)", "*.json");
    if (!path) return;
    char err[256];
    if (holo_preset_save_json(&app->proj.holo, path, err, sizeof(err))) {
        set_status(app, "Saved preset: %s", path);
    } else {
        set_status(app, "%s", err);
    }
    g_free(path);
}

static void on_view_mode_changed(GtkComboBox *cb, gpointer u) {
    App *app = (App *)u;
    int m = gtk_combo_box_get_active(cb);
    gtk_widget_set_visible(app->canvas_frame,  m == 0 || m == 1);
    gtk_widget_set_visible(app->preview_frame, m == 0 || m == 2);
}

/* ============================================================================
 * UI Construction Helpers
 * ========================================================================== */

static GtkWidget *make_row(const char *label, GtkWidget *ctrl) {
    GtkWidget *hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *lbl = gtk_label_new(label);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
    gtk_widget_set_size_request(lbl, 76, -1);
    gtk_style_context_add_class(gtk_widget_get_style_context(lbl), "prop-lbl");
    gtk_box_pack_start(GTK_BOX(hb), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), ctrl, TRUE, TRUE, 0);
    return hb;
}

static GtkWidget *make_scale(double min, double max, double step, int digits) {
    GtkWidget *s = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, min, max, step);
    gtk_scale_set_digits(GTK_SCALE(s), digits);
    gtk_scale_set_value_pos(GTK_SCALE(s), GTK_POS_RIGHT);
    return s;
}

static void populate_presets(App *app) {
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app->cb_preset), "-- Select Preset --");
    app->preset_count = 0;

    const char *dirs[] = { "presets", "../presets", NULL };
    for (int d = 0; dirs[d] && app->preset_count == 0; d++) {
        GDir *dir = g_dir_open(dirs[d], 0, NULL);
        if (!dir) continue;
        const char *fname;
        while ((fname = g_dir_read_name(dir)) != NULL && app->preset_count < 32) {
            size_t len = strlen(fname);
            if (len > 5 && strcmp(fname + len - 5, ".json") == 0) {
                char *full = g_build_filename(dirs[d], fname, NULL);
                snprintf(app->preset_paths[app->preset_count], 512, "%s", full);
                g_free(full);
                char nice[128];
                snprintf(nice, sizeof(nice), "%.*s", (int)(len - 5), fname);
                gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app->cb_preset), nice);
                app->preset_count++;
            }
        }
        g_dir_close(dir);
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(app->cb_preset), 0);
}

static GtkWidget *build_layer_inspector(App *app) {
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);
    app->insp_box = box;

    app->e_layer_name = gtk_entry_new();
    g_signal_connect(app->e_layer_name, "changed", G_CALLBACK(on_layer_prop_changed), app);
    gtk_box_pack_start(GTK_BOX(box), make_row("Name", app->e_layer_name), FALSE, FALSE, 0);

    app->e_layer_text = gtk_entry_new();
    g_signal_connect(app->e_layer_text, "changed", G_CALLBACK(on_layer_prop_changed), app);
    app->row_layer_text = make_row("Text", app->e_layer_text);
    gtk_box_pack_start(GTK_BOX(box), app->row_layer_text, FALSE, FALSE, 0);

    /* Position X / Y */
    GtkWidget *xy_hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    app->sp_x = gtk_spin_button_new_with_range(-128, 640, 1);
    app->sp_y = gtk_spin_button_new_with_range(-128, 640, 1);
    GtkWidget *btn_ctr = gtk_button_new_with_label("Ctr");
    gtk_widget_set_tooltip_text(btn_ctr, "Center layer (256, 256)");
    g_signal_connect(app->sp_x, "value-changed", G_CALLBACK(on_layer_prop_changed), app);
    g_signal_connect(app->sp_y, "value-changed", G_CALLBACK(on_layer_prop_changed), app);
    g_signal_connect(btn_ctr, "clicked", G_CALLBACK(on_layer_center), app);
    gtk_box_pack_start(GTK_BOX(xy_hb), app->sp_x, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(xy_hb), app->sp_y, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(xy_hb), btn_ctr, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), make_row("Pos X/Y", xy_hb), FALSE, FALSE, 0);

    /* Scale W / H + BO2 Fixed Scale toggle */
    GtkWidget *wh_hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    app->sp_sx = gtk_spin_button_new_with_range(6, 400, 2);
    app->sp_sy = gtk_spin_button_new_with_range(6, 400, 2);
    g_signal_connect(app->sp_sx, "value-changed", G_CALLBACK(on_layer_prop_changed), app);
    g_signal_connect(app->sp_sy, "value-changed", G_CALLBACK(on_layer_prop_changed), app);
    gtk_box_pack_start(GTK_BOX(wh_hb), app->sp_sx, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(wh_hb), app->sp_sy, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), make_row("Scale W/H", wh_hb), FALSE, FALSE, 0);

    app->chk_fixed_scale = gtk_check_button_new_with_label("Fixed Scale (BO2 Lock Aspect)");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app->chk_fixed_scale), app->fixed_scale);
    g_signal_connect(app->chk_fixed_scale, "toggled", G_CALLBACK(on_toggle_fixed_scale), app);
    gtk_box_pack_start(GTK_BOX(box), app->chk_fixed_scale, FALSE, FALSE, 0);

    /* Rotation */
    app->sc_angle = make_scale(-180, 180, 1, 0);
    g_signal_connect(app->sc_angle, "value-changed", G_CALLBACK(on_layer_prop_changed), app);
    gtk_box_pack_start(GTK_BOX(box), make_row("Rotate °", app->sc_angle), FALSE, FALSE, 0);

    GtkWidget *rot_hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    struct { const char *lbl; int d; } rbtns[] = { {"-45°", -45}, {"0°", 999}, {"+45°", 45}, {"+90°", 90} };
    for (int i = 0; i < 4; i++) {
        GtkWidget *rb = gtk_button_new_with_label(rbtns[i].lbl);
        g_object_set_data(G_OBJECT(rb), "rot", GINT_TO_POINTER(rbtns[i].d));
        g_signal_connect(rb, "clicked", G_CALLBACK(on_rot_quick), app);
        gtk_box_pack_start(GTK_BOX(rot_hb), rb, TRUE, TRUE, 0);
    }
    gtk_box_pack_start(GTK_BOX(box), rot_hb, FALSE, FALSE, 0);

    /* Flip H / Flip V */
    GtkWidget *fl_hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *bfh = gtk_button_new_with_label("Flip H (F)");
    GtkWidget *bfv = gtk_button_new_with_label("Flip V (V)");
    g_signal_connect(bfh, "clicked", G_CALLBACK(on_layer_flip_h), app);
    g_signal_connect(bfv, "clicked", G_CALLBACK(on_layer_flip_v), app);
    gtk_box_pack_start(GTK_BOX(fl_hb), bfh, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(fl_hb), bfv, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), fl_hb, FALSE, FALSE, 0);

    /* Style (BO2 Fill / Outline / Both) */
    app->cb_style = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app->cb_style), "Solid Fill");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app->cb_style), "Outline Only");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app->cb_style), "Fill + Outline");
    g_signal_connect(app->cb_style, "changed", G_CALLBACK(on_layer_prop_changed), app);
    gtk_box_pack_start(GTK_BOX(box), make_row("Style (O)", app->cb_style), FALSE, FALSE, 0);

    app->sc_stroke = make_scale(1.0, 32.0, 0.5, 1);
    g_signal_connect(app->sc_stroke, "value-changed", G_CALLBACK(on_layer_prop_changed), app);
    gtk_box_pack_start(GTK_BOX(box), make_row("Stroke", app->sc_stroke), FALSE, FALSE, 0);

    app->sc_opacity = make_scale(0.0, 100.0, 1.0, 0);
    g_signal_connect(app->sc_opacity, "value-changed", G_CALLBACK(on_layer_prop_changed), app);
    gtk_box_pack_start(GTK_BOX(box), make_row("Opacity %", app->sc_opacity), FALSE, FALSE, 0);

    /* Colors */
    GtkWidget *col_hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    app->btn_color = gtk_color_button_new();
    app->btn_stroke_color = gtk_color_button_new();
    gtk_widget_set_tooltip_text(app->btn_color, "Primary / Fill color");
    gtk_widget_set_tooltip_text(app->btn_stroke_color, "Outline color (Fill + Outline mode)");
    g_signal_connect(app->btn_color, "color-set", G_CALLBACK(on_layer_prop_changed), app);
    g_signal_connect(app->btn_stroke_color, "color-set", G_CALLBACK(on_layer_prop_changed), app);
    gtk_box_pack_start(GTK_BOX(col_hb), app->btn_color, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(col_hb), app->btn_stroke_color, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), make_row("Fill / Rim", col_hb), FALSE, FALSE, 0);

    /* Quick Luminance & Vaporwave/Cyberpunk Swatches */
    GtkWidget *sw_lbl = gtk_label_new("Quick Luminance & Neon Swatches:");
    gtk_label_set_xalign(GTK_LABEL(sw_lbl), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(sw_lbl), "prop-lbl");
    gtk_box_pack_start(GTK_BOX(box), sw_lbl, FALSE, FALSE, 0);

    static const struct { const char *hex; const char *tip; } SWATCHES[] = {
        {"#ffffff", "Max Glow White"},
        {"#cccccc", "Bright Light Gray"},
        {"#888888", "Mid Translucent Gray"},
        {"#444444", "Dim Shadow Gray"},
        {"#000000", "Black Cutout"},
        {"#5ef6ff", "Holo Cyan"},
        {"#ff4fd8", "Vapor Pink"},
        {"#ffd75e", "Amber Gold"},
        {"#3dff9a", "Netrunner Green"},
        {"#ff4a68", "Arasaka Crimson"}
    };
    GtkWidget *sw_grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(sw_grid), 3);
    gtk_grid_set_row_spacing(GTK_GRID(sw_grid), 3);
    gtk_grid_set_column_homogeneous(GTK_GRID(sw_grid), TRUE);
    for (int i = 0; i < 10; i++) {
        GtkWidget *sb = gtk_button_new_with_label(" ");
        gtk_widget_set_tooltip_text(sb, SWATCHES[i].tip);
        GtkCssProvider *prov = gtk_css_provider_new();
        char css[128];
        snprintf(css, sizeof(css), "button { background-image: none; background-color: %s; min-height: 20px; padding: 0; border: 1px solid #2b4456; }", SWATCHES[i].hex);
        gtk_css_provider_load_from_data(prov, css, -1, NULL);
        gtk_style_context_add_provider(gtk_widget_get_style_context(sb),
                                       GTK_STYLE_PROVIDER(prov), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_object_unref(prov);
        g_object_set_data(G_OBJECT(sb), "hex", (gpointer)SWATCHES[i].hex);
        g_signal_connect(sb, "clicked", G_CALLBACK(on_swatch_clicked), app);
        gtk_grid_attach(GTK_GRID(sw_grid), sb, i % 5, i / 5, 1, 1);
    }
    gtk_box_pack_start(GTK_BOX(box), sw_grid, FALSE, FALSE, 0);

    /* Visible & Locked */
    GtkWidget *vl_hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    app->chk_visible = gtk_check_button_new_with_label("Visible");
    app->chk_locked  = gtk_check_button_new_with_label("Locked");
    g_signal_connect(app->chk_visible, "toggled", G_CALLBACK(on_layer_prop_changed), app);
    g_signal_connect(app->chk_locked,  "toggled", G_CALLBACK(on_layer_prop_changed), app);
    gtk_box_pack_start(GTK_BOX(vl_hb), app->chk_visible, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vl_hb), app->chk_locked,  TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), vl_hb, FALSE, FALSE, 0);

    /* Hints */
    GtkWidget *hint = gtk_label_new(
        "BO2 Shortcuts:\n"
        "Arrows: nudge (Shift=10px)\n"
        "Q/E: rotate  |  [ / ]: scale\n"
        "F / V: flip  |  O: fill/outline\n"
        "Ctrl+D: dup  |  Wheel: scale");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(hint), "hint-lbl");
    gtk_box_pack_start(GTK_BOX(box), hint, FALSE, FALSE, 6);

    gtk_container_add(GTK_CONTAINER(scroll), box);
    return scroll;
}

static GtkWidget *build_holo_inspector(App *app) {
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);

    /* Presets */
    app->cb_preset = gtk_combo_box_text_new();
    populate_presets(app);
    g_signal_connect(app->cb_preset, "changed", G_CALLBACK(on_preset_combo_changed), app);
    gtk_box_pack_start(GTK_BOX(box), make_row("Preset", app->cb_preset), FALSE, FALSE, 0);

    GtkWidget *pr_hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *blp = gtk_button_new_with_label("Load Preset…");
    GtkWidget *bsp = gtk_button_new_with_label("Save Preset…");
    g_signal_connect(blp, "clicked", G_CALLBACK(on_load_preset_file), app);
    g_signal_connect(bsp, "clicked", G_CALLBACK(on_save_preset_file), app);
    gtk_box_pack_start(GTK_BOX(pr_hb), blp, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(pr_hb), bsp, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), pr_hb, FALSE, FALSE, 0);

    app->cb_layout = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app->cb_layout), "call (600x720)");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app->cb_layout), "pfp (600x600)");
    g_signal_connect(app->cb_layout, "changed", G_CALLBACK(on_holo_prop_changed), app);
    gtk_box_pack_start(GTK_BOX(box), make_row("Layout", app->cb_layout), FALSE, FALSE, 0);

    app->cb_fit = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app->cb_fit), "cover");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app->cb_fit), "contain");
    g_signal_connect(app->cb_fit, "changed", G_CALLBACK(on_holo_prop_changed), app);
    gtk_box_pack_start(GTK_BOX(box), make_row("Fit", app->cb_fit), FALSE, FALSE, 0);

    app->e_holo_name = gtk_entry_new();
    app->e_holo_header = gtk_entry_new();
    app->e_holo_footer = gtk_entry_new();
    g_signal_connect(app->e_holo_name, "changed", G_CALLBACK(on_holo_prop_changed), app);
    g_signal_connect(app->e_holo_header, "changed", G_CALLBACK(on_holo_prop_changed), app);
    g_signal_connect(app->e_holo_footer, "changed", G_CALLBACK(on_holo_prop_changed), app);
    gtk_box_pack_start(GTK_BOX(box), make_row("Name", app->e_holo_name), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), make_row("Header", app->e_holo_header), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), make_row("Footer", app->e_holo_footer), FALSE, FALSE, 0);

    app->sc_signal = make_scale(0, 100, 1, 0);
    g_signal_connect(app->sc_signal, "value-changed", G_CALLBACK(on_holo_prop_changed), app);
    gtk_box_pack_start(GTK_BOX(box), make_row("Signal %", app->sc_signal), FALSE, FALSE, 0);

    GtkWidget *hc_hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    app->btn_holo_color = gtk_color_button_new();
    app->btn_holo_accent = gtk_color_button_new();
    g_signal_connect(app->btn_holo_color, "color-set", G_CALLBACK(on_holo_prop_changed), app);
    g_signal_connect(app->btn_holo_accent, "color-set", G_CALLBACK(on_holo_prop_changed), app);
    gtk_box_pack_start(GTK_BOX(hc_hb), app->btn_holo_color, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(hc_hb), app->btn_holo_accent, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), make_row("Holo/Acc", hc_hb), FALSE, FALSE, 0);

    app->sc_contrast = make_scale(0.5, 2.5, 0.05, 2);
    app->sc_glow     = make_scale(0.0, 12.0, 0.5, 1);
    app->sc_chroma   = make_scale(0.0, 20.0, 0.5, 1);
    app->sc_glitch   = make_scale(0, 80, 1, 0);
    app->sc_bands    = make_scale(0, 10, 1, 0);
    app->sc_noise    = make_scale(0.0, 1.0, 0.01, 2);
    g_signal_connect(app->sc_contrast, "value-changed", G_CALLBACK(on_holo_prop_changed), app);
    g_signal_connect(app->sc_glow,     "value-changed", G_CALLBACK(on_holo_prop_changed), app);
    g_signal_connect(app->sc_chroma,   "value-changed", G_CALLBACK(on_holo_prop_changed), app);
    g_signal_connect(app->sc_glitch,   "value-changed", G_CALLBACK(on_holo_prop_changed), app);
    g_signal_connect(app->sc_bands,    "value-changed", G_CALLBACK(on_holo_prop_changed), app);
    g_signal_connect(app->sc_noise,    "value-changed", G_CALLBACK(on_holo_prop_changed), app);

    gtk_box_pack_start(GTK_BOX(box), make_row("Contrast", app->sc_contrast), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), make_row("Glow", app->sc_glow), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), make_row("Chroma", app->sc_chroma), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), make_row("Glitch", app->sc_glitch), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), make_row("Bands", app->sc_bands), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), make_row("Noise", app->sc_noise), FALSE, FALSE, 0);

    GtkWidget *seed_hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    app->sp_seed = gtk_spin_button_new_with_range(0, 999999, 1);
    GtkWidget *b_rand = gtk_button_new_with_label("Rand");
    g_signal_connect(app->sp_seed, "value-changed", G_CALLBACK(on_holo_prop_changed), app);
    g_signal_connect(b_rand, "clicked", G_CALLBACK(on_rand_seed), app);
    gtk_box_pack_start(GTK_BOX(seed_hb), app->sp_seed, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(seed_hb), b_rand, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), make_row("Seed", seed_hb), FALSE, FALSE, 0);

    app->sp_png_size = gtk_spin_button_new_with_range(128, 4096, 64);
    app->sp_gif_size = gtk_spin_button_new_with_range(128, 1024, 16);
    app->sp_gif_fps  = gtk_spin_button_new_with_range(4, 30, 1);
    g_signal_connect(app->sp_png_size, "value-changed", G_CALLBACK(on_holo_prop_changed), app);
    g_signal_connect(app->sp_gif_size, "value-changed", G_CALLBACK(on_holo_prop_changed), app);
    g_signal_connect(app->sp_gif_fps,  "value-changed", G_CALLBACK(on_holo_prop_changed), app);

    gtk_box_pack_start(GTK_BOX(box), make_row("PNG px", app->sp_png_size), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), make_row("GIF px", app->sp_gif_size), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), make_row("GIF FPS", app->sp_gif_fps), FALSE, FALSE, 0);

    gtk_container_add(GTK_CONTAINER(scroll), box);
    return scroll;
}

static void apply_cyberpunk_css(void) {
    static const char *CSS =
        "window, .background { background-color: #05080c; color: #d7eef5; font-size: 12px; }"
        "headerbar, .toolbar-box { background-color: #0a121b; border-bottom: 1px solid #1a2d3d; padding: 4px 6px; }"
        "notebook > header { background-color: #081018; border-color: #1a2d3d; }"
        "notebook > header tab { color: #7ea1b0; padding: 5px 10px; }"
        "notebook > header tab:checked { color: #5ef6ff; border-bottom: 2px solid #5ef6ff; }"
        "button { background-image: none; background-color: #0f1924; color: #d7eef5; "
        "         border: 1px solid #1d3345; border-radius: 3px; padding: 3px 7px; }"
        "button:hover { border-color: #5ef6ff; color: #5ef6ff; background-color: #132535; }"
        "button.primary-exp { background-color: #3a141c; border-color: #ff5c5c; color: #ffffff; font-weight: bold; }"
        "button.primary-exp:hover { background-color: #5a1c28; border-color: #ff7c7c; }"
        "button.sym-btn { padding: 3px; background-color: #0b141e; }"
        ".sym-lbl { font-size: 9px; color: #8fb4c4; }"
        ".prop-lbl { color: #87abbb; font-size: 11px; }"
        ".hint-lbl { color: #678796; font-size: 10px; font-family: monospace; }"
        ".section-hdr { color: #ff5c5c; font-weight: bold; font-size: 11px; letter-spacing: 1px; }"
        "entry, spinbutton { background-color: #071018; color: #e2f5fb; border: 1px solid #1e3548; }"
        "list, row { background-color: #081018; color: #d7eef5; }"
        "row:selected { background-color: #143247; color: #5ef6ff; }"
        ".status-bar { background-color: #081018; border-top: 1px solid #1a2d3d; padding: 3px 8px; }";

    GtkCssProvider *prov = gtk_css_provider_new();
    gtk_css_provider_load_from_data(prov, CSS, -1, NULL);
    gtk_style_context_add_provider_for_screen(
        gdk_screen_get_default(), GTK_STYLE_PROVIDER(prov),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(prov);
}

static void build_gui(App *app) {
    apply_cyberpunk_css();

    app->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_default_size(GTK_WINDOW(app->window), 1380, 820);
    g_signal_connect(app->window, "delete-event", G_CALLBACK(on_window_delete_event), app);
    g_signal_connect(app->window, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    g_signal_connect(app->window, "key-press-event", G_CALLBACK(on_window_key_press), app);

    GtkWidget *root_vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(app->window), root_vb);

    /* ---------- Top Toolbar ---------- */
    GtkWidget *tb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_style_context_add_class(gtk_widget_get_style_context(tb), "toolbar-box");

    GtkWidget *b_new     = gtk_button_new_with_label("New");
    GtkWidget *b_starter = gtk_button_new_with_label("Starter");
    GtkWidget *b_open    = gtk_button_new_with_label("Open…");
    GtkWidget *b_save    = gtk_button_new_with_label("Save");
    GtkWidget *b_save_as = gtk_button_new_with_label("Save As…");
    app->btn_undo        = gtk_button_new_with_label("Undo");
    app->btn_redo        = gtk_button_new_with_label("Redo");
    GtkWidget *b_text    = gtk_button_new_with_label("+ Text");

    g_signal_connect(b_new,     "clicked", G_CALLBACK(on_btn_new), app);
    g_signal_connect(b_starter, "clicked", G_CALLBACK(on_btn_starter), app);
    g_signal_connect(b_open,    "clicked", G_CALLBACK(on_btn_open), app);
    g_signal_connect(b_save,    "clicked", G_CALLBACK(on_btn_save), app);
    g_signal_connect(b_save_as, "clicked", G_CALLBACK(on_btn_save_as), app);
    g_signal_connect(app->btn_undo, "clicked", G_CALLBACK(on_btn_undo), app);
    g_signal_connect(app->btn_redo, "clicked", G_CALLBACK(on_btn_redo), app);
    g_signal_connect(b_text,    "clicked", G_CALLBACK(on_btn_add_text), app);

    gtk_box_pack_start(GTK_BOX(tb), b_new, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), b_starter, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), b_open, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), b_save, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), b_save_as, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 3);
    gtk_box_pack_start(GTK_BOX(tb), app->btn_undo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), app->btn_redo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), b_text, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 3);

    GtkWidget *tg_grid = gtk_toggle_button_new_with_label("Grid");
    GtkWidget *tg_snap = gtk_toggle_button_new_with_label("Snap");
    GtkWidget *tg_pfp  = gtk_toggle_button_new_with_label("PFP Ring");
    GtkWidget *tg_play = gtk_toggle_button_new_with_label("Play FX");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(tg_grid), app->show_grid);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(tg_snap), app->snap_grid);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(tg_pfp),  app->show_pfp_guide);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(tg_play), app->preview_playing);
    g_signal_connect(tg_grid, "toggled", G_CALLBACK(on_toggle_grid), app);
    g_signal_connect(tg_snap, "toggled", G_CALLBACK(on_toggle_snap), app);
    g_signal_connect(tg_pfp,  "toggled", G_CALLBACK(on_toggle_pfp), app);
    g_signal_connect(tg_play, "toggled", G_CALLBACK(on_toggle_play), app);

    GtkWidget *cb_view = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_view), "Split View");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_view), "Editor Only");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cb_view), "Preview Only");
    gtk_combo_box_set_active(GTK_COMBO_BOX(cb_view), 0);
    g_signal_connect(cb_view, "changed", G_CALLBACK(on_view_mode_changed), app);

    gtk_box_pack_start(GTK_BOX(tb), tg_grid, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), tg_snap, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), tg_pfp,  FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), tg_play, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tb), cb_view, FALSE, FALSE, 0);

    /* Right-aligned Export Buttons */
    GtkWidget *b_exp_gif  = gtk_button_new_with_label("Export GIF");
    GtkWidget *b_exp_png  = gtk_button_new_with_label("Export PNG");
    GtkWidget *b_exp_rpng = gtk_button_new_with_label("Raw PNG");
    GtkWidget *b_exp_svg  = gtk_button_new_with_label("Holo SVG");
    GtkWidget *b_exp_rsvg = gtk_button_new_with_label("Raw SVG");
    gtk_style_context_add_class(gtk_widget_get_style_context(b_exp_gif), "primary-exp");
    g_signal_connect(b_exp_gif,  "clicked", G_CALLBACK(on_export_gif), app);
    g_signal_connect(b_exp_png,  "clicked", G_CALLBACK(on_export_holo_png), app);
    g_signal_connect(b_exp_rpng, "clicked", G_CALLBACK(on_export_raw_png), app);
    g_signal_connect(b_exp_svg,  "clicked", G_CALLBACK(on_export_holo_svg), app);
    g_signal_connect(b_exp_rsvg, "clicked", G_CALLBACK(on_export_raw_svg), app);

    gtk_box_pack_end(GTK_BOX(tb), b_exp_gif,  FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(tb), b_exp_png,  FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(tb), b_exp_rpng, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(tb), b_exp_svg,  FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(tb), b_exp_rsvg, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(root_vb), tb, FALSE, FALSE, 0);

    /* ---------- Main 3-Column Body ---------- */
    GtkWidget *main_hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_pack_start(GTK_BOX(root_vb), main_hb, TRUE, TRUE, 0);

    /* LEFT COLUMN: Symbol Library (top) + Layer Stack (bottom) */
    GtkWidget *left_pane = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    gtk_widget_set_size_request(left_pane, 315, -1);
    gtk_paned_set_position(GTK_PANED(left_pane), 410);

    GtkWidget *sym_palette = build_symbol_palette(app);
    gtk_paned_pack1(GTK_PANED(left_pane), sym_palette, TRUE, FALSE);

    /* Layer Stack Panel */
    GtkWidget *layer_vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(layer_vb), 6);

    GtkWidget *lh = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    app->layer_count_label = gtk_label_new("LAYERS");
    gtk_label_set_xalign(GTK_LABEL(app->layer_count_label), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(app->layer_count_label), "section-hdr");
    GtkWidget *b_up  = gtk_button_new_with_label("▲");
    GtkWidget *b_dn  = gtk_button_new_with_label("▼");
    GtkWidget *b_dup = gtk_button_new_with_label("Dup");
    GtkWidget *b_del = gtk_button_new_with_label("Del");
    gtk_widget_set_tooltip_text(b_up, "Move Layer Up (PageUp)");
    gtk_widget_set_tooltip_text(b_dn, "Move Layer Down (PageDown)");
    gtk_widget_set_tooltip_text(b_dup, "Duplicate Layer (Ctrl+D)");
    gtk_widget_set_tooltip_text(b_del, "Delete Layer (Delete)");
    g_signal_connect(b_up,  "clicked", G_CALLBACK(on_layer_up), app);
    g_signal_connect(b_dn,  "clicked", G_CALLBACK(on_layer_down), app);
    g_signal_connect(b_dup, "clicked", G_CALLBACK(on_layer_dup), app);
    g_signal_connect(b_del, "clicked", G_CALLBACK(on_layer_del), app);

    gtk_box_pack_start(GTK_BOX(lh), app->layer_count_label, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(lh), b_up,  FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(lh), b_dn,  FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(lh), b_dup, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(lh), b_del, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(layer_vb), lh, FALSE, FALSE, 0);

    GtkWidget *lscroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(lscroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    app->layer_listbox = gtk_list_box_new();
    g_signal_connect(app->layer_listbox, "row-selected", G_CALLBACK(on_layer_row_selected), app);
    gtk_container_add(GTK_CONTAINER(lscroll), app->layer_listbox);
    gtk_box_pack_start(GTK_BOX(layer_vb), lscroll, TRUE, TRUE, 0);

    gtk_paned_pack2(GTK_PANED(left_pane), layer_vb, TRUE, FALSE);
    gtk_box_pack_start(GTK_BOX(main_hb), left_pane, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(main_hb), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 0);

    /* CENTER: Split Canvas + Live Holocall Preview */
    GtkWidget *center_hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_set_homogeneous(GTK_BOX(center_hb), TRUE);

    app->canvas_frame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *cv_hdr = gtk_label_new("EMBLEM EDITOR CANVAS (512×512)");
    gtk_style_context_add_class(gtk_widget_get_style_context(cv_hdr), "section-hdr");
    gtk_widget_set_margin_top(cv_hdr, 4);
    app->canvas_area = gtk_drawing_area_new();
    gtk_widget_set_can_focus(app->canvas_area, TRUE);
    gtk_widget_add_events(app->canvas_area,
                          GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                          GDK_POINTER_MOTION_MASK | GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK);
    g_signal_connect(app->canvas_area, "draw",                 G_CALLBACK(on_canvas_draw), app);
    g_signal_connect(app->canvas_area, "button-press-event",   G_CALLBACK(on_canvas_button_press), app);
    g_signal_connect(app->canvas_area, "button-release-event", G_CALLBACK(on_canvas_button_release), app);
    g_signal_connect(app->canvas_area, "motion-notify-event",  G_CALLBACK(on_canvas_motion), app);
    g_signal_connect(app->canvas_area, "scroll-event",         G_CALLBACK(on_canvas_scroll), app);
    gtk_box_pack_start(GTK_BOX(app->canvas_frame), cv_hdr, FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(app->canvas_frame), app->canvas_area, TRUE, TRUE, 0);

    app->preview_frame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *pv_hdr = gtk_label_new("LIVE HOLOCALL PREVIEW");
    gtk_style_context_add_class(gtk_widget_get_style_context(pv_hdr), "section-hdr");
    gtk_widget_set_margin_top(pv_hdr, 4);
    app->preview_area = gtk_drawing_area_new();
    g_signal_connect(app->preview_area, "draw", G_CALLBACK(on_preview_draw), app);
    gtk_box_pack_start(GTK_BOX(app->preview_frame), pv_hdr, FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(app->preview_frame), app->preview_area, TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(center_hb), app->canvas_frame,  TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(center_hb), app->preview_frame, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(main_hb), center_hb, TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(main_hb), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 0);

    /* RIGHT COLUMN: Inspector Notebook (Layer / Holocall FX) */
    GtkWidget *right_nb = gtk_notebook_new();
    gtk_widget_set_size_request(right_nb, 305, -1);
    gtk_notebook_append_page(GTK_NOTEBOOK(right_nb), build_layer_inspector(app), gtk_label_new("Layer"));
    gtk_notebook_append_page(GTK_NOTEBOOK(right_nb), build_holo_inspector(app),  gtk_label_new("Holocall FX"));
    gtk_box_pack_start(GTK_BOX(main_hb), right_nb, FALSE, FALSE, 0);

    /* ---------- Bottom Status Bar ---------- */
    GtkWidget *sb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_style_context_add_class(gtk_widget_get_style_context(sb), "status-bar");
    app->status_label = gtk_label_new("Ready — click any symbol on the left to add a layer");
    gtk_label_set_xalign(GTK_LABEL(app->status_label), 0.0f);
    app->progress_bar = gtk_progress_bar_new();
    gtk_widget_set_size_request(app->progress_bar, 180, -1);
    gtk_box_pack_start(GTK_BOX(sb), app->status_label, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(sb), app->progress_bar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root_vb), sb, FALSE, FALSE, 0);

    gtk_widget_show_all(app->window);
    gtk_widget_hide(app->progress_bar);
}

/* ============================================================================
 * Headless Self-Test Mode (--self-test <out_dir>) for Automated Verification
 * ========================================================================== */

static int run_headless_self_test(const char *out_dir) {
    char path[1024], err[256];
    LogoProject p;
    logo_project_init_starter(&p);

    /* Add a Technical + Common + Text layer to verify every category */
    Layer *lt = &p.layers[p.layer_count++];
    layer_init_default(lt, "tech_crosshair", "Crosshair");
    lt->x = 256; lt->y = 218; lt->sx = 155; lt->sy = 155; lt->opacity = 0.55;

    Layer *lc = &p.layers[p.layer_count++];
    layer_init_default(lc, "common_skull", "Emblem Skull");
    lc->x = 256; lc->y = 215; lc->sx = 56; lc->sy = 56; lc->style = STYLE_OUTLINE;

    Layer *ltxt = &p.layers[p.layer_count++];
    layer_init_default(ltxt, "text", "Clan Tag");
    snprintf(ltxt->text, sizeof(ltxt->text), "NC-77");
    ltxt->x = 256; ltxt->y = 420; ltxt->sx = 120; ltxt->sy = 44;

    /* 1. Verify all symbols render without crash on a Cairo contact sheet */
    int nsym = symbols_count();
    int cols = 8;
    int rows = (nsym + cols - 1) / cols;
    cairo_surface_t *sheet = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, cols * 80, rows * 80);
    cairo_t *cr = cairo_create(sheet);
    cairo_set_source_rgb(cr, 0.03, 0.05, 0.08);
    cairo_paint(cr);
    for (int i = 0; i < nsym; i++) {
        const SymbolDef *s = symbols_get(i);
        cairo_save(cr);
        cairo_translate(cr, (i % cols) * 80 + 40, (i / cols) * 80 + 40);
        cairo_scale(cr, 0.32, 0.32);
        symbol_draw_cairo(cr, s, STYLE_FILL, 0.37, 0.96, 1.0, 1.0, 0.36, 0.36, 7.0, 1.0);
        cairo_restore(cr);
    }
    cairo_destroy(cr);
    snprintf(path, sizeof(path), "%s/symbol_sheet.png", out_dir);
    if (cairo_surface_write_to_png(sheet, path) != CAIRO_STATUS_SUCCESS) {
        fprintf(stderr, "FAIL: symbol_sheet.png\n");
        cairo_surface_destroy(sheet);
        return 1;
    }
    cairo_surface_destroy(sheet);

    /* Dedicated high-res 160px sheet of Corps & Gangs for visual QA */
    int cg_idx[64], cg_cnt = 0;
    for (int i = 0; i < nsym && cg_cnt < 64; i++) {
        const SymbolDef *s = symbols_get(i);
        if (s->pack_id && (strcmp(s->pack_id, "corps") == 0 || strcmp(s->pack_id, "gangs") == 0)) {
            cg_idx[cg_cnt++] = i;
        }
    }
    int cg_cols = 6, cg_rows = (cg_cnt + cg_cols - 1) / cg_cols;
    if (cg_rows < 1) cg_rows = 1;
    cairo_surface_t *cg_sheet = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, cg_cols * 160, cg_rows * 160);
    cairo_t *cg_cr = cairo_create(cg_sheet);
    cairo_set_source_rgb(cg_cr, 0.03, 0.05, 0.08);
    cairo_paint(cg_cr);
    for (int k = 0; k < cg_cnt; k++) {
        const SymbolDef *s = symbols_get(cg_idx[k]);
        int cx = (k % cg_cols) * 160 + 80;
        int cy = (k / cg_cols) * 160 + 72;
        cairo_save(cg_cr);
        cairo_translate(cg_cr, cx, cy);
        cairo_scale(cg_cr, 0.56, 0.56);
        if (s->pack_id && strcmp(s->pack_id, "corps") == 0)
            symbol_draw_cairo(cg_cr, s, STYLE_FILL, 0.37, 0.96, 1.0, 1.0, 0.36, 0.36, 7.0, 1.0);
        else
            symbol_draw_cairo(cg_cr, s, STYLE_FILL, 1.0, 0.36, 0.42, 0.37, 0.96, 1.0, 7.0, 1.0);
        cairo_restore(cg_cr);
        cairo_select_font_face(cg_cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cg_cr, 11.0);
        cairo_set_source_rgb(cg_cr, 0.78, 0.88, 0.92);
        cairo_text_extents_t ext;
        cairo_text_extents(cg_cr, s->name, &ext);
        cairo_move_to(cg_cr, cx - ext.width * 0.5, (k / cg_cols) * 160 + 148);
        cairo_show_text(cg_cr, s->name);
    }
    cairo_destroy(cg_cr);
    snprintf(path, sizeof(path), "%s/corps_gangs_sheet.png", out_dir);
    cairo_surface_write_to_png(cg_sheet, path);
    cairo_surface_destroy(cg_sheet);

    /* 2. Save & reload raw project JSON */
    snprintf(path, sizeof(path), "%s/test_project.holologo.json", out_dir);
    if (!project_save_json(&p, path, err, sizeof(err))) {
        fprintf(stderr, "FAIL save project: %s\n", err);
        return 1;
    }
    LogoProject p2;
    if (!project_load_json(&p2, path, err, sizeof(err))) {
        fprintf(stderr, "FAIL load project: %s\n", err);
        return 1;
    }
    if (p2.layer_count != p.layer_count || strcmp(p2.title, p.title) != 0) {
        fprintf(stderr, "FAIL round-trip mismatch: layers %d vs %d\n", p2.layer_count, p.layer_count);
        return 1;
    }

    /* 3. Export raw SVG, holocall SVG, raw PNG, holocall PNG, and animated GIF */
    snprintf(path, sizeof(path), "%s/logo_raw.svg", out_dir);
    if (!export_raw_logo_svg(&p2, path, err, sizeof(err))) { fprintf(stderr, "FAIL raw svg: %s\n", err); return 1; }

    p2.holo.layout = LAYOUT_CALL;
    p2.holo.seed = 42;
    snprintf(path, sizeof(path), "%s/logo_holocall.svg", out_dir);
    if (!export_holocall_svg(&p2, path, err, sizeof(err))) { fprintf(stderr, "FAIL holo svg: %s\n", err); return 1; }

    snprintf(path, sizeof(path), "%s/logo_raw.png", out_dir);
    if (!export_raw_logo_png(&p2, 512, path, err, sizeof(err))) { fprintf(stderr, "FAIL raw png: %s\n", err); return 1; }

    p2.holo.size = 600;
    snprintf(path, sizeof(path), "%s/logo_holocall.png", out_dir);
    if (!export_holocall_png(&p2, path, err, sizeof(err))) { fprintf(stderr, "FAIL holo png: %s\n", err); return 1; }

    p2.holo.gif_size = 400;
    p2.holo.fps = 12;
    snprintf(path, sizeof(path), "%s/logo_holocall.gif", out_dir);
    if (!export_holocall_gif(&p2, path, NULL, NULL, err, sizeof(err))) { fprintf(stderr, "FAIL gif: %s\n", err); return 1; }

    /* 4. Verify modular icon pack export & re-import round-trip */
    if (icon_packs_find("common")) {
        snprintf(path, sizeof(path), "%s/exported_common.holopack.json", out_dir);
        if (!icon_pack_export_file("common", path, err, sizeof(err))) {
            fprintf(stderr, "FAIL pack export: %s\n", err);
            return 1;
        }
        IconPack parsed;
        if (!icon_pack_parse_json_file(path, &parsed, err, sizeof(err))) {
            fprintf(stderr, "FAIL pack re-parse: %s\n", err);
            return 1;
        }
        int orig_cnt = icon_packs_find("common")->symbol_count;
        int ok_cnt = (parsed.symbol_count == orig_cnt);
        icon_pack_free_contents(&parsed);
        if (!ok_cnt) {
            fprintf(stderr, "FAIL pack round-trip symbol count mismatch\n");
            return 1;
        }
    }

    printf("SELF-TEST OK (%d packs, %d symbols, %d layers, JSON/SVG/PNG/GIF/PACK verified)\n",
           icon_packs_count(), nsym, p2.layer_count);
    return 0;
}

/* ============================================================================
 * Main entry point
 * ========================================================================== */

static void print_usage(const char *prog) {
    printf("Usage: %s [options] [project.holologo.json]\n"
           "Options:\n"
           "  --packs-dir <dir>                  Load bundled icon packs from <dir>\n"
           "  --user-packs-dir <dir>             Override user-imported icon packs directory\n"
           "  --list-packs                       List all loaded modular icon packs\n"
           "  --export-pack <pack_id> <out.json> Export a loaded icon pack to .holopack.json\n"
           "  --import-pack <in.holopack.json>   Validate and install an icon pack into user packs dir\n"
           "  --remove-pack <pack_id>            Remove a custom installed icon pack\n"
           "  --self-test <out_dir>              Run headless verification suite\n"
           "  -h, --help                         Show this help message\n",
           prog);
}

int main(int argc, char **argv) {
    srand((unsigned int)time(NULL));

    /* Pre-scan optional directory overrides and --help */
    const char *packs_dir_override = NULL;
    const char *user_dir_override = NULL;
    const char *project_arg = NULL;
    int do_self_test = 0;       const char *self_test_dir = NULL;
    int do_list_packs = 0;
    int do_export_pack = 0;     const char *exp_pack_id = NULL; const char *exp_pack_out = NULL;
    int do_import_pack = 0;     const char *imp_pack_in = NULL;
    int do_remove_pack = 0;     const char *rm_pack_id = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else if (strcmp(argv[i], "--packs-dir") == 0 && i + 1 < argc) {
            packs_dir_override = argv[++i];
        } else if (strcmp(argv[i], "--user-packs-dir") == 0 && i + 1 < argc) {
            user_dir_override = argv[++i];
        } else if (strcmp(argv[i], "--self-test") == 0 && i + 1 < argc) {
            do_self_test = 1;
            self_test_dir = argv[++i];
        } else if (strcmp(argv[i], "--list-packs") == 0) {
            do_list_packs = 1;
        } else if (strcmp(argv[i], "--export-pack") == 0 && i + 2 < argc) {
            do_export_pack = 1;
            exp_pack_id = argv[++i];
            exp_pack_out = argv[++i];
        } else if (strcmp(argv[i], "--import-pack") == 0 && i + 1 < argc) {
            do_import_pack = 1;
            imp_pack_in = argv[++i];
        } else if (strcmp(argv[i], "--remove-pack") == 0 && i + 1 < argc) {
            do_remove_pack = 1;
            rm_pack_id = argv[++i];
        } else if (argv[i][0] != '-') {
            project_arg = argv[i];
        }
    }

    if (user_dir_override) {
        icon_packs_set_user_dir(user_dir_override);
    }
    if (packs_dir_override) {
        icon_packs_load_dir(packs_dir_override, 1);
        char udir[1024];
        icon_packs_get_user_dir(udir, sizeof(udir));
        if (udir[0] && g_file_test(udir, G_FILE_TEST_IS_DIR)) {
            icon_packs_load_dir(udir, 0);
        }
    } else {
        icon_packs_load_default(argv[0]);
    }

    if (do_import_pack) {
        char pid[128] = "", err[256] = "";
        if (!icon_pack_import_file(imp_pack_in, 1, pid, sizeof(pid), err, sizeof(err))) {
            fprintf(stderr, "error: %s\n", err);
            icon_packs_clear();
            return 1;
        }
        const IconPack *p = icon_packs_find(pid);
        printf("IMPORTED PACK %s (%s, %d symbols)\n",
               pid, p ? p->name : pid, p ? p->symbol_count : 0);
        icon_packs_clear();
        return 0;
    }

    if (do_export_pack) {
        char err[256] = "";
        if (!icon_pack_export_file(exp_pack_id, exp_pack_out, err, sizeof(err))) {
            fprintf(stderr, "error: %s\n", err);
            icon_packs_clear();
            return 1;
        }
        const IconPack *p = icon_packs_find(exp_pack_id);
        printf("EXPORTED PACK %s (%d symbols) -> %s\n",
               exp_pack_id, p ? p->symbol_count : 0, exp_pack_out);
        icon_packs_clear();
        return 0;
    }

    if (do_remove_pack) {
        char err[256] = "";
        const IconPack *p = icon_packs_find(rm_pack_id);
        if (!p) {
            fprintf(stderr, "error: icon pack not found: %s\n", rm_pack_id);
            icon_packs_clear();
            return 1;
        }
        if (p->builtin) {
            fprintf(stderr, "error: cannot delete built-in pack '%s'\n", rm_pack_id);
            icon_packs_clear();
            return 1;
        }
        if (!icon_packs_remove(rm_pack_id, 1, err, sizeof(err))) {
            fprintf(stderr, "error: %s\n", err);
            icon_packs_clear();
            return 1;
        }
        printf("REMOVED PACK %s\n", rm_pack_id);
        icon_packs_clear();
        return 0;
    }

    if (do_list_packs) {
        int n = icon_packs_count();
        for (int i = 0; i < n; i++) {
            const IconPack *p = icon_packs_get(i);
            printf("%s\t%s\t%d\t%s\t%s\n",
                   p->id, p->name, p->symbol_count,
                   p->builtin ? "builtin" : "custom",
                   p->version ? p->version : "1.0");
        }
        icon_packs_clear();
        return 0;
    }

    if (do_self_test) {
        int rc = run_headless_self_test(self_test_dir);
        icon_packs_clear();
        return rc;
    }

    gtk_init(&argc, &argv);

    App *app = (App *)calloc(1, sizeof(App));
    snprintf(app->argv0, sizeof(app->argv0), "%s", argv[0] ? argv[0] : "");
    app->show_grid = 1;
    app->snap_grid = 1;
    app->show_pfp_guide = 1;
    app->preview_playing = 1;
    app->fixed_scale = 1;
    holo_renderer_init(&app->renderer);

    if (project_arg) {
        char err[256];
        if (project_load_json(&app->proj, project_arg, err, sizeof(err))) {
            snprintf(app->current_path, sizeof(app->current_path), "%s", project_arg);
        } else {
            fprintf(stderr, "Warning: %s — loading starter emblem\n", err);
            logo_project_init_starter(&app->proj);
        }
    } else {
        logo_project_init_starter(&app->proj);
    }
    history_init(&app->history, &app->proj);
    app->dirty = 0;
    app->saved_cursor = app->history.cursor;

    build_gui(app);
    sync_all_ui(app);
    gtk_widget_set_sensitive(app->btn_undo, FALSE);
    gtk_widget_set_sensitive(app->btn_redo, FALSE);

    guint timer_id = g_timeout_add(33, on_anim_tick, app);
    gtk_main();

    g_source_remove(timer_id);
    holo_renderer_free(&app->renderer);
    free(app);
    icon_packs_clear();
    return 0;
}
