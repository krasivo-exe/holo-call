#include "project_io.h"
#include "symbols.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Minimal self-contained JSON DOM parser (zero external dependencies)
 * ========================================================================== */

typedef enum {
    JT_NULL,
    JT_BOOL,
    JT_NUM,
    JT_STR,
    JT_ARR,
    JT_OBJ
} JType;

typedef struct JVal JVal;

typedef struct {
    char *key;
    JVal *val;
} JPair;

struct JVal {
    JType type;
    int bval;
    double nval;
    char *sval;
    JVal **items;
    size_t count;
    JPair *pairs;
    size_t pcount;
};

static void jval_free(JVal *v) {
    if (!v) return;
    free(v->sval);
    if (v->items) {
        for (size_t i = 0; i < v->count; i++) jval_free(v->items[i]);
        free(v->items);
    }
    if (v->pairs) {
        for (size_t i = 0; i < v->pcount; i++) {
            free(v->pairs[i].key);
            jval_free(v->pairs[i].val);
        }
        free(v->pairs);
    }
    free(v);
}

static JVal *jval_new(JType t) {
    JVal *v = (JVal *)calloc(1, sizeof(JVal));
    if (v) v->type = t;
    return v;
}

static void jskip(const char **p) {
    while (**p && isspace((unsigned char)**p)) (*p)++;
}

static char *jparse_string_raw(const char **p) {
    jskip(p);
    if (**p != '"') return NULL;
    (*p)++;
    size_t cap = 64, len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) return NULL;

    while (**p && **p != '"') {
        unsigned char c = (unsigned char)*(*p)++;
        if (c == '\\') {
            char e = *(*p)++;
            if (!e) { free(buf); return NULL; }
            switch (e) {
                case '"':  c = '"'; break;
                case '\\': c = '\\'; break;
                case '/':  c = '/'; break;
                case 'b':  c = '\b'; break;
                case 'f':  c = '\f'; break;
                case 'n':  c = '\n'; break;
                case 'r':  c = '\r'; break;
                case 't':  c = '\t'; break;
                case 'u': {
                    unsigned int code = 0;
                    for (int i = 0; i < 4; i++) {
                        char h = *(*p);
                        if (!isxdigit((unsigned char)h)) break;
                        (*p)++;
                        code <<= 4;
                        if (h >= '0' && h <= '9') code |= (unsigned int)(h - '0');
                        else if (h >= 'a' && h <= 'f') code |= (unsigned int)(10 + h - 'a');
                        else code |= (unsigned int)(10 + h - 'A');
                    }
                    c = (code < 128) ? (unsigned char)code : '?';
                    break;
                }
                default: c = (unsigned char)e; break;
            }
        }
        if (len + 2 >= cap) {
            cap *= 2;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) { free(buf); return NULL; }
            buf = nb;
        }
        buf[len++] = (char)c;
    }
    if (**p != '"') { free(buf); return NULL; }
    (*p)++;
    buf[len] = '\0';
    return buf;
}

static JVal *jparse_value(const char **p);

static JVal *jparse_array(const char **p) {
    (*p)++; /* '[' */
    JVal *arr = jval_new(JT_ARR);
    if (!arr) return NULL;
    size_t cap = 8;
    jskip(p);
    if (**p == ']') { (*p)++; return arr; }

    arr->items = (JVal **)malloc(cap * sizeof(JVal *));
    while (**p) {
        JVal *elem = jparse_value(p);
        if (!elem) { jval_free(arr); return NULL; }
        if (arr->count >= cap) {
            cap *= 2;
            arr->items = (JVal **)realloc(arr->items, cap * sizeof(JVal *));
        }
        arr->items[arr->count++] = elem;
        jskip(p);
        if (**p == ',') { (*p)++; continue; }
        if (**p == ']') { (*p)++; return arr; }
        jval_free(arr);
        return NULL;
    }
    jval_free(arr);
    return NULL;
}

static JVal *jparse_object(const char **p) {
    (*p)++; /* '{' */
    JVal *obj = jval_new(JT_OBJ);
    if (!obj) return NULL;
    size_t cap = 16;
    jskip(p);
    if (**p == '}') { (*p)++; return obj; }

    obj->pairs = (JPair *)malloc(cap * sizeof(JPair));
    while (**p) {
        char *key = jparse_string_raw(p);
        if (!key) { jval_free(obj); return NULL; }
        jskip(p);
        if (**p != ':') { free(key); jval_free(obj); return NULL; }
        (*p)++;
        JVal *val = jparse_value(p);
        if (!val) { free(key); jval_free(obj); return NULL; }
        if (obj->pcount >= cap) {
            cap *= 2;
            obj->pairs = (JPair *)realloc(obj->pairs, cap * sizeof(JPair));
        }
        obj->pairs[obj->pcount].key = key;
        obj->pairs[obj->pcount].val = val;
        obj->pcount++;
        jskip(p);
        if (**p == ',') { (*p)++; continue; }
        if (**p == '}') { (*p)++; return obj; }
        jval_free(obj);
        return NULL;
    }
    jval_free(obj);
    return NULL;
}

static JVal *jparse_value(const char **p) {
    jskip(p);
    if (!**p) return NULL;
    char c = **p;
    if (c == '{') return jparse_object(p);
    if (c == '[') return jparse_array(p);
    if (c == '"') {
        char *s = jparse_string_raw(p);
        if (!s) return NULL;
        JVal *v = jval_new(JT_STR);
        v->sval = s;
        return v;
    }
    if (strncmp(*p, "true", 4) == 0) {
        *p += 4;
        JVal *v = jval_new(JT_BOOL);
        v->bval = 1;
        return v;
    }
    if (strncmp(*p, "false", 5) == 0) {
        *p += 5;
        JVal *v = jval_new(JT_BOOL);
        v->bval = 0;
        return v;
    }
    if (strncmp(*p, "null", 4) == 0) {
        *p += 4;
        return jval_new(JT_NULL);
    }
    if (c == '-' || isdigit((unsigned char)c)) {
        char *end = NULL;
        double num = strtod(*p, &end);
        if (end == *p) return NULL;
        *p = end;
        JVal *v = jval_new(JT_NUM);
        v->nval = num;
        return v;
    }
    return NULL;
}

static const JVal *jobj_get(const JVal *obj, const char *key) {
    if (!obj || obj->type != JT_OBJ) return NULL;
    for (size_t i = 0; i < obj->pcount; i++) {
        if (strcmp(obj->pairs[i].key, key) == 0) return obj->pairs[i].val;
    }
    return NULL;
}

static void jget_str(const JVal *obj, const char *key, char *dst, size_t dstsz) {
    const JVal *v = jobj_get(obj, key);
    if (v && v->type == JT_STR && v->sval) {
        snprintf(dst, dstsz, "%s", v->sval);
    }
}

static int jget_int(const JVal *obj, const char *key, int fallback) {
    const JVal *v = jobj_get(obj, key);
    if (!v) return fallback;
    if (v->type == JT_NUM) return (int)v->nval;
    if (v->type == JT_BOOL) return v->bval ? 1 : 0;
    return fallback;
}

static double jget_dbl(const JVal *obj, const char *key, double fallback) {
    const JVal *v = jobj_get(obj, key);
    if (v && v->type == JT_NUM) return v->nval;
    return fallback;
}

static char *read_entire_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0 || sz > 32 * 1024 * 1024) { fclose(f); return NULL; }
    rewind(f);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    buf[got] = '\0';
    fclose(f);
    return buf;
}

static void write_json_escaped(FILE *f, const char *s) {
    fputc('"', f);
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        switch (c) {
            case '"':  fputs("\\\"", f); break;
            case '\\': fputs("\\\\", f); break;
            case '\n': fputs("\\n", f); break;
            case '\r': fputs("\\r", f); break;
            case '\t': fputs("\\t", f); break;
            default:
                if (c < 0x20) fprintf(f, "\\u%04x", c);
                else fputc(c, f);
                break;
        }
    }
    fputc('"', f);
}

/* ============================================================================
 * HoloConfig preset JSON I/O (18 keys shared with holocall.py & studio.html)
 * ========================================================================== */

static void write_holo_fields(FILE *f, const HoloConfig *c, const char *ind) {
    fprintf(f, "%s\"layout\": ", ind);
    write_json_escaped(f, c->layout == LAYOUT_PFP ? "pfp" : "call");
    fprintf(f, ",\n%s\"name\": ", ind);    write_json_escaped(f, c->name);
    fprintf(f, ",\n%s\"header\": ", ind);  write_json_escaped(f, c->header);
    fprintf(f, ",\n%s\"footer\": ", ind);  write_json_escaped(f, c->footer);
    fprintf(f, ",\n%s\"signal\": %d", ind, c->signal);
    fprintf(f, ",\n%s\"color\": ", ind);   write_json_escaped(f, c->color);
    fprintf(f, ",\n%s\"accent\": ", ind);  write_json_escaped(f, c->accent);
    fprintf(f, ",\n%s\"fit\": ", ind);
    write_json_escaped(f, c->fit == FIT_COVER ? "cover" : "contain");
    fprintf(f, ",\n%s\"contrast\": %.4g", ind, c->contrast);
    fprintf(f, ",\n%s\"glow\": %.4g", ind, c->glow);
    fprintf(f, ",\n%s\"chroma\": %.4g", ind, c->chroma);
    fprintf(f, ",\n%s\"glitch\": %d", ind, c->glitch);
    fprintf(f, ",\n%s\"bands\": %d", ind, c->bands);
    fprintf(f, ",\n%s\"noise\": %.4g", ind, c->noise);
    fprintf(f, ",\n%s\"seed\": %d", ind, c->seed);
    fprintf(f, ",\n%s\"size\": %d", ind, c->size);
    fprintf(f, ",\n%s\"gif_size\": %d", ind, c->gif_size);
    fprintf(f, ",\n%s\"fps\": %d\n", ind, c->fps);
}

static void apply_holo_json(HoloConfig *c, const JVal *obj) {
    if (!obj || obj->type != JT_OBJ) return;
    char tmp[64];
    tmp[0] = '\0';
    jget_str(obj, "layout", tmp, sizeof(tmp));
    if (strcmp(tmp, "pfp") == 0) c->layout = LAYOUT_PFP;
    else if (strcmp(tmp, "call") == 0) c->layout = LAYOUT_CALL;

    jget_str(obj, "name", c->name, sizeof(c->name));
    jget_str(obj, "header", c->header, sizeof(c->header));
    jget_str(obj, "footer", c->footer, sizeof(c->footer));
    c->signal = jget_int(obj, "signal", c->signal);
    if (c->signal < 0) c->signal = 0;
    if (c->signal > 100) c->signal = 100;

    tmp[0] = '\0';
    jget_str(obj, "color", tmp, sizeof(tmp));
    double r, g, b;
    if (tmp[0] && parse_hex_rgb(tmp, &r, &g, &b)) format_hex_rgb(r, g, b, c->color);

    tmp[0] = '\0';
    jget_str(obj, "accent", tmp, sizeof(tmp));
    if (tmp[0] && parse_hex_rgb(tmp, &r, &g, &b)) format_hex_rgb(r, g, b, c->accent);

    tmp[0] = '\0';
    jget_str(obj, "fit", tmp, sizeof(tmp));
    if (strcmp(tmp, "cover") == 0) c->fit = FIT_COVER;
    else if (strcmp(tmp, "contain") == 0) c->fit = FIT_CONTAIN;

    c->contrast = jget_dbl(obj, "contrast", c->contrast);
    c->glow     = jget_dbl(obj, "glow", c->glow);
    c->chroma   = jget_dbl(obj, "chroma", c->chroma);
    c->glitch   = jget_int(obj, "glitch", c->glitch);
    c->bands    = jget_int(obj, "bands", c->bands);
    c->noise    = jget_dbl(obj, "noise", c->noise);
    c->seed     = jget_int(obj, "seed", c->seed);
    c->size     = jget_int(obj, "size", c->size);
    c->gif_size = jget_int(obj, "gif_size", c->gif_size);
    c->fps      = jget_int(obj, "fps", c->fps);

    if (c->bands < 0) c->bands = 0;
    if (c->bands > 10) c->bands = 10;
    if (c->glitch < 0) c->glitch = 0;
    if (c->noise < 0.0) c->noise = 0.0;
    if (c->noise > 1.0) c->noise = 1.0;
    if (c->size < 64) c->size = 64;
    if (c->gif_size < 64) c->gif_size = 64;
    if (c->fps < 1) c->fps = 1;
    if (c->fps > 30) c->fps = 30;
}

int holo_preset_save_json(const HoloConfig *cfg, const char *path, char *errbuf, size_t errsz) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        if (errbuf) snprintf(errbuf, errsz, "Cannot write preset file: %s", path);
        return 0;
    }
    fputs("{\n", f);
    write_holo_fields(f, cfg, "  ");
    fputs("}\n", f);
    fclose(f);
    return 1;
}

int holo_preset_load_json(HoloConfig *cfg, const char *path, char *errbuf, size_t errsz) {
    char *txt = read_entire_file(path);
    if (!txt) {
        if (errbuf) snprintf(errbuf, errsz, "Cannot read preset file: %s", path);
        return 0;
    }
    const char *p = txt;
    JVal *root = jparse_value(&p);
    free(txt);
    if (!root || root->type != JT_OBJ) {
        jval_free(root);
        if (errbuf) snprintf(errbuf, errsz, "Invalid preset JSON: %s", path);
        return 0;
    }
    apply_holo_json(cfg, root);
    jval_free(root);
    return 1;
}

/* ============================================================================
 * Raw LogoProject JSON I/O (.holologo.json)
 * ========================================================================== */

int project_save_json(const LogoProject *proj, const char *path, char *errbuf, size_t errsz) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        if (errbuf) snprintf(errbuf, errsz, "Cannot write project file: %s", path);
        return 0;
    }
    fputs("{\n", f);
    fputs("  \"format\": \"holocall_logo_project_v1\",\n", f);
    fputs("  \"title\": ", f); write_json_escaped(f, proj->title); fputs(",\n", f);
    fprintf(f, "  \"canvas_w\": %d,\n", proj->canvas_w > 0 ? proj->canvas_w : LOGO_CANVAS_SIZE);
    fprintf(f, "  \"canvas_h\": %d,\n", proj->canvas_h > 0 ? proj->canvas_h : LOGO_CANVAS_SIZE);
    fputs("  \"bg_color\": ", f); write_json_escaped(f, proj->bg_color); fputs(",\n", f);

    fputs("  \"layers\": [\n", f);
    for (int i = 0; i < proj->layer_count; i++) {
        const Layer *l = &proj->layers[i];
        const char *st = (l->style == STYLE_OUTLINE) ? "outline"
                       : (l->style == STYLE_BOTH)    ? "both" : "fill";
        fputs("    {\n", f);
        fputs("      \"symbol_id\": ", f);    write_json_escaped(f, l->symbol_id);
        fputs(",\n      \"name\": ", f);      write_json_escaped(f, l->name);
        fputs(",\n      \"text\": ", f);      write_json_escaped(f, l->text);
        fprintf(f, ",\n      \"x\": %.2f,\n      \"y\": %.2f,\n      \"sx\": %.2f,\n      \"sy\": %.2f",
                l->x, l->y, l->sx, l->sy);
        fprintf(f, ",\n      \"angle\": %.2f,\n      \"flip_h\": %s,\n      \"flip_v\": %s",
                l->angle, l->flip_h ? "true" : "false", l->flip_v ? "true" : "false");
        fputs(",\n      \"style\": ", f);        write_json_escaped(f, st);
        fputs(",\n      \"color\": ", f);        write_json_escaped(f, l->color);
        fputs(",\n      \"stroke_color\": ", f); write_json_escaped(f, l->stroke_color);
        fprintf(f, ",\n      \"stroke_width\": %.2f,\n      \"opacity\": %.3f",
                l->stroke_width, l->opacity);
        fprintf(f, ",\n      \"visible\": %s,\n      \"locked\": %s\n",
                l->visible ? "true" : "false", l->locked ? "true" : "false");
        fprintf(f, "    }%s\n", (i + 1 < proj->layer_count) ? "," : "");
    }
    fputs("  ],\n", f);

    fputs("  \"holo\": {\n", f);
    write_holo_fields(f, &proj->holo, "    ");
    fputs("  }\n", f);
    fputs("}\n", f);
    fclose(f);
    return 1;
}

int project_load_json(LogoProject *proj, const char *path, char *errbuf, size_t errsz) {
    char *txt = read_entire_file(path);
    if (!txt) {
        if (errbuf) snprintf(errbuf, errsz, "Cannot read project file: %s", path);
        return 0;
    }
    const char *p = txt;
    JVal *root = jparse_value(&p);
    free(txt);
    if (!root || root->type != JT_OBJ) {
        jval_free(root);
        if (errbuf) snprintf(errbuf, errsz, "Invalid project JSON: %s", path);
        return 0;
    }

    LogoProject tmp;
    logo_project_init_empty(&tmp);
    jget_str(root, "title", tmp.title, sizeof(tmp.title));
    tmp.canvas_w = jget_int(root, "canvas_w", LOGO_CANVAS_SIZE);
    tmp.canvas_h = jget_int(root, "canvas_h", LOGO_CANVAS_SIZE);
    jget_str(root, "bg_color", tmp.bg_color, sizeof(tmp.bg_color));

    const JVal *layers = jobj_get(root, "layers");
    if (layers && layers->type == JT_ARR) {
        for (size_t i = 0; i < layers->count && tmp.layer_count < MAX_LAYERS; i++) {
            const JVal *lo = layers->items[i];
            if (!lo || lo->type != JT_OBJ) continue;
            Layer *l = &tmp.layers[tmp.layer_count++];
            layer_init_default(l, "common_square", "Layer");
            jget_str(lo, "symbol_id", l->symbol_id, sizeof(l->symbol_id));
            jget_str(lo, "name", l->name, sizeof(l->name));
            jget_str(lo, "text", l->text, sizeof(l->text));
            l->x = jget_dbl(lo, "x", l->x);
            l->y = jget_dbl(lo, "y", l->y);
            l->sx = jget_dbl(lo, "sx", l->sx);
            l->sy = jget_dbl(lo, "sy", l->sy);
            l->angle = jget_dbl(lo, "angle", l->angle);
            l->flip_h = jget_int(lo, "flip_h", 0) ? 1 : 0;
            l->flip_v = jget_int(lo, "flip_v", 0) ? 1 : 0;
            char st[32] = "";
            jget_str(lo, "style", st, sizeof(st));
            if (strcmp(st, "outline") == 0) l->style = STYLE_OUTLINE;
            else if (strcmp(st, "both") == 0) l->style = STYLE_BOTH;
            else l->style = STYLE_FILL;

            char col[32] = "";
            double r, g, b;
            jget_str(lo, "color", col, sizeof(col));
            if (col[0] && parse_hex_rgb(col, &r, &g, &b)) format_hex_rgb(r, g, b, l->color);
            col[0] = '\0';
            jget_str(lo, "stroke_color", col, sizeof(col));
            if (col[0] && parse_hex_rgb(col, &r, &g, &b)) format_hex_rgb(r, g, b, l->stroke_color);

            l->stroke_width = jget_dbl(lo, "stroke_width", l->stroke_width);
            if (l->stroke_width < 0.5) l->stroke_width = 0.5;
            l->opacity = jget_dbl(lo, "opacity", l->opacity);
            if (l->opacity < 0.0) l->opacity = 0.0;
            if (l->opacity > 1.0) l->opacity = 1.0;
            l->visible = jget_int(lo, "visible", 1) ? 1 : 0;
            l->locked = jget_int(lo, "locked", 0) ? 1 : 0;
        }
    }

    const JVal *holo = jobj_get(root, "holo");
    if (holo && holo->type == JT_OBJ) {
        apply_holo_json(&tmp.holo, holo);
    }

    tmp.selected = tmp.layer_count > 0 ? tmp.layer_count - 1 : -1;
    *proj = tmp;
    jval_free(root);
    return 1;
}

/* ============================================================================
 * Modular Icon Pack JSON I/O (.holopack.json)
 * ========================================================================== */

static char *io_dup_str(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *out = (char *)malloc(n);
    if (out) memcpy(out, s, n);
    return out;
}

static int is_valid_slug(const char *s) {
    if (!s || !s[0]) return 0;
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++, n++) {
        if (n >= 63) return 0;
        if (!(isalnum(*p) || *p == '_' || *p == '-')) return 0;
    }
    return 1;
}

int icon_pack_parse_json_file(const char *path, IconPack *out_pack, char *errbuf, size_t errsz) {
    if (!path || !out_pack) return 0;
    char *txt = read_entire_file(path);
    if (!txt) {
        if (errbuf) snprintf(errbuf, errsz, "Cannot read icon pack file: %s", path);
        return 0;
    }
    const char *p = txt;
    JVal *root = jparse_value(&p);
    free(txt);
    if (!root || root->type != JT_OBJ) {
        jval_free(root);
        if (errbuf) snprintf(errbuf, errsz, "Invalid icon pack JSON: %s", path);
        return 0;
    }

    const JVal *vfmt = jobj_get(root, "format");
    if (!vfmt || vfmt->type != JT_STR || !vfmt->sval ||
        strcmp(vfmt->sval, "holocall_icon_pack_v1") != 0) {
        jval_free(root);
        if (errbuf) snprintf(errbuf, errsz, "Not a holocall_icon_pack_v1 file: %s", path);
        return 0;
    }

    const JVal *vid   = jobj_get(root, "id");
    const JVal *vname = jobj_get(root, "name");
    const JVal *vsyms = jobj_get(root, "symbols");
    if (!vid || vid->type != JT_STR || !is_valid_slug(vid->sval)) {
        jval_free(root);
        if (errbuf) snprintf(errbuf, errsz, "Icon pack 'id' must be 1-63 chars [a-zA-Z0-9_-]");
        return 0;
    }
    if (!vname || vname->type != JT_STR || !vname->sval || !vname->sval[0]) {
        if (errbuf) snprintf(errbuf, errsz, "Icon pack '%s' is missing a display 'name'", vid->sval);
        jval_free(root);
        return 0;
    }
    if (!vsyms || vsyms->type != JT_ARR || vsyms->count == 0) {
        if (errbuf) snprintf(errbuf, errsz, "Icon pack '%s' must contain at least one symbol", vid->sval);
        jval_free(root);
        return 0;
    }

    IconPack tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.id          = io_dup_str(vid->sval);
    tmp.name        = io_dup_str(vname->sval);
    const JVal *vd  = jobj_get(root, "description");
    const JVal *va  = jobj_get(root, "author");
    const JVal *vv  = jobj_get(root, "version");
    tmp.description = io_dup_str((vd && vd->type == JT_STR && vd->sval) ? vd->sval : "");
    tmp.author      = io_dup_str((va && va->type == JT_STR && va->sval) ? va->sval : "");
    tmp.version     = io_dup_str((vv && vv->type == JT_STR && vv->sval) ? vv->sval : "1.0");
    tmp.source_path = io_dup_str(path);
    tmp.order       = jget_int(root, "order", 100);
    tmp.builtin     = 0;
    tmp.enabled     = 1;

    tmp.symbols = (SymbolDef *)calloc(vsyms->count, sizeof(SymbolDef));
    if (!tmp.symbols) {
        if (errbuf) snprintf(errbuf, errsz, "Out of memory loading icon pack");
        icon_pack_free_contents(&tmp);
        jval_free(root);
        return 0;
    }

    for (size_t i = 0; i < vsyms->count; i++) {
        const JVal *so = vsyms->items[i];
        if (!so || so->type != JT_OBJ) {
            if (errbuf) snprintf(errbuf, errsz, "Symbol #%zu in pack '%s' is not an object", i, vid->sval);
            icon_pack_free_contents(&tmp);
            jval_free(root);
            return 0;
        }
        const JVal *sid = jobj_get(so, "id");
        const JVal *snm = jobj_get(so, "name");
        const JVal *sfp = jobj_get(so, "fill_path");
        const JVal *ssp = jobj_get(so, "stroke_path");

        if (!sid || sid->type != JT_STR || !is_valid_slug(sid->sval) || strcmp(sid->sval, "text") == 0) {
            if (errbuf) snprintf(errbuf, errsz, "Invalid symbol id at index %zu in pack '%s'", i, vid->sval);
            icon_pack_free_contents(&tmp);
            jval_free(root);
            return 0;
        }
        if (!snm || snm->type != JT_STR || !snm->sval || !snm->sval[0]) {
            if (errbuf) snprintf(errbuf, errsz, "Symbol '%s' missing name", sid->sval);
            icon_pack_free_contents(&tmp);
            jval_free(root);
            return 0;
        }
        const char *fp = (sfp && sfp->type == JT_STR && sfp->sval && sfp->sval[0]) ? sfp->sval : NULL;
        const char *sp = (ssp && ssp->type == JT_STR && ssp->sval && ssp->sval[0]) ? ssp->sval : NULL;
        if (!fp && !sp) {
            if (errbuf) snprintf(errbuf, errsz, "Symbol '%s' must define fill_path and/or stroke_path", sid->sval);
            icon_pack_free_contents(&tmp);
            jval_free(root);
            return 0;
        }

        SymbolDef *dst = &tmp.symbols[tmp.symbol_count++];
        dst->id              = io_dup_str(sid->sval);
        dst->name            = io_dup_str(snm->sval);
        dst->pack_id         = io_dup_str(tmp.id);
        dst->fill_path       = io_dup_str(fp);
        dst->stroke_path     = io_dup_str(sp);
        dst->default_stroke  = jget_dbl(so, "default_stroke", 6.0);
        if (dst->default_stroke <= 0.0) dst->default_stroke = 6.0;
        dst->default_outline = jget_int(so, "default_outline", 0) ? 1 : 0;
    }

    *out_pack = tmp;
    jval_free(root);
    return 1;
}

int icon_pack_write_json_file(const IconPack *pack, const char *path, char *errbuf, size_t errsz) {
    if (!pack || !path) return 0;
    FILE *f = fopen(path, "wb");
    if (!f) {
        if (errbuf) snprintf(errbuf, errsz, "Cannot write icon pack file: %s", path);
        return 0;
    }
    fputs("{\n", f);
    fputs("  \"format\": \"holocall_icon_pack_v1\",\n", f);
    fputs("  \"id\": ", f);          write_json_escaped(f, pack->id ? pack->id : "custom"); fputs(",\n", f);
    fputs("  \"name\": ", f);        write_json_escaped(f, pack->name ? pack->name : "Custom"); fputs(",\n", f);
    fputs("  \"description\": ", f); write_json_escaped(f, pack->description ? pack->description : ""); fputs(",\n", f);
    fputs("  \"author\": ", f);      write_json_escaped(f, pack->author ? pack->author : ""); fputs(",\n", f);
    fputs("  \"version\": ", f);     write_json_escaped(f, pack->version ? pack->version : "1.0"); fputs(",\n", f);
    fprintf(f, "  \"order\": %d,\n", pack->order);
    fputs("  \"symbols\": [\n", f);
    for (int i = 0; i < pack->symbol_count; i++) {
        const SymbolDef *s = &pack->symbols[i];
        fputs("    {\n", f);
        fputs("      \"id\": ", f);   write_json_escaped(f, s->id ? s->id : "");
        fputs(",\n      \"name\": ", f); write_json_escaped(f, s->name ? s->name : "");
        fputs(",\n      \"fill_path\": ", f);
        if (s->fill_path && s->fill_path[0]) write_json_escaped(f, s->fill_path);
        else fputs("null", f);
        fputs(",\n      \"stroke_path\": ", f);
        if (s->stroke_path && s->stroke_path[0]) write_json_escaped(f, s->stroke_path);
        else fputs("null", f);
        fprintf(f, ",\n      \"default_stroke\": %.4g,\n", s->default_stroke);
        fprintf(f, "      \"default_outline\": %s\n", s->default_outline ? "true" : "false");
        fprintf(f, "    }%s\n", (i + 1 < pack->symbol_count) ? "," : "");
    }
    fputs("  ]\n", f);
    fputs("}\n", f);
    fclose(f);
    return 1;
}
