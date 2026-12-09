#ifndef HOLO_APP_STATE_H
#define HOLO_APP_STATE_H

#include <gtk/gtk.h>
#include <cairo.h>
#include <stdint.h>

#include "model.h"
#include "symbols.h"
#include "holo_render.h"
#include "project_io.h"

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

typedef struct App {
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
    GtkWidget *btn_export_gif;

    /* Provenance filter widgets in symbol palette (0=All, 1=Human, 2=AI) */
    int        origin_filter;
    GtkWidget *rb_filter_all;
    GtkWidget *rb_filter_human;
    GtkWidget *rb_filter_ai;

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
    LogoProject  proj;
    HistoryStack history;
    HoloRenderer renderer;
    Layer        clipboard;
    int          has_clipboard;
    char        *current_path;
    int          dirty;
    uint64_t     saved_rev;
    guint        debounce_history_id;

    /* Async GIF export state */
    int          exporting;
    int          closing;

    /* View & guide flags */
    int    show_grid;
    int    snap_grid;
    int    show_pfp_guide;
    int    preview_playing;
    int    fixed_scale;
    int    updating_ui;
    double anim_t;

    /* Canvas coordinate mapping */
    double cv_ox, cv_oy, cv_scale;

    /* Active drag */
    DragMode drag_mode;
    double   drag_start_cx, drag_start_cy;
    Layer    drag_orig_layer;
    int      snap_guide_x, snap_guide_y;

    /* Dynamic preset paths discovered relative to exe */
    GPtrArray *preset_paths;
    char      *argv0;
} App;

/* Shared UI functions across app.c / ui_palette.c / ui_pack_manager.c */
void  set_status(App *app, const char *fmt, ...);
void  mark_project_changed(App *app, int push_history);
void  add_symbol_layer(App *app, const char *sym_id, const char *display_name);
char *run_file_dialog_for_parent(GtkWindow *parent, const char *title,
                                 GtkFileChooserAction action,
                                 const char *default_name,
                                 const char *filter_name, const char *pattern);
char *run_file_dialog(App *app, const char *title, GtkFileChooserAction action,
                      const char *default_name, const char *filter_name, const char *pattern);

/* ui_palette.c */
void       draw_origin_badge_cairo(cairo_t *cr, SymbolOrigin origin, double x_right, double y_top);
void       rebuild_symbol_palette(App *app, const char *focus_pack_id);
GtkWidget *build_symbol_palette(App *app);

/* ui_pack_manager.c */
void action_import_icon_pack(App *app, GtkWindow *parent_win);
void action_export_icon_pack(App *app, const char *pack_id, GtkWindow *parent_win);
void open_pack_manager_dialog(App *app);

#endif /* HOLO_APP_STATE_H */
