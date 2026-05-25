#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <gtk/gtk.h>
#include <gtksourceview/gtksource.h>
#include "src/indexer.h"

// Copy of the variable type extraction logic for testing
char *test_extract_type_from_declaration(const char *line, const char *var_name) {
    if (!line || !var_name) {
        printf("  [extract] Invalid input\n");
        return NULL;
    }

    printf("  [extract] Searching for '%s' in line: '%s'\n", var_name, line);
    
    const char *pos = strstr(line, var_name);
    if (!pos) {
        printf("  [extract] Variable not found in line\n");
        return NULL;
    }

    int i = (int)(pos - line) - 1;
    while (i >= 0 && isspace(line[i])) i--;
    
    if (i < 0) {
        printf("  [extract] No type before variable\n");
        return NULL;
    }

    int end = i;
    while (i >= 0 && (isalnum(line[i]) || line[i] == '_' || line[i] == '.' || line[i] == '[' || line[i] == ']')) {
        i--;
    }
    
    int start = i + 1;
    if (start > end) {
        printf("  [extract] Invalid range\n");
        return NULL;
    }

    char *type_str = g_strndup(&line[start], end - start + 1);
    gchar *trimmed = g_strstrip(type_str);
    while (g_str_has_suffix(trimmed, "[]")) {
        trimmed[strlen(trimmed) - 2] = '\0';
    }
    
    printf("  [extract] Found type: '%s'\n", trimmed);
    return g_strdup(trimmed);
}

void test_variable_detection() {
    printf("=== Testing Variable Type Detection ===\n\n");

    // Test case 1: Calculator variable
    const char *line1 = "Calculator calc = new Calculator();";
    printf("Test 1: %s\n", line1);
    char *type1 = test_extract_type_from_declaration(line1, "calc");
    if (type1) {
        printf("  ✓ Type extracted: %s\n", type1);
        g_free(type1);
    }
    printf("\n");

    // Test case 2: PP class (static context)
    const char *line2 = "PP.";
    printf("Test 2: %s\n", line2);
    printf("  [Note] PP is a class name, not a variable declaration\n");
    printf("\n");

    // Test case 3: What the actual file has
    const char *line3 = "int cuenta = getFoo();";
    printf("Test 3: %s\n", line3);
    char *type3 = test_extract_type_from_declaration(line3, "cuenta");
    if (type3) {
        printf("  ✓ Type extracted: %s\n", type3);
        g_free(type3);
    }
    printf("\n");
}

void test_indexing() {
    printf("=== Testing Symbol Indexing ===\n\n");

    indexer_scan_directory(".");
    
    printf("Indexed symbols:\n");
    if (project_symbols) {
        for (guint i = 0; i < project_symbols->len; i++) {
            Symbol *s = g_ptr_array_index(project_symbols, i);
            printf("  [%s] %s (file: %s)\n", symbol_type_to_string(s->type), s->name, s->file_path);
        }
    }
    printf("\n");

    // Test PP class members
    printf("Members of PP class:\n");
    GPtrArray *pp_members = indexer_get_members("PP");
    if (pp_members && pp_members->len > 0) {
        for (guint i = 0; i < pp_members->len; i++) {
            Symbol *s = g_ptr_array_index(pp_members, i);
            printf("  ✓ %s (%s)\n", s->name, symbol_type_to_string(s->type));
        }
        g_ptr_array_free(pp_members, TRUE);
    } else {
        printf("  ✗ No members found\n");
    }
    printf("\n");

    // Test Calculator class members
    printf("Members of Calculator class:\n");
    GPtrArray *calc_members = indexer_get_members("Calculator");
    if (calc_members && calc_members->len > 0) {
        for (guint i = 0; i < calc_members->len; i++) {
            Symbol *s = g_ptr_array_index(calc_members, i);
            printf("  ✓ %s (%s)\n", s->name, symbol_type_to_string(s->type));
        }
        g_ptr_array_free(calc_members, TRUE);
    } else {
        printf("  ✗ No members found\n");
    }
}

int main(int argc, char *argv[]) {
    gtk_init();
    
    test_variable_detection();
    test_indexing();
    
    indexer_clear();
    return 0;
}
