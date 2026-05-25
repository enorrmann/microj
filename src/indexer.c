#include "indexer.h"
#include <tree_sitter/api.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

// Provided by vendor/tree-sitter-java/parser.c
extern const TSLanguage *tree_sitter_java(void);

GPtrArray *project_symbols = NULL;
GPtrArray *project_files   = NULL;

static void free_symbol(gpointer data) {
    Symbol *s = (Symbol *)data;
    g_free(s->name); g_free(s->file_path); g_free(s->signature);
    g_free(s->type_name); g_free(s->class_name);
    g_free(s);
}

void indexer_init(void) {
    if (!project_symbols) project_symbols = g_ptr_array_new_with_free_func(free_symbol);
    if (!project_files)   project_files   = g_ptr_array_new_with_free_func(g_free);
}

void indexer_clear(void) {
    if (project_symbols) g_ptr_array_set_size(project_symbols, 0);
    if (project_files)   g_ptr_array_set_size(project_files, 0);
}

static void remove_file_symbols(const char *path) {
    if (!project_symbols) return;
    for (int i = (int)project_symbols->len - 1; i >= 0; i--) {
        Symbol *s = g_ptr_array_index(project_symbols, i);
        if (strcmp(s->file_path, path) == 0)
            g_ptr_array_remove_index_fast(project_symbols, i);
    }
}

static void add_sym(const char *name, const char *file, int line,
                    SymbolType type, const char *sig,
                    const char *type_name, const char *class_name) {
    if (!name || !*name) return;
    // Deduplicate
    for (guint i = 0; i < project_symbols->len; i++) {
        Symbol *e = g_ptr_array_index(project_symbols, i);
        if (e->line == line && e->type == type &&
            strcmp(e->name, name) == 0 && strcmp(e->file_path, file) == 0)
            return;
    }
    Symbol *s     = g_new0(Symbol, 1);
    s->name       = g_strdup(name);
    s->file_path  = g_strdup(file);
    s->line       = line;
    s->type       = type;
    s->signature  = g_strdup(sig       ? sig       : name);
    s->type_name  = g_strdup(type_name ? type_name : "");
    s->class_name = g_strdup(class_name? class_name: "");
    g_ptr_array_add(project_symbols, s);
}

// Extract source text of a tree-sitter node
static char *node_src(TSNode n, const char *src) {
    return g_strndup(src + ts_node_start_byte(n),
                     ts_node_end_byte(n) - ts_node_start_byte(n));
}

static TSNode field(TSNode n, const char *f) {
    return ts_node_child_by_field_name(n, f, (uint32_t)strlen(f));
}

static char *sanitize_type(const char *raw) {
    if (!raw) return NULL;
    // Trim and collapse whitespace
    GString *s = g_string_new("");
    gboolean last_was_space = TRUE;
    for (int i = 0; raw[i] != '\0'; i++) {
        char c = raw[i];
        if (isspace(c)) {
            if (!last_was_space) {
                g_string_append_c(s, ' ');
                last_was_space = TRUE;
            }
        } else {
            g_string_append_c(s, c);
            last_was_space = FALSE;
        }
    }
    if (s->len > 0 && s->str[s->len - 1] == ' ') {
        g_string_truncate(s, s->len - 1);
    }
    char *res = g_string_free(s, FALSE);
    
    // Validate
    gboolean valid = TRUE;
    if (res[0] == '\0') valid = FALSE;
    for (int i = 0; res[i] != '\0'; i++) {
        char c = res[i];
        if (c == ';' || c == '=' || c == '(' || c == ')' || c == '{' || c == '}' || c == '/' || c == '*') {
            valid = FALSE;
            break;
        }
    }
    if (strstr(res, "new ") || strstr(res, "return ") || strstr(res, "class ")) {
        valid = FALSE;
    }
    // If not generic, it must not contain any space
    if (valid && strchr(res, '<') == NULL) {
        if (strchr(res, ' ') != NULL) {
            valid = FALSE;
        }
    }
    
    if (!valid) {
        g_free(res);
        return NULL;
    }
    return res;
}

// Recursive AST walker
static void walk(TSNode node, const char *src, const char *file,
                 const char *cur_class) {
    const char *t = ts_node_type(node);

    // ── Class / Interface / Enum ──────────────────────────────────────────
    if (!strcmp(t, "class_declaration") ||
        !strcmp(t, "interface_declaration") ||
        !strcmp(t, "enum_declaration")) {
        TSNode nm = field(node, "name");
        if (!ts_node_is_null(nm)) {
            char *cname = node_src(nm, src);
            int ln = (int)ts_node_start_point(node).row + 1;
            add_sym(cname, file, ln, SYMBOL_CLASS, cname, cname, NULL);
            // Walk body with this class as context
            TSNode body = field(node, "body");
            if (!ts_node_is_null(body)) {
                uint32_t n2 = ts_node_child_count(body);
                for (uint32_t i = 0; i < n2; i++)
                    walk(ts_node_child(body, i), src, file, cname);
            }
            g_free(cname);
            return;
        }
    }

    // ── Method ────────────────────────────────────────────────────────────
    if (!strcmp(t, "method_declaration")) {
        TSNode nm   = field(node, "name");
        TSNode tynd = field(node, "type");
        if (!ts_node_is_null(nm)) {
            char *mn = node_src(nm, src);
            char *rt = ts_node_is_null(tynd) ? g_strdup("void") : node_src(tynd, src);
            int ln   = (int)ts_node_start_point(node).row + 1;
            char sig[512]; g_snprintf(sig, sizeof sig, "%s %s()", rt, mn);
            add_sym(mn, file, ln, SYMBOL_METHOD, sig, rt, cur_class);
            g_free(mn); g_free(rt);
        }
        // Recurse into body for local vars
        uint32_t nc = ts_node_child_count(node);
        for (uint32_t i = 0; i < nc; i++)
            walk(ts_node_child(node, i), src, file, cur_class);
        return;
    }

    // ── Constructor ───────────────────────────────────────────────────────
    if (!strcmp(t, "constructor_declaration")) {
        TSNode nm = field(node, "name");
        if (!ts_node_is_null(nm)) {
            char *cn = node_src(nm, src);
            int ln   = (int)ts_node_start_point(node).row + 1;
            char sig[256]; g_snprintf(sig, sizeof sig, "%s()", cn);
            add_sym(cn, file, ln, SYMBOL_CONSTRUCTOR, sig, cn, cur_class);
            g_free(cn);
        }
        uint32_t nc = ts_node_child_count(node);
        for (uint32_t i = 0; i < nc; i++)
            walk(ts_node_child(node, i), src, file, cur_class);
        return;
    }

    // ── Field declaration (class-level) ───────────────────────────────────
    if (!strcmp(t, "field_declaration")) {
        TSNode tynd = field(node, "type");
        char *raw_ftype = ts_node_is_null(tynd) ? g_strdup("var") : node_src(tynd, src);
        char *ftype = sanitize_type(raw_ftype);
        g_free(raw_ftype);
        if (ftype) {
            uint32_t nc = ts_node_child_count(node);
            for (uint32_t i = 0; i < nc; i++) {
                TSNode ch = ts_node_child(node, i);
                if (!strcmp(ts_node_type(ch), "variable_declarator")) {
                    TSNode vn = field(ch, "name");
                    if (!ts_node_is_null(vn)) {
                        char *n2 = node_src(vn, src);
                        int ln   = (int)ts_node_start_point(ch).row + 1;
                        char sig[256]; g_snprintf(sig, sizeof sig, "%s %s", ftype, n2);
                        add_sym(n2, file, ln, SYMBOL_FIELD, sig, ftype, cur_class);
                        g_free(n2);
                    }
                }
            }
            g_free(ftype);
        }
        return;
    }

    // ── Local variable declaration ─────────────────────────────────────────
    if (!strcmp(t, "local_variable_declaration")) {
        TSNode tynd = field(node, "type");
        char *raw_vtype = ts_node_is_null(tynd) ? g_strdup("var") : node_src(tynd, src);
        char *vtype = sanitize_type(raw_vtype);
        g_free(raw_vtype);
        if (vtype) {
            uint32_t nc = ts_node_child_count(node);
            for (uint32_t i = 0; i < nc; i++) {
                TSNode ch = ts_node_child(node, i);
                if (!strcmp(ts_node_type(ch), "variable_declarator")) {
                    TSNode vn = field(ch, "name");
                    if (!ts_node_is_null(vn)) {
                        char *n2 = node_src(vn, src);
                        int ln   = (int)ts_node_start_point(ch).row + 1;
                        char sig[256]; g_snprintf(sig, sizeof sig, "%s %s", vtype, n2);
                        add_sym(n2, file, ln, SYMBOL_VARIABLE, sig, vtype, cur_class);
                        g_free(n2);
                    }
                }
            }
            g_free(vtype);
        }
        return;
    }

    // ── Default: recurse ──────────────────────────────────────────────────
    uint32_t nc = ts_node_child_count(node);
    for (uint32_t i = 0; i < nc; i++)
        walk(ts_node_child(node, i), src, file, cur_class);
}

void indexer_index_file(const char *file_path) {
    if (!file_path) return;
    indexer_init();
    remove_file_symbols(file_path);

    gchar *src = NULL; gsize len = 0;
    if (!g_file_get_contents(file_path, &src, &len, NULL)) return;

    TSParser *parser = ts_parser_new();
    ts_parser_set_language(parser, tree_sitter_java());
    TSTree *tree = ts_parser_parse_string(parser, NULL, src, (uint32_t)len);
    walk(ts_tree_root_node(tree), src, file_path, NULL);
    ts_tree_delete(tree);
    ts_parser_delete(parser);
    g_free(src);
}

static void scan_dir(const char *dir_path) {
    GDir *dir = g_dir_open(dir_path, 0, NULL);
    if (!dir) return;
    const char *name;
    while ((name = g_dir_read_name(dir))) {
        if (name[0] == '.') continue;
        if (!strcmp(name,"build")||!strcmp(name,"target")||
            !strcmp(name,"out")||!strcmp(name,"vendor")) continue;
        char *full = g_build_filename(dir_path, name, NULL);
        if (g_file_test(full, G_FILE_TEST_IS_DIR))
            scan_dir(full);
        else if (g_str_has_suffix(name, ".java")) {
            g_ptr_array_add(project_files, g_strdup(full));
            indexer_index_file(full);
        }
        g_free(full);
    }
    g_dir_close(dir);
}

void indexer_scan_directory(const char *dir_path) {
    indexer_init(); indexer_clear();
    scan_dir(dir_path);
    g_print("Indexing complete. Found %u Java files and %u symbols.\n",
            project_files->len, project_symbols->len);
}

Symbol *indexer_lookup_definition(const char *name, const char *cur_file) {
    if (!project_symbols || !name || !*name) return NULL;
    Symbol *best = NULL;
    for (guint i = 0; i < project_symbols->len; i++) {
        Symbol *s = g_ptr_array_index(project_symbols, i);
        if (strcmp(s->name, name) == 0) {
            if (cur_file && strcmp(s->file_path, cur_file) == 0) return s;
            best = s;
        }
    }
    return best;
}

// Return all methods/fields of a given class name
GPtrArray *indexer_get_members(const char *class_name) {
    GPtrArray *r = g_ptr_array_new();
    if (!project_symbols || !class_name) return r;
    for (guint i = 0; i < project_symbols->len; i++) {
        Symbol *s = g_ptr_array_index(project_symbols, i);
        if (s->class_name && !strcmp(s->class_name, class_name) &&
            (s->type == SYMBOL_METHOD || s->type == SYMBOL_FIELD)) {
            // Deduplicate members by name
            gboolean dup = FALSE;
            for (guint j = 0; j < r->len; j++) {
                Symbol *existing = g_ptr_array_index(r, j);
                if (strcmp(existing->name, s->name) == 0) {
                    dup = TRUE;
                    break;
                }
            }
            if (!dup) {
                g_ptr_array_add(r, s);
            }
        }
    }
    return r;
}

gboolean indexer_is_class_name(const char *name) {
    if (!project_symbols || !name || !*name) return FALSE;
    for (guint i = 0; i < project_symbols->len; i++) {
        Symbol *s = g_ptr_array_index(project_symbols, i);
        if (s->type == SYMBOL_CLASS && strcmp(s->name, name) == 0) {
            return TRUE;
        }
    }
    return FALSE;
}

const char *symbol_type_to_string(SymbolType type) {
    switch (type) {
        case SYMBOL_CLASS:       return "Class";
        case SYMBOL_METHOD:      return "Method";
        case SYMBOL_VARIABLE:    return "Variable";
        case SYMBOL_FIELD:       return "Field";
        case SYMBOL_CONSTRUCTOR: return "Constructor";
        case SYMBOL_KEYWORD:     return "Keyword";
        default:                 return "Unknown";
    }
}
