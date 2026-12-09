#include "app_state.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ============================================================================
 * Per-icon Provenance Badge Renderer (HUMAN / AI / ?)
 * ========================================================================== */

void draw_origin_badge_cairo(cairo_t *cr, SymbolOrigin origin, double x_right, double y_top) {
    const char *txt = symbol_origin_badge(origin);
    double bg_r, bg_g, bg_b, bg_a;
    double fg_r, fg_g, fg_b;

    if (origin == ORIGIN_HUMAN) {
        bg_r = 0.05; bg_g = 0.25; bg_b = 0.16; bg_a = 0.94;
        fg_r = 0.24; fg_g = 1.00; fg_b = 0.60; /* #3dff9a */
    } else if (origin == ORIGIN_AI) {
        bg_r = 0.28; bg_g = 0.08; bg_b = 0.25; bg_a = 0.94;
        fg_r = 1.00; fg_g = 0.44; fg_b = 0.85; /* #ff70d9 */
    } else {
        bg_r = 0.12; bg_g = 0.17; bg_b = 0.22; bg_a = 0.90;
        fg_r = 0.56; fg_g = 0.66; fg_b = 0.71; /* #8fa8b5 */
    }

    cairo_save(cr);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 7.5);
    cairo_text_extents_t ext;
    cairo_text_extents(cr, txt, &ext);

    double pad_x = 3.5;
    double pill_w = fmax(14.0, ext.width + pad_x * 2.0);
    double pill_h = 11.0;
    double rad = 3.0;
    double x = x_right - pill_w;
    double y = y_top;

    cairo_new_sub_path(cr);
    cairo_arc(cr, x + pill_w - rad, y + rad,          rad, -M_PI * 0.5, 0.0);
    cairo_arc(cr, x + pill_w - rad, y + pill_h - rad, rad,  0.0,        M_PI * 0.5);
    cairo_arc(cr, x + rad,          y + pill_h - rad, rad,  M_PI * 0.5, M_PI);
    cairo_arc(cr, x + rad,          y + rad,          rad,  M_PI,       M_PI * 1.5);
    cairo_close_path(cr);

    cairo_set_source_rgba(cr, bg_r, bg_g, bg_b, bg_a);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, fg_r, fg_g, fg_b, 0.85);
    cairo_set_line_width(cr, 0.75);
    cairo_stroke(cr);

    cairo_set_source_rgb(cr, fg_r, fg_g, fg_b);
    double tx = x + (pill_w - ext.width) * 0.5 - ext.x_bearing;
    double ty = y + (pill_h - ext.height) * 0.5 - ext.y_bearing;
    cairo_move_to(cr, tx, ty);
    cairo_show_text(cr, txt);
    cairo_restore(cr);
}

static int symbol_matches_filter(const SymbolDef *sym, int origin_filter) {
    if (!sym) return 0;
    if (origin_filter == 1) return sym->origin == ORIGIN_HUMAN;
    if (origin_filter == 2) return sym->origin == ORIGIN_AI;
    return 1;
}

static gboolean on_symbol_thumb_draw(GtkWidget *w, cairo_t *cr, gpointer userdata) {
    (void)userdata;
    const char *sym_id = (const char *)g_object_get_data(G_OBJECT(w), "sym-id");
    const SymbolDef *sym = symbols_find(sym_id);
    if (!sym) return FALSE;

    int aw = gtk_widget_get_allocated_width(w);
    int ah = gtk_widget_get_allocated_height(w);
    double top_strip = 13.0;
    double body_h = fmax(16.0, (double)ah - top_strip);

    cairo_save(cr);
    cairo_translate(cr, aw * 0.5, top_strip + body_h * 0.5);
    double s = fmin((double)aw * 0.42, body_h * 0.44) / 100.0;
    cairo_scale(cr, s, s);
    LayerStyle st = sym->default_outline ? STYLE_OUTLINE : STYLE_FILL;
    symbol_draw_cairo(cr, sym, st, 0.72, 0.96, 1.0, 0.0, 0.0, 0.0, 8.0, 0.96);
    cairo_restore(cr);

    draw_origin_badge_cairo(cr, sym->origin, (double)aw - 1.5, 1.5);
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

static void format_symbol_tooltip(const IconPack *pack, const SymbolDef *sym,
                                  char *out, size_t out_sz) {
    int has_lic = (pack && pack->license && pack->license[0]);
    int has_auth = (pack && pack->author && pack->author[0]);
    int has_url = (pack && pack->source_url && pack->source_url[0]);
    snprintf(out, out_sz, "%s (%s%s%s)\nPack: %s%s%s%s%s",
             sym->name,
             symbol_origin_label(sym->origin),
             has_lic ? " · " : "",
             has_lic ? pack->license : "",
             pack ? pack->name : "",
             has_auth ? " · " : "",
             has_auth ? pack->author : "",
             has_url ? "\nSource: " : "",
             has_url ? pack->source_url : "");
}

void rebuild_symbol_palette(App *app, const char *focus_pack_id) {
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

        int matched = 0;
        for (int i = 0; i < pack->symbol_count; i++) {
            if (symbol_matches_filter(&pack->symbols[i], app->origin_filter)) matched++;
        }
        if (matched == 0) continue;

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
            if (!symbol_matches_filter(sym, app->origin_filter)) continue;

            GtkWidget *btn = gtk_button_new();
            char sym_tip[512];
            format_symbol_tooltip(pack, sym, sym_tip, sizeof(sym_tip));
            gtk_widget_set_tooltip_text(btn, sym_tip);
            gtk_style_context_add_class(gtk_widget_get_style_context(btn), "sym-btn");

            GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
            GtkWidget *da = gtk_drawing_area_new();
            gtk_widget_set_size_request(da, 52, 48);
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
        char orig_sum[64];
        icon_pack_format_origin_summary(pack, orig_sum, sizeof(orig_sum));
        int has_lic = (pack->license && pack->license[0]);
        char tip[768];
        snprintf(tip, sizeof(tip), "%s (%d icons · %s%s%s)%s%s%s",
                 pack->name, pack->symbol_count, orig_sum,
                 has_lic ? " · " : "",
                 has_lic ? pack->license : "",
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
        const char *msg =
            (app->origin_filter == 1) ? "No Human-made icons enabled.\nImport a human-made pack or switch filter to All." :
            (app->origin_filter == 2) ? "No AI-generated icons enabled.\nSwitch filter to All or enable a pack." :
            "No icon packs enabled.\nClick Import… or Packs… above.";
        GtkWidget *empty = gtk_label_new(msg);
        gtk_label_set_justify(GTK_LABEL(empty), GTK_JUSTIFY_CENTER);
        gtk_notebook_append_page(GTK_NOTEBOOK(app->sym_notebook), empty, gtk_label_new("Empty"));
    }

    gtk_widget_show_all(app->sym_notebook);
    gtk_notebook_set_current_page(GTK_NOTEBOOK(app->sym_notebook), target_page);
}

static void on_origin_filter_toggled(GtkToggleButton *tb, gpointer userdata) {
    App *app = (App *)userdata;
    if (!gtk_toggle_button_get_active(tb)) return;
    int nf = 0;
    if ((GtkWidget *)tb == app->rb_filter_human) nf = 1;
    else if ((GtkWidget *)tb == app->rb_filter_ai) nf = 2;
    if (app->origin_filter == nf) return;
    app->origin_filter = nf;
    rebuild_symbol_palette(app, NULL);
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

GtkWidget *build_symbol_palette(App *app) {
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

    /* Origin Filter Bar: All | Human | AI */
    GtkWidget *flt_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_start(flt_row, 6);
    gtk_widget_set_margin_end(flt_row, 6);
    gtk_widget_set_margin_bottom(flt_row, 2);

    GtkWidget *flt_lbl = gtk_label_new("Origin:");
    gtk_style_context_add_class(gtk_widget_get_style_context(flt_lbl), "prop-lbl");

    GtkWidget *seg = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(seg), "linked");

    app->rb_filter_all   = gtk_radio_button_new_with_label(NULL, "All");
    app->rb_filter_human = gtk_radio_button_new_with_label_from_widget(
        GTK_RADIO_BUTTON(app->rb_filter_all), "Human");
    app->rb_filter_ai    = gtk_radio_button_new_with_label_from_widget(
        GTK_RADIO_BUTTON(app->rb_filter_all), "AI");

    gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(app->rb_filter_all), FALSE);
    gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(app->rb_filter_human), FALSE);
    gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(app->rb_filter_ai), FALSE);

    gtk_style_context_add_class(gtk_widget_get_style_context(app->rb_filter_all), "origin-filter");
    gtk_style_context_add_class(gtk_widget_get_style_context(app->rb_filter_human), "origin-filter");
    gtk_style_context_add_class(gtk_widget_get_style_context(app->rb_filter_human), "origin-filter-human");
    gtk_style_context_add_class(gtk_widget_get_style_context(app->rb_filter_ai), "origin-filter");
    gtk_style_context_add_class(gtk_widget_get_style_context(app->rb_filter_ai), "origin-filter-ai");

    gtk_widget_set_tooltip_text(app->rb_filter_all, "Show all icons");
    gtk_widget_set_tooltip_text(app->rb_filter_human, "Show only human-made icons");
    gtk_widget_set_tooltip_text(app->rb_filter_ai, "Show only AI-generated icons");

    g_signal_connect(app->rb_filter_all,   "toggled", G_CALLBACK(on_origin_filter_toggled), app);
    g_signal_connect(app->rb_filter_human, "toggled", G_CALLBACK(on_origin_filter_toggled), app);
    g_signal_connect(app->rb_filter_ai,    "toggled", G_CALLBACK(on_origin_filter_toggled), app);

    gtk_box_pack_start(GTK_BOX(seg), app->rb_filter_all,   TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(seg), app->rb_filter_human, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(seg), app->rb_filter_ai,    TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(flt_row), flt_lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(flt_row), seg, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vb), flt_row, FALSE, FALSE, 0);

    app->sym_notebook = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(app->sym_notebook), TRUE);
    rebuild_symbol_palette(app, NULL);
    gtk_box_pack_start(GTK_BOX(vb), app->sym_notebook, TRUE, TRUE, 0);
    return vb;
}
