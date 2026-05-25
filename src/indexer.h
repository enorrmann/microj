#ifndef INDEXER_H
#define INDEXER_H

#include <glib.h>

typedef enum {
    SYMBOL_CLASS,
    SYMBOL_METHOD,
    SYMBOL_VARIABLE,
    SYMBOL_KEYWORD,
    SYMBOL_FIELD,
    SYMBOL_CONSTRUCTOR
} SymbolType;

typedef struct {
    char *name;
    char *file_path;
    int line;
    SymbolType type;
    char *signature;   // full declaration line e.g. "public int add(int a, int b)"
    char *type_name;   // declared type: "Calculator", "int", "String", etc.
    char *class_name;  // enclosing class name (for methods/fields)
} Symbol;

// Global symbol table
extern GPtrArray *project_symbols;
extern GPtrArray *project_files;

// Initialize and clear symbols
void indexer_init(void);
void indexer_clear(void);

// Index the entire workspace directory
void indexer_scan_directory(const char *dir_path);

// Re-index a single file (called on save)
void indexer_index_file(const char *file_path);

// Lookup definition of an identifier
Symbol *indexer_lookup_definition(const char *name, const char *current_file);

// Get all methods/fields belonging to a class by name
GPtrArray *indexer_get_members(const char *class_name);

// Check if a name is a class defined in the workspace
gboolean indexer_is_class_name(const char *name);

// Get visual type name for a symbol
const char *symbol_type_to_string(SymbolType type);

#endif // INDEXER_H
