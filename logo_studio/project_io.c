#include "project_io.h"
#include "symbols.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_JSON_DEPTH   64
#define MAX_PACK_SYMBOLS 1024

/* ============================================================================
 * Hardened self-contained JSON DOM parser
 * - Enforces MAX_JSON_DEPTH (blocks stack overflow)
 * - Strict RFC 8259 numeric syntax + !isfinite() guard (blocks -nan / -inf)
 * - Full UTF-8 encoding of \uXXXX escapes including UTF-16 surrogate pairs
 * - Checked allocations everywhere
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

static int parse_hex4(const char **p, unsigned int *out) {
    unsigned int code = 0;
    for (int i = 0; i < 4; i++) {
        unsigned char h = (unsigned char)**p;
        if (!isxdigit(h)) return 0;
        (*p)++;
        code <<= 4;
        if (h >= '0' && h <= '9') code |= (unsigned int)(h - '0');
        else if (h >= 'a' && h <= 'f') code |= (unsigned int)(10 + h - 'a');
        else code |= (unsigned int)(10 + h - 'A');
    }
    *out = code;
    return 1;
}

static int buf_append_utf8(char **buf, size_t *len, size_t *cap, uint32_t cp) {
    char tmp[4];
    size_t n = 0;
    if (cp <= 0x7F) {
        tmp[0] = (char)cp;
        n = 1;
    } else if (cp <= 0x7FF) {
        tmp[0] = (char)(0xC0 | (cp >> 6));
        tmp[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp <= 0xFFFF) {
        tmp[0] = (char)(0xE0 | (cp >> 12));
        tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else if (cp <= 0x10FFFF) {
        tmp[0] = (char)(0xF0 | (cp >> 18));
        tmp[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    } else {
        tmp[0] = '?';
        n = 1;
    }
    if (*len + n + 1 >= *cap) {
        size_t ncap = *cap * 2;
        while (ncap < *len + n + 2) {
            if (ncap > SIZE_MAX / 2) return 0;
            ncap *= 2;
        }
        char *nb = (char *)realloc(*buf, ncap);
        if (!nb) return 0;
        *buf = nb;
        *cap = ncap;
    }
    memcpy(*buf + *len, tmp, n);
    *len += n;
    return 1;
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
                    if (!parse_hex4(p, &code)) { free(buf); return NULL; }
                    uint32_t cp = code;
                    if (code >= 0xD800 && code <= 0xDBFF && (*p)[0] == '\\' && (*p)[1] == 'u') {
                        const char *saved = *p;
                        *p += 2;
                        unsigned int low = 0;
                        if (parse_hex4(p, &low) && low >= 0xDC00 && low <= 0xDFFF) {
                            cp = 0x10000u + (((code - 0xD800u) << 10) | (low - 0xDC00u));
                        } else {
                            *p = saved;
                        }
                    }
                    if (!buf_append_utf8(&buf, &len, &cap, cp)) { free(buf); return NULL; }
                    continue;
                }
                default: free(buf); return NULL;
            }
        }
        if (len + 2 >= cap) {
            if (cap > SIZE_MAX / 2) { free(buf); return NULL; }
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

static JVal *jparse_value(const char **p, int depth);

static JVal *jparse_array(const char **p, int depth) {
    if (depth >= MAX_JSON_DEPTH) return NULL;
    (*p)++; /* '[' */
    JVal *arr = jval_new(JT_ARR);
    if (!arr) return NULL;
    size_t cap = 8;
    jskip(p);
    if (**p == ']') { (*p)++; return arr; }

    arr->items = (JVal **)malloc(cap * sizeof(JVal *));
    if (!arr->items) { jval_free(arr); return NULL; }
    while (**p) {
        JVal *elem = jparse_value(p, depth + 1);
        if (!elem) { jval_free(arr); return NULL; }
        if (arr->count >= cap) {
            if (cap > SIZE_MAX / 2 / sizeof(JVal *)) { jval_free(elem); jval_free(arr); return NULL; }
            size_t ncap = cap * 2;
            JVal **ni = (JVal **)realloc(arr->items, ncap * sizeof(JVal *));
            if (!ni) { jval_free(elem); jval_free(arr); return NULL; }
            arr->items = ni;
            cap = ncap;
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

static JVal *jparse_object(const char **p, int depth) {
    if (depth >= MAX_JSON_DEPTH) return NULL;
    (*p)++; /* '{' */
    JVal *obj = jval_new(JT_OBJ);
    if (!obj) return NULL;
    size_t cap = 16;
    jskip(p);
    if (**p == '}') { (*p)++; return obj; }

    obj->pairs = (JPair *)malloc(cap * sizeof(JPair));
    if (!obj->pairs) { jval_free(obj); return NULL; }
    while (**p) {
        char *key = jparse_string_raw(p);
        if (!key) { jval_free(obj); return NULL; }
        jskip(p);
        if (**p != ':') { free(key); jval_free(obj); return NULL; }
        (*p)++;
        JVal *val = jparse_value(p, depth + 1);
        if (!val) { free(key); jval_free(obj); return NULL; }
        if (obj->pcount >= cap) {
            if (cap > SIZE_MAX / 2 / sizeof(JPair)) {
                free(key); jval_free(val); jval_free(obj); return NULL;
            }
            size_t ncap = cap * 2;
            JPair *np = (JPair *)realloc(obj->pairs, ncap * sizeof(JPair));
            if (!np) { free(key); jval_free(val); jval_free(obj); return NULL; }
            obj->pairs = np;
            cap = ncap;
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

static JVal *jparse_number(const char **p) {
    /* Strict RFC 8259 number grammar (blocks -nan, -inf, 0x...) */
    const char *s = *p;
    if (*s == '-') s++;
    if (!isdigit((unsigned char)*s)) return NULL;
    if (*s == '0') {
        s++;
    } else {
        while (isdigit((unsigned char)*s)) s++;
    }
    if (*s == '.') {
        s++;
        if (!isdigit((unsigned char)*s)) return NULL;
        while (isdigit((unsigned char)*s)) s++;
    }
    if (*s == 'e' || *s == 'E') {
        s++;
        if (*s == '+' || *s == '-') s++;
        if (!isdigit((unsigned char)*s)) return NULL;
        while (isdigit((unsigned char)*s)) s++;
    }
    char *end = NULL;
    double num = strtod(*p, &end);
    if (end != s || !isfinite(num)) return NULL;
    *p = s;
    JVal *v = jval_new(JT_NUM);
    if (!v) return NULL;
    v->nval = num;
    return v;
}

static JVal *jparse_value(const char **p, int depth) {
    if (depth >= MAX_JSON_DEPTH) return NULL;
    jskip(p);
    if (!**p) return NULL;
    char c = **p;
    if (c == '{') return jparse_object(p, depth);
    if (c == '[') return jparse_array(p, depth);
    if (c == '"') {
        char *s = jparse_string_raw(p);
        if (!s) return NULL;
        JVal *v = jval_new(JT_STR);
        if (!v) { free(s); return NULL; }
        v->sval = s;
        return v;
    }
    if (strncmp(*p, "true", 4) == 0 && !isalnum((unsigned char)(*p)[4])) {
        *p += 4;
        JVal *v = jval_new(JT_BOOL);
        if (v) v->bval = 1;
        return v;
    }
    if (strncmp(*p, "false", 5) == 0 && !isalnum((unsigned char)(*p)[5])) {
        *p += 5;
        JVal *v = jval_new(JT_BOOL);
        if (v) v->bval = 0;
        return v;
    }
    if (strncmp(*p, "null", 4) == 0 && !isalnum((unsigned char)(*p)[4])) {
        *p += 4;
        return jval_new(JT_NULL);
    }
    if (c == '-' || isdigit((unsigned char)c)) {
        return jparse_number(p);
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
    if (v->type == JT_NUM && isfinite(v->nval)) {
        if (v->nval > 2147483647.0) return 2147483647;
        if (v->nval < -2147483648.0) return -2147483647 - 1;
        return (int)v->nval;
    }
    if (v->type == JT_BOOL) return v->bval ? 1 : 0;
    return fallback;
}

static double jget_dbl(const JVal *obj, const char *key, double fallback) {
    const JVal *v = jobj_get(obj, key);
    if (v && v->type == JT_NUM && isfinite(v->nval)) return v->nval;
    return fallback;
}

static char *read_entire_file(const char *path) {
    /* Use g_fopen for cross-platform UTF-8 paths on Windows & Linux */
    FILE *f = g_fopen(path, "rb");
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

static void gstr_append_json_escaped(GString *gs, const char *s) {
    g_string_append_c(gs, '"');
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        switch (c) {
            case '"':  g_string_append(gs, "\\\""); break;
            case '\\': g_string_append(gs, "\\\\"); break;
            case '\n': g_string_append(gs, "\\n");  break;
            case '\r': g_string_append(gs, "\\r");  break;
            case '\t': g_string_append(gs, "\\t");  break;
            default:
                if (c < 0x20) g_string_append_printf(gs, "\\u%04x", c);
                else g_string_append_c(gs, (char)c);
                break;
        }
    }
    g_string_append_c(gs, '"');
}

static int atomic_write_gstring(const char *path, GString *gs, char *errbuf, size_t errsz) {
    GError *gerr = NULL;
    gboolean ok = g_file_set_contents(path, gs->str, (gssize)gs->len, &gerr);
    if (!ok) {
        if (errbuf) {
            snprintf(errbuf, errsz, "Cannot write file '%s': %s",
                     path, gerr ? gerr->message : "unknown error");
        }
        if (gerr) g_error_free(gerr);
        return 0;
    }
    return 1;
}

/* ============================================================================
 * HoloConfig preset JSON I/O (18 keys shared with holocall.py & studio.html)
 * ========================================================================== */

static void append_holo_fields(GString *gs, const HoloConfig *c, const char *ind) {
    g_string_append_printf(gs, "%s\"layout\": ", ind);
    gstr_append_json_escaped(gs, c->layout == LAYOUT_PFP ? "pfp" : "call");
    g_string_append_printf(gs, ",\n%s\"name\": ", ind);    gstr_append_json_escaped(gs, c->name);
    g_string_append_printf(gs, ",\n%s\"header\": ", ind);  gstr_append_json_escaped(gs, c->header);
    g_string_append_printf(gs, ",\n%s\"footer\": ", ind);  gstr_append_json_escaped(gs, c->footer);
    g_string_append_printf(gs, ",\n%s\"signal\": %d", ind, c->signal);
    g_string_append_printf(gs, ",\n%s\"color\": ", ind);   gstr_append_json_escaped(gs, c->color);
    g_string_append_printf(gs, ",\n%s\"accent\": ", ind);  gstr_append_json_escaped(gs, c->accent);
    g_string_append_printf(gs, ",\n%s\"fit\": ", ind);
    gstr_append_json_escaped(gs, c->fit == FIT_COVER ? "cover" : "contain");
    g_string_append_printf(gs, ",\n%s\"contrast\": %.4g", ind, c->contrast);
    g_string_append_printf(gs, ",\n%s\"glow\": %.4g", ind, c->glow);
    g_string_append_printf(gs, ",\n%s\"chroma\": %.4g", ind, c->chroma);
    g_string_append_printf(gs, ",\n%s\"glitch\": %d", ind, c->glitch);
    g_string_append_printf(gs, ",\n%s\"bands\": %d", ind, c->bands);
    g_string_append_printf(gs, ",\n%s\"noise\": %.4g", ind, c->noise);
    g_string_append_printf(gs, ",\n%s\"seed\": %d", ind, c->seed);
    g_string_append_printf(gs, ",\n%s\"size\": %d", ind, c->size);
    g_string_append_printf(gs, ",\n%s\"gif_size\": %d", ind, c->gif_size);
    g_string_append_printf(gs, ",\n%s\"fps\": %d\n", ind, c->fps);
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

    /* Security (H-4 / M-7): enforce strict canonical bounds on all fields */
    holo_config_clamp(c);
}

int holo_preset_save_json(const HoloConfig *cfg, const char *path, char *errbuf, size_t errsz) {
    if (!cfg || !path) return 0;
    GString *gs = g_string_sized_new(1024);
    g_string_append(gs, "{\n");
    append_holo_fields(gs, cfg, "  ");
    g_string_append(gs, "}\n");
    int ok = atomic_write_gstring(path, gs, errbuf, errsz);
    g_string_free(gs, TRUE);
    return ok;
}

int holo_preset_load_json(HoloConfig *cfg, const char *path, char *errbuf, size_t errsz) {
    char *txt = read_entire_file(path);
    if (!txt) {
        if (errbuf) snprintf(errbuf, errsz, "Cannot read preset file: %s", path);
        return 0;
    }
    const char *p = txt;
    JVal *root = jparse_value(&p, 0);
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
    if (!proj || !path) return 0;
    GString *gs = g_string_sized_new(4096);
    g_string_append(gs, "{\n");
    g_string_append(gs, "  \"format\": \"holocall_logo_project_v1\",\n");
    g_string_append(gs, "  \"title\": "); gstr_append_json_escaped(gs, proj->title); g_string_append(gs, ",\n");
    g_string_append_printf(gs, "  \"canvas_w\": %d,\n", proj->canvas_w > 0 ? proj->canvas_w : LOGO_CANVAS_SIZE);
    g_string_append_printf(gs, "  \"canvas_h\": %d,\n", proj->canvas_h > 0 ? proj->canvas_h : LOGO_CANVAS_SIZE);
    g_string_append(gs, "  \"bg_color\": "); gstr_append_json_escaped(gs, proj->bg_color); g_string_append(gs, ",\n");

    g_string_append(gs, "  \"layers\": [\n");
    for (int i = 0; i < proj->layer_count; i++) {
        const Layer *l = &proj->layers[i];
        const char *st = (l->style == STYLE_OUTLINE) ? "outline"
                       : (l->style == STYLE_BOTH)    ? "both" : "fill";
        g_string_append(gs, "    {\n");
        g_string_append(gs, "      \"symbol_id\": ");    gstr_append_json_escaped(gs, l->symbol_id);
        g_string_append(gs, ",\n      \"name\": ");      gstr_append_json_escaped(gs, l->name);
        g_string_append(gs, ",\n      \"text\": ");      gstr_append_json_escaped(gs, l->text);
        g_string_append_printf(gs, ",\n      \"x\": %.2f,\n      \"y\": %.2f,\n      \"sx\": %.2f,\n      \"sy\": %.2f",
                               l->x, l->y, l->sx, l->sy);
        g_string_append_printf(gs, ",\n      \"angle\": %.2f,\n      \"flip_h\": %s,\n      \"flip_v\": %s",
                               l->angle, l->flip_h ? "true" : "false", l->flip_v ? "true" : "false");
        g_string_append(gs, ",\n      \"style\": ");        gstr_append_json_escaped(gs, st);
        g_string_append(gs, ",\n      \"color\": ");        gstr_append_json_escaped(gs, l->color);
        g_string_append(gs, ",\n      \"stroke_color\": "); gstr_append_json_escaped(gs, l->stroke_color);
        g_string_append_printf(gs, ",\n      \"stroke_width\": %.2f,\n      \"opacity\": %.3f",
                               l->stroke_width, l->opacity);
        g_string_append_printf(gs, ",\n      \"visible\": %s,\n      \"locked\": %s\n",
                               l->visible ? "true" : "false", l->locked ? "true" : "false");
        g_string_append_printf(gs, "    }%s\n", (i + 1 < proj->layer_count) ? "," : "");
    }
    g_string_append(gs, "  ],\n");

    g_string_append(gs, "  \"holo\": {\n");
    append_holo_fields(gs, &proj->holo, "    ");
    g_string_append(gs, "  }\n");
    g_string_append(gs, "}\n");

    int ok = atomic_write_gstring(path, gs, errbuf, errsz);
    g_string_free(gs, TRUE);
    return ok;
}

static double clamp_layer_dbl(double v, double lo, double hi, double fallback) {
    if (!isfinite(v)) return fallback;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

int project_load_json(LogoProject *proj, const char *path, char *errbuf, size_t errsz) {
    if (!proj || !path) return 0;
    char *txt = read_entire_file(path);
    if (!txt) {
        if (errbuf) snprintf(errbuf, errsz, "Cannot read project file: %s", path);
        return 0;
    }
    const char *p = txt;
    JVal *root = jparse_value(&p, 0);
    free(txt);
    if (!root || root->type != JT_OBJ) {
        jval_free(root);
        if (errbuf) snprintf(errbuf, errsz, "Invalid project JSON: %s", path);
        return 0;
    }

    /* Heap-allocate temporary LogoProject (~50KB) to keep stack usage tiny */
    LogoProject *tmp = (LogoProject *)malloc(sizeof(LogoProject));
    if (!tmp) {
        jval_free(root);
        if (errbuf) snprintf(errbuf, errsz, "Out of memory loading project");
        return 0;
    }
    logo_project_init_empty(tmp);
    jget_str(root, "title", tmp->title, sizeof(tmp->title));
    tmp->canvas_w = jget_int(root, "canvas_w", LOGO_CANVAS_SIZE);
    tmp->canvas_h = jget_int(root, "canvas_h", LOGO_CANVAS_SIZE);
    if (tmp->canvas_w < 64 || tmp->canvas_w > 4096) tmp->canvas_w = LOGO_CANVAS_SIZE;
    if (tmp->canvas_h < 64 || tmp->canvas_h > 4096) tmp->canvas_h = LOGO_CANVAS_SIZE;

    /* Security (H-1): strictly validate bg_color as hex RGB */
    char bg_raw[32] = "";
    jget_str(root, "bg_color", bg_raw, sizeof(bg_raw));
    double br, bg, bb;
    if (bg_raw[0] && parse_hex_rgb(bg_raw, &br, &bg, &bb)) {
        format_hex_rgb(br, bg, bb, tmp->bg_color);
    } else {
        tmp->bg_color[0] = '\0';
    }

    const JVal *layers = jobj_get(root, "layers");
    if (layers && layers->type == JT_ARR) {
        if (layers->count > MAX_LAYERS) {
            fprintf(stderr, "warning: project '%s' has %zu layers; truncating to %d\n",
                    path, layers->count, MAX_LAYERS);
        }
        for (size_t i = 0; i < layers->count && tmp->layer_count < MAX_LAYERS; i++) {
            const JVal *lo = layers->items[i];
            if (!lo || lo->type != JT_OBJ) continue;
            Layer *l = &tmp->layers[tmp->layer_count++];
            layer_init_default(l, "common_square", "Layer");
            jget_str(lo, "symbol_id", l->symbol_id, sizeof(l->symbol_id));
            jget_str(lo, "name", l->name, sizeof(l->name));
            jget_str(lo, "text", l->text, sizeof(l->text));
            l->x = clamp_layer_dbl(jget_dbl(lo, "x", l->x), -2048.0, 2560.0, l->x);
            l->y = clamp_layer_dbl(jget_dbl(lo, "y", l->y), -2048.0, 2560.0, l->y);
            l->sx = clamp_layer_dbl(jget_dbl(lo, "sx", l->sx), 4.0, 2048.0, l->sx);
            l->sy = clamp_layer_dbl(jget_dbl(lo, "sy", l->sy), 4.0, 2048.0, l->sy);
            l->angle = clamp_layer_dbl(jget_dbl(lo, "angle", l->angle), -3600.0, 3600.0, 0.0);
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

            l->stroke_width = clamp_layer_dbl(jget_dbl(lo, "stroke_width", l->stroke_width), 0.5, 100.0, 6.0);
            l->opacity = clamp_layer_dbl(jget_dbl(lo, "opacity", l->opacity), 0.0, 1.0, 1.0);
            l->visible = jget_int(lo, "visible", 1) ? 1 : 0;
            l->locked = jget_int(lo, "locked", 0) ? 1 : 0;
        }
    }

    const JVal *holo = jobj_get(root, "holo");
    if (holo && holo->type == JT_OBJ) {
        apply_holo_json(&tmp->holo, holo);
    }

    tmp->selected = tmp->layer_count > 0 ? tmp->layer_count - 1 : -1;
    *proj = *tmp;
    free(tmp);
    jval_free(root);
    return 1;
}

/* ============================================================================
 * Modular Icon Pack JSON I/O (.holopack.json) with Provenance & SVG Validation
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
    JVal *root = jparse_value(&p, 0);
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
    if (vsyms->count > MAX_PACK_SYMBOLS) {
        if (errbuf) snprintf(errbuf, errsz, "Icon pack '%s' exceeds maximum %d symbols",
                             vid->sval, MAX_PACK_SYMBOLS);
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
    const JVal *vl  = jobj_get(root, "license");
    const JVal *vu  = jobj_get(root, "source_url");
    tmp.description = io_dup_str((vd && vd->type == JT_STR && vd->sval) ? vd->sval : "");
    tmp.author      = io_dup_str((va && va->type == JT_STR && va->sval) ? va->sval : "");
    tmp.version     = io_dup_str((vv && vv->type == JT_STR && vv->sval) ? vv->sval : "1.0");
    tmp.license     = io_dup_str((vl && vl->type == JT_STR && vl->sval) ? vl->sval : "");
    tmp.source_url  = io_dup_str((vu && vu->type == JT_STR && vu->sval) ? vu->sval : "");
    tmp.source_path = io_dup_str(path);
    tmp.order       = jget_int(root, "order", 100);
    tmp.builtin     = 0;
    tmp.enabled     = 1;

    /* Parse optional pack-level default_origin (backward compatible: omitted/null -> unknown) */
    tmp.default_origin = ORIGIN_UNKNOWN;
    const JVal *vdo = jobj_get(root, "default_origin");
    if (vdo && vdo->type != JT_NULL) {
        if (vdo->type != JT_STR || !vdo->sval || !symbol_origin_parse(vdo->sval, &tmp.default_origin)) {
            if (errbuf) {
                snprintf(errbuf, errsz,
                         "Invalid default_origin in pack '%s' (expected 'human', 'ai', or 'unknown')",
                         vid->sval);
            }
            icon_pack_free_contents(&tmp);
            jval_free(root);
            return 0;
        }
    }

    if (!tmp.id || !tmp.name || !tmp.description || !tmp.author ||
        !tmp.version || !tmp.license || !tmp.source_url || !tmp.source_path) {
        if (errbuf) snprintf(errbuf, errsz, "Out of memory loading icon pack metadata");
        icon_pack_free_contents(&tmp);
        jval_free(root);
        return 0;
    }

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

        /* Security (H-1): strictly allowlist SVG path characters to prevent SVG/XML injection */
        if ((fp && !svg_path_is_safe(fp)) || (sp && !svg_path_is_safe(sp))) {
            if (errbuf) {
                snprintf(errbuf, errsz,
                         "Symbol '%s' contains disallowed characters in SVG path",
                         sid->sval);
            }
            icon_pack_free_contents(&tmp);
            jval_free(root);
            return 0;
        }

        /* Per-symbol provenance origin (inherits pack default_origin if omitted/null) */
        SymbolOrigin sym_origin = tmp.default_origin;
        const JVal *sorg = jobj_get(so, "origin");
        if (sorg && sorg->type != JT_NULL) {
            if (sorg->type != JT_STR || !sorg->sval || !symbol_origin_parse(sorg->sval, &sym_origin)) {
                if (errbuf) {
                    snprintf(errbuf, errsz,
                             "Invalid origin for symbol '%s' (expected 'human', 'ai', or 'unknown')",
                             sid->sval);
                }
                icon_pack_free_contents(&tmp);
                jval_free(root);
                return 0;
            }
        }

        SymbolDef *dst = &tmp.symbols[tmp.symbol_count++];
        dst->id              = io_dup_str(sid->sval);
        dst->name            = io_dup_str(snm->sval);
        dst->pack_id         = io_dup_str(tmp.id);
        dst->fill_path       = io_dup_str(fp);
        dst->stroke_path     = io_dup_str(sp);
        dst->default_stroke  = clamp_layer_dbl(jget_dbl(so, "default_stroke", 6.0), 0.5, 100.0, 6.0);
        dst->default_outline = jget_int(so, "default_outline", 0) ? 1 : 0;
        dst->origin          = sym_origin;

        if (!dst->id || !dst->name || !dst->pack_id ||
            (fp && !dst->fill_path) || (sp && !dst->stroke_path)) {
            if (errbuf) snprintf(errbuf, errsz, "Out of memory loading symbol '%s'", sid->sval);
            icon_pack_free_contents(&tmp);
            jval_free(root);
            return 0;
        }
    }

    *out_pack = tmp;
    jval_free(root);
    return 1;
}

int icon_pack_write_json_file(const IconPack *pack, const char *path, char *errbuf, size_t errsz) {
    if (!pack || !path) return 0;
    GString *gs = g_string_sized_new(8192);
    g_string_append(gs, "{\n");
    g_string_append(gs, "  \"format\": \"holocall_icon_pack_v1\",\n");
    g_string_append(gs, "  \"id\": ");             gstr_append_json_escaped(gs, pack->id ? pack->id : "custom"); g_string_append(gs, ",\n");
    g_string_append(gs, "  \"name\": ");           gstr_append_json_escaped(gs, pack->name ? pack->name : "Custom"); g_string_append(gs, ",\n");
    g_string_append(gs, "  \"description\": ");    gstr_append_json_escaped(gs, pack->description ? pack->description : ""); g_string_append(gs, ",\n");
    g_string_append(gs, "  \"author\": ");         gstr_append_json_escaped(gs, pack->author ? pack->author : ""); g_string_append(gs, ",\n");
    g_string_append(gs, "  \"version\": ");        gstr_append_json_escaped(gs, pack->version ? pack->version : "1.0"); g_string_append(gs, ",\n");
    g_string_append_printf(gs, "  \"order\": %d,\n", pack->order);
    g_string_append(gs, "  \"default_origin\": "); gstr_append_json_escaped(gs, symbol_origin_to_str(pack->default_origin)); g_string_append(gs, ",\n");
    g_string_append(gs, "  \"license\": ");        gstr_append_json_escaped(gs, pack->license ? pack->license : ""); g_string_append(gs, ",\n");
    g_string_append(gs, "  \"source_url\": ");     gstr_append_json_escaped(gs, pack->source_url ? pack->source_url : ""); g_string_append(gs, ",\n");
    g_string_append(gs, "  \"symbols\": [\n");
    for (int i = 0; i < pack->symbol_count; i++) {
        const SymbolDef *s = &pack->symbols[i];
        g_string_append(gs, "    {\n");
        g_string_append(gs, "      \"id\": ");   gstr_append_json_escaped(gs, s->id ? s->id : "");
        g_string_append(gs, ",\n      \"name\": "); gstr_append_json_escaped(gs, s->name ? s->name : "");
        g_string_append(gs, ",\n      \"fill_path\": ");
        if (s->fill_path && s->fill_path[0]) gstr_append_json_escaped(gs, s->fill_path);
        else g_string_append(gs, "null");
        g_string_append(gs, ",\n      \"stroke_path\": ");
        if (s->stroke_path && s->stroke_path[0]) gstr_append_json_escaped(gs, s->stroke_path);
        else g_string_append(gs, "null");
        g_string_append_printf(gs, ",\n      \"default_stroke\": %.4g,\n", s->default_stroke);
        g_string_append_printf(gs, "      \"default_outline\": %s,\n", s->default_outline ? "true" : "false");
        g_string_append(gs, "      \"origin\": "); gstr_append_json_escaped(gs, symbol_origin_to_str(s->origin));
        g_string_append_printf(gs, "\n    }%s\n", (i + 1 < pack->symbol_count) ? "," : "");
    }
    g_string_append(gs, "  ]\n");
    g_string_append(gs, "}\n");

    int ok = atomic_write_gstring(path, gs, errbuf, errsz);
    g_string_free(gs, TRUE);
    return ok;
}
