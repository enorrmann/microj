#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <gtk/gtk.h>
#include <gtksourceview/gtksource.h>
#include "src/indexer.h"

typedef struct {
    const char *test_name;
    const char *variable;
    const char *expected_type;
    int expected_members;
    gboolean should_pass;
} TestCase;

// Helper to extract type from a declaration line
char *extract_type_from_line(const char *line, const char *var_name) {
    if (!line || !var_name) return NULL;

    const char *pos = strstr(line, var_name);
    if (!pos) return NULL;

    int i = (int)(pos - line) - 1;
    while (i >= 0 && isspace(line[i])) i--;
    
    if (i < 0) return NULL;

    int end = i;
    while (i >= 0 && (isalnum(line[i]) || line[i] == '_' || line[i] == '.')) {
        i--;
    }
    
    int start = i + 1;
    if (start > end) return NULL;

    char *type_str = g_strndup(&line[start], end - start + 1);
    gchar *trimmed = g_strstrip(type_str);
    return g_strdup(trimmed);
}

void run_test(TestCase *test) {
    printf("\n[TEST] %s\n", test->test_name);
    printf("  Variable: %s, Expected type: %s\n", test->variable, test->expected_type);
    
    // Get members of the expected type
    GPtrArray *members = indexer_get_members(test->expected_type);
    int member_count = members ? (int)members->len : 0;
    
    printf("  Found %d members (expected: %d)\n", member_count, test->expected_members);
    
    if (member_count > 0) {
        printf("  Members:\n");
        for (guint i = 0; i < members->len; i++) {
            Symbol *s = g_ptr_array_index(members, i);
            printf("    ✓ %s (%s)\n", s->name, symbol_type_to_string(s->type));
        }
    }
    
    // Validate test
    if (member_count == test->expected_members) {
        printf("  ✅ PASS\n");
        test->should_pass = TRUE;
    } else {
        printf("  ❌ FAIL (Expected %d members, got %d)\n", test->expected_members, member_count);
        test->should_pass = FALSE;
    }
    
    if (members) g_ptr_array_free(members, TRUE);
}

int main(int argc, char *argv[]) {
    gtk_init();
    
    printf("=== AUTOCOMPLETE TEST SUITE ===\n");
    printf("Loading symbols from workspace...\n");
    
    indexer_scan_directory(".");
    
    printf("✓ Indexed %d files with %d symbols\n\n", 
           project_files ? (int)project_files->len : 0,
           project_symbols ? (int)project_symbols->len : 0);
    
    // Define test cases
    TestCase tests[] = {
        {
            .test_name = "Calculator variable with instance methods",
            .variable = "calc",
            .expected_type = "Calculator",
            .expected_members = 5  // add, subtract, getResult, clear, result
        },
        {
            .test_name = "PP class with static/instance methods",
            .variable = "pp",
            .expected_type = "PP",
            .expected_members = 2  // use (appears twice in duplicates from both files), instanceMethod
        },
        {
            .test_name = "AutocompleteTests instance",
            .variable = "test",
            .expected_type = "AutocompleteTests",
            .expected_members = 8  // Has 1 field and 7 methods
        },
    };
    
    int num_tests = sizeof(tests) / sizeof(TestCase);
    int passed = 0;
    
    for (int i = 0; i < num_tests; i++) {
        run_test(&tests[i]);
        if (tests[i].should_pass) passed++;
    }
    
    // Additional validation: Check specific classes
    printf("\n=== CLASS MEMBERS VALIDATION ===\n");
    
    printf("\nCalculator class members:\n");
    GPtrArray *calc_members = indexer_get_members("Calculator");
    if (calc_members && calc_members->len > 0) {
        for (guint i = 0; i < calc_members->len; i++) {
            Symbol *s = g_ptr_array_index(calc_members, i);
            printf("  ✓ %s (%s)\n", s->name, symbol_type_to_string(s->type));
        }
        g_ptr_array_free(calc_members, TRUE);
    }
    
    printf("\nPP class members:\n");
    GPtrArray *pp_members = indexer_get_members("PP");
    if (pp_members && pp_members->len > 0) {
        for (guint i = 0; i < pp_members->len; i++) {
            Symbol *s = g_ptr_array_index(pp_members, i);
            printf("  ✓ %s (%s)\n", s->name, symbol_type_to_string(s->type));
        }
        g_ptr_array_free(pp_members, TRUE);
    }
    
    printf("\nAutocompleTest class members:\n");
    GPtrArray *ac_members = indexer_get_members("AutocompleteTests");
    if (ac_members && ac_members->len > 0) {
        for (guint i = 0; i < ac_members->len; i++) {
            Symbol *s = g_ptr_array_index(ac_members, i);
            printf("  ✓ %s (%s)\n", s->name, symbol_type_to_string(s->type));
        }
        g_ptr_array_free(ac_members, TRUE);
    } else {
        printf("  (No members found)\n");
    }
    
    // Show imports found
    printf("\n=== IMPORTS IN PROJECT ===\n");
    int import_count = 0;
    if (project_symbols) {
        for (guint i = 0; i < project_symbols->len; i++) {
            Symbol *s = g_ptr_array_index(project_symbols, i);
            // Imports would be stored differently - this is just showing what we have
            if (s->type == SYMBOL_CLASS) {
                import_count++;
            }
        }
    }
    printf("Classes defined in project: %d\n", import_count);
    printf("(Note: External imports like java.util.* would require a separate import tracking system)\n");
    
    // Summary
    printf("\n=== TEST SUMMARY ===\n");
    printf("Passed: %d/%d tests\n", passed, num_tests);
    
    if (passed == num_tests) {
        printf("✅ All tests PASSED!\n");
    } else {
        printf("❌ Some tests FAILED\n");
    }
    
    printf("\n=== ALL INDEXED SYMBOLS ===\n");
    printf("(Grouped by type)\n\n");
    
    int classes = 0, methods = 0, fields = 0, vars = 0;
    
    if (project_symbols) {
        // Count classes
        printf("CLASSES:\n");
        for (guint i = 0; i < project_symbols->len; i++) {
            Symbol *s = g_ptr_array_index(project_symbols, i);
            if (s->type == SYMBOL_CLASS) {
                printf("  [%s] %s\n", symbol_type_to_string(s->type), s->name);
                classes++;
            }
        }
        
        // Count methods
        printf("\nMETHODS:\n");
        for (guint i = 0; i < project_symbols->len; i++) {
            Symbol *s = g_ptr_array_index(project_symbols, i);
            if (s->type == SYMBOL_METHOD) {
                printf("  [%s] %s (in %s)\n", symbol_type_to_string(s->type), s->name, 
                       s->class_name && strlen(s->class_name) ? s->class_name : "global");
                methods++;
            }
        }
        
        // Count fields
        printf("\nFIELDS:\n");
        for (guint i = 0; i < project_symbols->len; i++) {
            Symbol *s = g_ptr_array_index(project_symbols, i);
            if (s->type == SYMBOL_FIELD) {
                printf("  [%s] %s (%s)\n", symbol_type_to_string(s->type), s->name, 
                       s->type_name ? s->type_name : "unknown");
                fields++;
            }
        }
        
        // Count variables
        printf("\nVARIABLES:\n");
        for (guint i = 0; i < project_symbols->len; i++) {
            Symbol *s = g_ptr_array_index(project_symbols, i);
            if (s->type == SYMBOL_VARIABLE) {
                printf("  [%s] %s (%s)\n", symbol_type_to_string(s->type), s->name,
                       s->type_name ? s->type_name : "unknown");
                vars++;
            }
        }
        
        printf("\n=== STATISTICS ===\n");
        printf("Classes:  %d\n", classes);
        printf("Methods:  %d\n", methods);
        printf("Fields:   %d\n", fields);
        printf("Variables: %d\n", vars);
        printf("Total:    %d\n", classes + methods + fields + vars);
    }
    
    indexer_clear();
    return passed == num_tests ? 0 : 1;
}
