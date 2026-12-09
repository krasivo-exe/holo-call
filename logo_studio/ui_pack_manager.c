#include "app_state.h"

#include <stdio.h>
#include <string.h>

/* ============================================================================
 * Shared File Dialog Helper (eliminates duplicated dialog code)
 * ========================================================================== */

char *run_file_dialog_for_parent(GtkWindow *parent, const char *title,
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

char *run_file_dialog(App *app, const char *title, GtkFileChooserAction action,
                      const char *default_name, const char *filter_name, const char *pattern) {
    return run_file_dialog_for_parent(GTK_WINDOW(app->window), title, action,
                                      default_name, filter_name, pattern);
}

/* ============================================================================
 * Modular Icon Pack Import / Export & Pack Manager Dialog
 * ========================================================================== */

void action_import_icon_pack(App *app, GtkWindow *parent_win) {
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

void action_export_icon_pack(App *app, const char *pack_id, GtkWindow *parent_win) {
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
    App       *app;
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
    int total_h = 0, total_a = 0, total_u = 0;
    for (int i = 0; i < npacks; i++) {
        int h = 0, a = 0, u = 0;
        icon_pack_count_origins(icon_packs_get(i), &h, &a, &u);
        total_h += h; total_a += a; total_u += u;
    }

    char user_dir[1024];
    icon_packs_get_user_dir(user_dir, sizeof(user_dir));
    char summary[1536];
    if (total_u > 0) {
        snprintf(summary, sizeof(summary),
                 "%d packs (%d icons: %d Human · %d AI · %d Unknown)  •  User folder: %s",
                 npacks, symbols_count(), total_h, total_a, total_u, user_dir);
    } else {
        snprintf(summary, sizeof(summary),
                 "%d packs (%d icons: %d Human · %d AI)  •  User folder: %s",
                 npacks, symbols_count(), total_h, total_a, user_dir);
    }
    gtk_label_set_text(GTK_LABEL(ctx->summary_label), summary);

    for (int i = 0; i < npacks; i++) {
        const IconPack *p = icon_packs_get(i);
        GtkWidget *row_hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_container_set_border_width(GTK_CONTAINER(row_hb), 6);
        if (p->source_url && p->source_url[0]) {
            char row_tip[512];
            snprintf(row_tip, sizeof(row_tip), "Source: %s", p->source_url);
            gtk_widget_set_tooltip_text(row_hb, row_tip);
        }

        GtkWidget *chk = gtk_check_button_new();
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chk), p->enabled ? TRUE : FALSE);
        gtk_widget_set_tooltip_text(chk, "Show or hide this pack in the symbol palette");
        g_object_set_data_full(G_OBJECT(chk), "pack-id", g_strdup(p->id), g_free);
        g_signal_connect(chk, "toggled", G_CALLBACK(on_pack_mgr_toggle), ctx);

        GtkWidget *info_vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        char orig_sum[64];
        icon_pack_format_origin_summary(p, orig_sum, sizeof(orig_sum));
        char title_txt[320];
        snprintf(title_txt, sizeof(title_txt), "%s  (%s)  —  %d icons  [%s · %s]",
                 p->name, p->id, p->symbol_count,
                 p->builtin ? "Built-in" : "Custom", orig_sum);
        GtkWidget *lbl_title = gtk_label_new(title_txt);
        gtk_label_set_xalign(GTK_LABEL(lbl_title), 0.0f);
        gtk_style_context_add_class(gtk_widget_get_style_context(lbl_title), "section-hdr");

        int has_lic = (p->license && p->license[0]);
        char sub_txt[768];
        snprintf(sub_txt, sizeof(sub_txt), "%s%s%s%s%s%s%s",
                 (p->description && p->description[0]) ? p->description : "Modular vector icon pack",
                 has_lic ? "  •  " : "",
                 has_lic ? p->license : "",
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

void open_pack_manager_dialog(App *app) {
    GtkWidget *dlg = gtk_dialog_new_with_buttons(
        "Modular Icon Packs", GTK_WINDOW(app->window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "_Close", GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg), 720, 480);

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
