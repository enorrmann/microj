#include <tree_sitter/parser.h>
#include <ctype.h>
#include <string.h>

// Minimal external scanner for Java
void *tree_sitter_java_external_scanner_create(void) {
    return NULL;
}

void tree_sitter_java_external_scanner_destroy(void *payload) {
}

unsigned tree_sitter_java_external_scanner_serialize(void *payload, char *buffer) {
    return 0;
}

void tree_sitter_java_external_scanner_deserialize(void *payload, const char *buffer, unsigned length) {
}

bool tree_sitter_java_external_scanner_scan(
    void *payload,
    TSLexer *lexer,
    const bool *valid_symbols
) {
    // This is a minimal scanner that doesn't handle external tokens
    // The grammar handles most Java syntax directly
    return false;
}
