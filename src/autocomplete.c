#include "autocomplete.h"
#include "indexer.h"
#include <string.h>
#include <ctype.h>

static gboolean buffer_has_class(GtkTextView *view, const char *class_name);

// Java Keywords List
static const char *java_keywords[] = {
    "abstract", "assert", "boolean", "break", "byte", "case", "catch", "char",
    "class", "const", "continue", "default", "do", "double", "else", "enum",
    "extends", "final", "finally", "float", "for", "goto", "if", "implements",
    "import", "instanceof", "int", "interface", "long", "native", "new",
    "package", "private", "protected", "public", "return", "short", "static",
    "strictfp", "super", "switch", "synchronized", "this", "throw", "throws",
    "transient", "try", "void", "volatile", "while", "true", "false", "null"
};

// Common Java JDK Classes
static const char *jdk_classes[] = {
    "System", "String", "ArrayList", "HashMap", "List", "Map", "File",
    "Integer", "Double", "Boolean", "Object", "Exception", "Thread", "Math"
};

// Check if we are in a member access context (returns dynamically allocated variable name before dot, or NULL)
static char *detect_member_access(GtkTextView *view, GtkTextIter cursor, GtkTextIter *out_dot_pos) {
    GtkTextIter check_pos = cursor;
    
    // First, skip back past the current word (alphanumeric and _)
    while (TRUE) {
        GtkTextIter prev = check_pos;
        if (!gtk_text_iter_backward_char(&prev)) break;
        gunichar c = gtk_text_iter_get_char(&prev);
        if (isalnum(c) || c == '_') {
            check_pos = prev;
        } else {
            break;
        }
    }
    
    // Now check if the character before check_pos is a dot '.'
    GtkTextIter dot_pos = check_pos;
    if (gtk_text_iter_backward_char(&dot_pos)) {
        gunichar c_before = gtk_text_iter_get_char(&dot_pos);
        if (c_before == '.') {
            if (out_dot_pos) {
                *out_dot_pos = dot_pos;
            }
            // Extract the variable/class name before the dot (allowing dots for nested accesses like System.out)
            GtkTextIter var_start = dot_pos;
            while (gtk_text_iter_backward_char(&var_start)) {
                gunichar ch = gtk_text_iter_get_char(&var_start);
                if (!(isalnum(ch) || ch == '_' || ch == '.')) {
                    gtk_text_iter_forward_char(&var_start);
                    break;
                }
            }
            return gtk_text_iter_get_text(&var_start, &dot_pos);
        }
    }
    return NULL;
}

// Add common JDK members for simulated completion
static void add_jdk_members(GPtrArray *suggestions, const char *class_name) {
    if (strcmp(class_name, "System") == 0) {
        g_ptr_array_add(suggestions, g_strdup("out"));
        g_ptr_array_add(suggestions, g_strdup("err"));
        g_ptr_array_add(suggestions, g_strdup("exit"));
        g_ptr_array_add(suggestions, g_strdup("currentTimeMillis"));
        g_ptr_array_add(suggestions, g_strdup("getenv"));
    } else if (strcmp(class_name, "System.out") == 0 || strcmp(class_name, "System.err") == 0) {
        g_ptr_array_add(suggestions, g_strdup("println"));
        g_ptr_array_add(suggestions, g_strdup("print"));
        g_ptr_array_add(suggestions, g_strdup("printf"));
        g_ptr_array_add(suggestions, g_strdup("format"));
        g_ptr_array_add(suggestions, g_strdup("flush"));
    } else if (strcmp(class_name, "List") == 0 || strcmp(class_name, "ArrayList") == 0 || 
               strcmp(class_name, "List<String>") == 0 || strcmp(class_name, "ArrayList<String>") == 0) {
        g_ptr_array_add(suggestions, g_strdup("add"));
        g_ptr_array_add(suggestions, g_strdup("remove"));
        g_ptr_array_add(suggestions, g_strdup("clear"));
        g_ptr_array_add(suggestions, g_strdup("size"));
        g_ptr_array_add(suggestions, g_strdup("get"));
        g_ptr_array_add(suggestions, g_strdup("isEmpty"));
        g_ptr_array_add(suggestions, g_strdup("contains"));
    } else if (strcmp(class_name, "Map") == 0 || strcmp(class_name, "HashMap") == 0) {
        g_ptr_array_add(suggestions, g_strdup("put"));
        g_ptr_array_add(suggestions, g_strdup("get"));
        g_ptr_array_add(suggestions, g_strdup("remove"));
        g_ptr_array_add(suggestions, g_strdup("clear"));
        g_ptr_array_add(suggestions, g_strdup("size"));
        g_ptr_array_add(suggestions, g_strdup("containsKey"));
        g_ptr_array_add(suggestions, g_strdup("keySet"));
    } else if (strcmp(class_name, "String") == 0) {
        g_ptr_array_add(suggestions, g_strdup("length"));
        g_ptr_array_add(suggestions, g_strdup("charAt"));
        g_ptr_array_add(suggestions, g_strdup("substring"));
        g_ptr_array_add(suggestions, g_strdup("equals"));
        g_ptr_array_add(suggestions, g_strdup("equalsIgnoreCase"));
        g_ptr_array_add(suggestions, g_strdup("startsWith"));
        g_ptr_array_add(suggestions, g_strdup("endsWith"));
        g_ptr_array_add(suggestions, g_strdup("indexOf"));
        g_ptr_array_add(suggestions, g_strdup("toLowerCase"));
        g_ptr_array_add(suggestions, g_strdup("toUpperCase"));
        g_ptr_array_add(suggestions, g_strdup("trim"));
        g_ptr_array_add(suggestions, g_strdup("split"));
    } else if (strcmp(class_name, "File") == 0) {
        g_ptr_array_add(suggestions, g_strdup("exists"));
        g_ptr_array_add(suggestions, g_strdup("getName"));
        g_ptr_array_add(suggestions, g_strdup("getPath"));
        g_ptr_array_add(suggestions, g_strdup("getAbsolutePath"));
        g_ptr_array_add(suggestions, g_strdup("length"));
        g_ptr_array_add(suggestions, g_strdup("createNewFile"));
        g_ptr_array_add(suggestions, g_strdup("delete"));
    }
}

// Check if a suggestion name is a method
static gboolean is_method_suggestion(const char *class_type, const char *suggestion) {
    if (!class_type || !suggestion) return FALSE;
    if (strcmp(class_type, "System") == 0) {
        if (strcmp(suggestion, "out") == 0 || strcmp(suggestion, "err") == 0) {
            return FALSE;
        }
        return TRUE;
    }
    if (strcmp(class_type, "System.out") == 0 || strcmp(class_type, "System.err") == 0 ||
        strcmp(class_type, "List") == 0 || strcmp(class_type, "ArrayList") == 0 ||
        strcmp(class_type, "List<String>") == 0 || strcmp(class_type, "ArrayList<String>") == 0 ||
        strcmp(class_type, "Map") == 0 || strcmp(class_type, "HashMap") == 0 ||
        strcmp(class_type, "String") == 0 || strcmp(class_type, "File") == 0) {
        return TRUE;
    }
    
    GPtrArray *members = indexer_get_members(class_type);
    gboolean is_method = FALSE;
    if (members) {
        for (guint i = 0; i < members->len; i++) {
            Symbol *sym = g_ptr_array_index(members, i);
            if (strcmp(sym->name, suggestion) == 0 && sym->type == SYMBOL_METHOD) {
                is_method = TRUE;
                break;
            }
        }
        g_ptr_array_free(members, TRUE);
    }
    return is_method;
}

// Declaring these static helpers
static void delete_ghost_text(GtkTextView *view);
static void confirm_ghost_text(GtkTextView *view);
static void on_buffer_mark_set(GtkTextBuffer *buf, GtkTextIter *location, GtkTextMark *mark, gpointer user_data);
static void trigger_or_cycle_autocomplete(GtkWidget *view);
static GPtrArray *get_member_suggestions(const char *class_name);
static gboolean is_method_suggestion(const char *class_type, const char *suggestion);
static char *find_variable_type(GtkTextView *view, const char *var_name);

// Empty compatibility wrappers for autocomplete.h
void autocomplete_init(void) {}
void autocomplete_hide(void) {}
gboolean autocomplete_is_visible(void) { return FALSE; }

// Get the word typed under the cursor (returns dynamically allocated prefix)
static char *get_word_under_cursor(GtkTextView *view, GtkTextIter *out_cursor) {
    GtkTextBuffer *buf = gtk_text_view_get_buffer(view);
    GtkTextMark *insert_mark = gtk_text_buffer_get_insert(buf);
    GtkTextIter cursor;
    gtk_text_buffer_get_iter_at_mark(buf, &cursor, insert_mark);

    if (out_cursor) {
        *out_cursor = cursor;
    }

    GtkTextIter word_start = cursor;
    while (TRUE) {
        GtkTextIter prev = word_start;
        if (!gtk_text_iter_backward_char(&prev)) break;
        gunichar c = gtk_text_iter_get_char(&prev);
        if (isalnum(c) || c == '_') {
            word_start = prev;
        } else {
            break;
        }
    }

    return gtk_text_iter_get_text(&word_start, &cursor);
}

// Find the best suggestion: local file first, then keywords, then global fallback
static char *find_best_suggestion(GtkWidget *view, const char *prefix, SymbolType *out_type) {
    if (!prefix || strlen(prefix) == 0) return NULL;

    const char *current_file = g_object_get_data(G_OBJECT(view), "file-path");

    // 1. Local symbols from the current file (highest priority)
    if (current_file && project_symbols) {
        for (guint i = 0; i < project_symbols->len; i++) {
            Symbol *sym = g_ptr_array_index(project_symbols, i);
            if (strcmp(sym->file_path, current_file) != 0) continue;
            gchar *lower_sym    = g_utf8_strdown(sym->name, -1);
            gchar *lower_prefix = g_utf8_strdown(prefix, -1);
            gboolean match = g_str_has_prefix(lower_sym, lower_prefix);
            g_free(lower_sym);
            g_free(lower_prefix);
            if (match) {
                if (strcmp(sym->name, prefix) == 0 && sym->type != SYMBOL_METHOD) {
                    continue;
                }
                *out_type = sym->type;
                return g_strdup(sym->name);
            }
        }
    }

    // 2. Java keywords (always relevant)
    for (size_t i = 0; i < G_N_ELEMENTS(java_keywords); i++) {
        const char *kw = java_keywords[i];
        if (g_str_has_prefix(kw, prefix) && strcmp(kw, prefix) != 0) {
            *out_type = SYMBOL_KEYWORD;
            return g_strdup(kw);
        }
    }

    // 2.5 JDK Classes
    for (size_t i = 0; i < G_N_ELEMENTS(jdk_classes); i++) {
        const char *cls = jdk_classes[i];
        if (g_str_has_prefix(cls, prefix) && strcmp(cls, prefix) != 0) {
            *out_type = SYMBOL_CLASS;
            return g_strdup(cls);
        }
    }

    // 3. Global symbols from other files (lowest priority)
    if (project_symbols) {
        for (guint i = 0; i < project_symbols->len; i++) {
            Symbol *sym = g_ptr_array_index(project_symbols, i);
            if (current_file && strcmp(sym->file_path, current_file) == 0) continue;
            gchar *lower_sym    = g_utf8_strdown(sym->name, -1);
            gchar *lower_prefix = g_utf8_strdown(prefix, -1);
            gboolean match = g_str_has_prefix(lower_sym, lower_prefix);
            g_free(lower_sym);
            g_free(lower_prefix);
            if (match) {
                if (strcmp(sym->name, prefix) == 0 && sym->type != SYMBOL_METHOD) {
                    continue;
                }
                *out_type = sym->type;
                return g_strdup(sym->name);
            }
        }
    }

    return NULL;
}

// Safely deletes active ghost text from editor buffer
static void delete_ghost_text(GtkTextView *view) {
    gboolean has_ghost = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(view), "has-ghost"));
    if (!has_ghost) return;

    GtkTextBuffer *buf = gtk_text_view_get_buffer(view);
    GtkTextMark *start_mark = g_object_get_data(G_OBJECT(view), "ghost-start");
    GtkTextMark *end_mark = g_object_get_data(G_OBJECT(view), "ghost-end");

    // Temporarily block cursor changed handler to avoid recursive deletions
    gulong mark_set_id = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(view), "mark-set-handler-id"));
    if (mark_set_id) {
        g_signal_handler_block(buf, mark_set_id);
    }

    if (start_mark && end_mark) {
        GtkTextIter start_iter, end_iter;
        gtk_text_buffer_get_iter_at_mark(buf, &start_iter, start_mark);
        gtk_text_buffer_get_iter_at_mark(buf, &end_iter, end_mark);

        // Delete suffix text
        gtk_text_buffer_delete(buf, &start_iter, &end_iter);
        
        gtk_text_buffer_delete_mark(buf, start_mark);
        gtk_text_buffer_delete_mark(buf, end_mark);
    }

    g_object_set_data(G_OBJECT(view), "has-ghost", GINT_TO_POINTER(FALSE));
    g_object_set_data(G_OBJECT(view), "ghost-start", NULL);
    g_object_set_data(G_OBJECT(view), "ghost-end", NULL);
    
    char *sug = g_object_get_data(G_OBJECT(view), "ghost-suggestion");
    if (sug) {
        g_free(sug);
        g_object_set_data(G_OBJECT(view), "ghost-suggestion", NULL);
    }

    if (mark_set_id) {
        g_signal_handler_unblock(buf, mark_set_id);
    }
}

// Confirms and hardens active ghost text in editor buffer
static void confirm_ghost_text(GtkTextView *view) {
    gboolean has_ghost = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(view), "has-ghost"));
    if (!has_ghost) return;

    GtkTextBuffer *buf = gtk_text_view_get_buffer(view);
    GtkTextMark *start_mark = g_object_get_data(G_OBJECT(view), "ghost-start");
    GtkTextMark *end_mark = g_object_get_data(G_OBJECT(view), "ghost-end");
    char *sug = g_object_get_data(G_OBJECT(view), "ghost-suggestion");

    gulong mark_set_id = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(view), "mark-set-handler-id"));
    if (mark_set_id) {
        g_signal_handler_block(buf, mark_set_id);
    }

    if (start_mark && end_mark) {
        GtkTextIter start_iter, end_iter;
        gtk_text_buffer_get_iter_at_mark(buf, &start_iter, start_mark);
        gtk_text_buffer_get_iter_at_mark(buf, &end_iter, end_mark);

        // Remove the grey ghost-text tag to make it standard source text
        GtkTextTagTable *tags = gtk_text_buffer_get_tag_table(buf);
        GtkTextTag *tag = gtk_text_tag_table_lookup(tags, "ghost-text");
        if (tag) {
            gtk_text_buffer_remove_tag(buf, tag, &start_iter, &end_iter);
        }

        // Place cursor at the end
        GtkTextIter cursor_dest = end_iter;
        if (sug && g_str_has_suffix(sug, "()")) {
            // For methods, place the cursor neatly INSIDE the parentheses!
            gtk_text_iter_backward_char(&cursor_dest);
        }

        gtk_text_buffer_place_cursor(buf, &cursor_dest);

        // Remove marks
        gtk_text_buffer_delete_mark(buf, start_mark);
        gtk_text_buffer_delete_mark(buf, end_mark);
    }

    g_object_set_data(G_OBJECT(view), "has-ghost", GINT_TO_POINTER(FALSE));
    g_object_set_data(G_OBJECT(view), "ghost-start", NULL);
    g_object_set_data(G_OBJECT(view), "ghost-end", NULL);
    if (sug) {
        g_free(sug);
        g_object_set_data(G_OBJECT(view), "ghost-suggestion", NULL);
    }

    if (mark_set_id) {
        g_signal_handler_unblock(buf, mark_set_id);
    }
}

// Detect mouse clicks or key movements that should clear ghost preview
static void on_buffer_mark_set(GtkTextBuffer *buf, GtkTextIter *location, GtkTextMark *mark, gpointer user_data) {
    GtkTextView *view = GTK_TEXT_VIEW(user_data);
    GtkTextMark *insert_mark = gtk_text_buffer_get_insert(buf);

    if (mark == insert_mark) {
        gboolean has_ghost = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(view), "has-ghost"));
        if (has_ghost) {
            GtkTextMark *start_mark = g_object_get_data(G_OBJECT(view), "ghost-start");
            if (start_mark) {
                GtkTextIter start_iter, cursor_iter;
                gtk_text_buffer_get_iter_at_mark(buf, &start_iter, start_mark);
                gtk_text_buffer_get_iter_at_mark(buf, &cursor_iter, insert_mark);

                // If cursor is no longer at the start of the ghost text (i.e. mouse click elsewhere)
                if (gtk_text_iter_compare(&start_iter, &cursor_iter) != 0) {
                    delete_ghost_text(view);
                }
            }
        }
    }
}

static void trigger_or_cycle_autocomplete(GtkWidget *view) {
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    GtkTextMark *insert_mark = gtk_text_buffer_get_insert(buf);
    GtkTextIter cursor_iter;
    gtk_text_buffer_get_iter_at_mark(buf, &cursor_iter, insert_mark);

    char *prefix = get_word_under_cursor(GTK_TEXT_VIEW(view), NULL);
    GtkTextIter dot_pos;
    gchar *var_name = detect_member_access(GTK_TEXT_VIEW(view), cursor_iter, &dot_pos);

    GPtrArray *suggestions = NULL;
    char *class_type = NULL;
    gboolean is_member = FALSE;

    if (var_name) {
        if (strlen(var_name) > 0) {
            class_type = find_variable_type(GTK_TEXT_VIEW(view), var_name);
            if (!class_type && (indexer_is_class_name(var_name) || buffer_has_class(GTK_TEXT_VIEW(view), var_name) ||
                                strcmp(var_name, "System") == 0 ||
                                strcmp(var_name, "System.out") == 0 ||
                                strcmp(var_name, "System.err") == 0)) {
                class_type = g_strdup(var_name);
            }
            if (class_type) {
                suggestions = get_member_suggestions(class_type);
                is_member = TRUE;
            }
        }
        g_free(var_name);
    } else {
        // Regular symbol suggestions
        suggestions = g_ptr_array_new_with_free_func(g_free);
        
        // Add matching local and global symbols
        const char *current_file = g_object_get_data(G_OBJECT(view), "file-path");
        if (current_file && project_symbols) {
            for (guint i = 0; i < project_symbols->len; i++) {
                Symbol *sym = g_ptr_array_index(project_symbols, i);
                if (strcmp(sym->file_path, current_file) == 0) {
                    if (!prefix || strlen(prefix) == 0 || g_str_has_prefix(sym->name, prefix)) {
                        g_ptr_array_add(suggestions, g_strdup(sym->name));
                    }
                }
            }
        }
        for (size_t i = 0; i < G_N_ELEMENTS(jdk_classes); i++) {
            if (!prefix || strlen(prefix) == 0 || g_str_has_prefix(jdk_classes[i], prefix)) {
                g_ptr_array_add(suggestions, g_strdup(jdk_classes[i]));
            }
        }
        for (size_t i = 0; i < G_N_ELEMENTS(java_keywords); i++) {
            if (!prefix || strlen(prefix) == 0 || g_str_has_prefix(java_keywords[i], prefix)) {
                g_ptr_array_add(suggestions, g_strdup(java_keywords[i]));
            }
        }
    }

    if (suggestions && suggestions->len > 0) {
        // Filter suggestions by prefix
        GPtrArray *filtered = g_ptr_array_new_with_free_func(g_free);
        for (guint i = 0; i < suggestions->len; i++) {
            char *s = g_ptr_array_index(suggestions, i);
            if (!prefix || strlen(prefix) == 0) {
                g_ptr_array_add(filtered, g_strdup(s));
            } else {
                gchar *lower_s = g_utf8_strdown(s, -1);
                gchar *lower_prefix = g_utf8_strdown(prefix, -1);
                if (g_str_has_prefix(lower_s, lower_prefix)) {
                    g_ptr_array_add(filtered, g_strdup(s));
                }
                g_free(lower_s);
                g_free(lower_prefix);
            }
        }
        g_ptr_array_free(suggestions, TRUE);
        suggestions = filtered;
    }

    if (suggestions && suggestions->len > 0) {
        // Determine the index to show
        int current_index = -1;
        gboolean has_ghost = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(view), "has-ghost"));
        char *active_suggestion = g_object_get_data(G_OBJECT(view), "ghost-suggestion");
        
        if (has_ghost && active_suggestion) {
            // Find current active suggestion in list
            // Strip () if present for exact matching
            char *active_base = g_strdup(active_suggestion);
            char *paren = strchr(active_base, '(');
            if (paren) *paren = '\0';
            
            for (guint i = 0; i < suggestions->len; i++) {
                if (strcmp(g_ptr_array_index(suggestions, i), active_base) == 0) {
                    current_index = i;
                    break;
                }
            }
            g_free(active_base);
        }

        // Cycle to next suggestion
        int next_index = (current_index + 1) % suggestions->len;
        char *chosen = g_ptr_array_index(suggestions, next_index);
        char *final_suggestion = g_strdup(chosen);

        // Format method names with ()
        gboolean is_method = FALSE;
        if (is_member && class_type) {
            is_method = is_method_suggestion(class_type, chosen);
        } else {
            // Check global / local symbol type
            if (project_symbols) {
                for (guint i = 0; i < project_symbols->len; i++) {
                    Symbol *sym = g_ptr_array_index(project_symbols, i);
                    if (strcmp(sym->name, chosen) == 0 && sym->type == SYMBOL_METHOD) {
                        is_method = TRUE;
                        break;
                    }
                }
            }
        }
        
        if (is_method && !strstr(final_suggestion, "(")) {
            char *tmp = g_strconcat(final_suggestion, "()", NULL);
            g_free(final_suggestion);
            final_suggestion = tmp;
        }

        // Delete current ghost if any
        delete_ghost_text(GTK_TEXT_VIEW(view));

        // Get a fresh iterator at the cursor position since delete_ghost_text invalidates the old one
        gtk_text_buffer_get_iter_at_mark(buf, &cursor_iter, insert_mark);

        // Insert new ghost text
        int prefix_len = prefix ? (int)strlen(prefix) : 0;
        const char *suffix = final_suggestion + prefix_len;

        if (strlen(suffix) > 0) {
            gulong mark_set_id = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(view), "mark-set-handler-id"));
            if (mark_set_id) {
                g_signal_handler_block(buf, mark_set_id);
            }

            GtkTextIter insert_iter = cursor_iter;
            GtkTextMark *start_mark = gtk_text_buffer_create_mark(buf, NULL, &insert_iter, TRUE);
            gtk_text_buffer_insert(buf, &insert_iter, suffix, -1);
            GtkTextMark *end_mark = gtk_text_buffer_create_mark(buf, NULL, &insert_iter, FALSE);

            GtkTextTagTable *tags = gtk_text_buffer_get_tag_table(buf);
            GtkTextTag *tag = gtk_text_tag_table_lookup(tags, "ghost-text");
            if (!tag) {
                tag = gtk_text_buffer_create_tag(buf, "ghost-text",
                                                 "foreground", "#5c6370",
                                                 "style", PANGO_STYLE_ITALIC,
                                                 NULL);
            }
            
            GtkTextIter start_iter, end_iter;
            gtk_text_buffer_get_iter_at_mark(buf, &start_iter, start_mark);
            gtk_text_buffer_get_iter_at_mark(buf, &end_iter, end_mark);
            gtk_text_buffer_apply_tag(buf, tag, &start_iter, &end_iter);

            GtkTextIter cursor_reset;
            gtk_text_buffer_get_iter_at_mark(buf, &cursor_reset, start_mark);
            gtk_text_buffer_place_cursor(buf, &cursor_reset);

            g_object_set_data(G_OBJECT(view), "has-ghost", GINT_TO_POINTER(TRUE));
            g_object_set_data(G_OBJECT(view), "ghost-start", start_mark);
            g_object_set_data(G_OBJECT(view), "ghost-end", end_mark);
            g_object_set_data(G_OBJECT(view), "ghost-suggestion", g_strdup(final_suggestion));

            if (mark_set_id) {
                g_signal_handler_unblock(buf, mark_set_id);
            }
        }
        g_free(final_suggestion);
    }

    if (suggestions) g_ptr_array_free(suggestions, TRUE);
    if (class_type) g_free(class_type);
    if (prefix) g_free(prefix);
}

// Capture key actions (Enter, Tab, Escape, Right Arrow) BEFORE they hit the buffer
static gboolean on_key_pressed(GtkEventControllerKey *controller, guint keyval, guint keycode, GdkModifierType state, gpointer user_data) {
    GtkWidget *view = GTK_WIDGET(user_data);

    gboolean is_trigger = (keyval == GDK_KEY_space && (state & GDK_SHIFT_MASK));
    if (keyval == GDK_KEY_space && (state & GDK_CONTROL_MASK)) {
        is_trigger = TRUE;
    }

    if (is_trigger) {
        trigger_or_cycle_autocomplete(view);
        return TRUE; // Intercept key event so space isn't typed
    }

    gboolean has_ghost = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(view), "has-ghost"));
    if (!has_ghost) {
        return FALSE;
    }

    if (keyval == GDK_KEY_Escape) {
        delete_ghost_text(GTK_TEXT_VIEW(view));
        return TRUE; // Intercept
    }

    if (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter || keyval == GDK_KEY_Tab || keyval == GDK_KEY_Right) {
        confirm_ghost_text(GTK_TEXT_VIEW(view));
        return TRUE; // Intercept
    }

    // For other navigation keys (arrow keys), clear the ghost text but let cursor move
    if (keyval == GDK_KEY_Up || keyval == GDK_KEY_Down || keyval == GDK_KEY_Left || 
        keyval == GDK_KEY_Page_Up || keyval == GDK_KEY_Page_Down || keyval == GDK_KEY_Home || keyval == GDK_KEY_End) {
        delete_ghost_text(GTK_TEXT_VIEW(view));
        return FALSE;
    }

    // Any other key typing: remove ghost preview and let key propagate
    delete_ghost_text(GTK_TEXT_VIEW(view));
    return FALSE;
}

// Extract variable type from declaration line (e.g., "Calculator calc" -> "Calculator")
static char *extract_type_from_declaration(const char *line, const char *var_name) {
    if (!line || !var_name) return NULL;

    // Pattern: Type varName
    // We search backwards from var_name to find the type
    const char *pos = strstr(line, var_name);
    if (!pos) return NULL;

    // Go back to find non-whitespace before var_name
    int i = (int)(pos - line) - 1;
    while (i >= 0 && isspace(line[i])) i--;
    
    if (i < 0) return NULL;

    // Find the start of the type name
    int end = i;
    while (i >= 0 && (isalnum(line[i]) || line[i] == '_' || line[i] == '.' || line[i] == '[' || line[i] == ']' || line[i] == '<' || line[i] == '>')) {
        i--;
    }
    
    int start = i + 1;
    if (start > end) return NULL;

    // Extract and clean up type name (remove array brackets, etc.)
    char *type_str = g_strndup(&line[start], end - start + 1);
    
    // Remove trailing [] for arrays
    gchar *trimmed = g_strstrip(type_str);
    while (g_str_has_suffix(trimmed, "[]")) {
        trimmed[strlen(trimmed) - 2] = '\0';
    }
    
    return g_strdup(trimmed);
}

// Find the type of a variable by looking at its declaration in the file
static char *find_variable_type(GtkTextView *view, const char *var_name) {
    if (!var_name || strlen(var_name) == 0) return NULL;

    GtkTextBuffer *buf = gtk_text_view_get_buffer(view);
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buf, &start, &end);
    
    gchar *text = gtk_text_buffer_get_text(buf, &start, &end, FALSE);
    if (!text) return NULL;

    char *result = NULL;
    char *lines = text;
    char *line_ptr;
    
    // Search through all lines for variable declaration
    while ((line_ptr = strtok_r(lines, "\n", &lines))) {
        // Look for patterns like "Type varName =" or "Type varName;"
        char *var_pos = strstr(line_ptr, var_name);
        if (var_pos) {
            // Check if this looks like a declaration (not inside a method call)
            // Simple heuristic: word boundary check
            gboolean is_word = TRUE;
            if (var_pos > line_ptr) {
                char c = var_pos[-1];
                is_word = !(isalnum(c) || c == '_');
            }
            if (is_word && var_pos[strlen(var_name)] != 0) {
                char c = var_pos[strlen(var_name)];
                is_word = !(isalnum(c) || c == '_');
            }

            if (is_word) {
                result = extract_type_from_declaration(line_ptr, var_name);
                if (result) break;
            }
        }
    }
    
    g_free(text);
    return result;
}

// Get member suggestions for object access (e.g., "calc.")
static GPtrArray *get_member_suggestions(const char *class_name) {
    GPtrArray *suggestions = g_ptr_array_new_with_free_func(g_free);
    if (!class_name) return suggestions;

    // Add built-in JDK members
    add_jdk_members(suggestions, class_name);

    GPtrArray *members = indexer_get_members(class_name);
    if (members) {
        for (guint i = 0; i < members->len; i++) {
            Symbol *sym = g_ptr_array_index(members, i);
            g_ptr_array_add(suggestions, g_strdup(sym->name));
        }
        g_ptr_array_free(members, TRUE);
    }
    return suggestions;
}

// Find the best member suggestion from a list
static char *find_best_member_suggestion(GPtrArray *suggestions, const char *prefix, const char *class_type) {
    if (!suggestions || suggestions->len == 0) {
        return NULL;
    }
    if (!prefix || strlen(prefix) == 0) {
        return g_strdup(g_ptr_array_index(suggestions, 0));
    }

    for (guint i = 0; i < suggestions->len; i++) {
        char *member = g_ptr_array_index(suggestions, i);
        gchar *lower_member = g_utf8_strdown(member, -1);
        gchar *lower_prefix = g_utf8_strdown(prefix, -1);
        gboolean match = g_str_has_prefix(lower_member, lower_prefix);
        
        if (match) {
            if (strcmp(member, prefix) == 0) {
                gboolean is_method = is_method_suggestion(class_type, member);
                g_free(lower_member);
                g_free(lower_prefix);
                if (is_method) {
                    return g_strdup(member);
                }
                continue;
            }
            g_free(lower_member);
            g_free(lower_prefix);
            return g_strdup(member);
        }
        g_free(lower_member);
        g_free(lower_prefix);
    }
    
    return NULL;
}

// Generate new ghost text suggestion inline when user stops typing
static char *detect_assigned_type_for_new(GtkTextView *view, GtkTextIter cursor) {
    GtkTextIter line_start = cursor;
    gtk_text_iter_set_line_offset(&line_start, 0);
    gchar *line_text = gtk_text_iter_get_text(&line_start, &cursor);
    if (!line_text) return NULL;
    
    // Search backward for '='
    char *eq = strrchr(line_text, '=');
    if (!eq) {
        g_free(line_text);
        return NULL;
    }
    
    // Find the word before '=' (the variable name)
    int i = (int)(eq - line_text) - 1;
    while (i >= 0 && isspace((unsigned char)line_text[i])) i--;
    if (i < 0) {
        g_free(line_text);
        return NULL;
    }
    int var_end = i;
    while (i >= 0 && (isalnum((unsigned char)line_text[i]) || line_text[i] == '_')) i--;
    int var_start = i + 1;
    if (var_start > var_end) {
        g_free(line_text);
        return NULL;
    }
    gchar *var_name = g_strndup(&line_text[var_start], var_end - var_start + 1);
    
    // Find the word before variable name (the declared type)
    i = var_start - 1;
    while (i >= 0 && isspace((unsigned char)line_text[i])) i--;
    if (i < 0) {
        g_free(var_name);
        g_free(line_text);
        return NULL;
    }
    int type_end = i;
    while (i >= 0 && (isalnum((unsigned char)line_text[i]) || line_text[i] == '_' || line_text[i] == '<' || line_text[i] == '>')) i--;
    int type_start = i + 1;
    gchar *type_name = NULL;
    if (type_start <= type_end) {
        type_name = g_strndup(&line_text[type_start], type_end - type_start + 1);
    }
    
    g_free(var_name);
    g_free(line_text);
    return type_name;
}

static GPtrArray *get_class_suggestions(void) {
    GPtrArray *suggestions = g_ptr_array_new_with_free_func(g_free);
    
    // Add JDK classes
    for (size_t i = 0; i < G_N_ELEMENTS(jdk_classes); i++) {
        g_ptr_array_add(suggestions, g_strdup(jdk_classes[i]));
    }
    
    // Add workspace classes
    if (project_symbols) {
        for (guint i = 0; i < project_symbols->len; i++) {
            Symbol *sym = g_ptr_array_index(project_symbols, i);
            if (sym->type == SYMBOL_CLASS) {
                // Check if it's already in the list
                gboolean dup = FALSE;
                for (guint j = 0; j < suggestions->len; j++) {
                    if (strcmp(g_ptr_array_index(suggestions, j), sym->name) == 0) {
                        dup = TRUE;
                        break;
                    }
                }
                if (!dup) {
                    g_ptr_array_add(suggestions, g_strdup(sym->name));
                }
            }
        }
    }
    return suggestions;
}

// Check whether the current buffer contains a declaration for `class_name`
static gboolean buffer_has_class(GtkTextView *view, const char *class_name) {
    if (!view || !class_name) return FALSE;
    GtkTextBuffer *buf = gtk_text_view_get_buffer(view);
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buf, &start, &end);
    gchar *text = gtk_text_buffer_get_text(buf, &start, &end, FALSE);
    if (!text) return FALSE;

    gboolean found = FALSE;
    gchar **lines = g_strsplit(text, "\n", 0);
    for (gchar **ln = lines; *ln != NULL; ln++) {
        char *s = *ln;
        // look for patterns: "class NAME", "interface NAME", "enum NAME", "record NAME"
        if (g_strstr_len(s, -1, "class ") || g_strstr_len(s, -1, "interface ") ||
            g_strstr_len(s, -1, "enum ") || g_strstr_len(s, -1, "record ")) {
            // simple token search for the class name
            gchar *p = strstr(s, class_name);
            if (p) {
                // ensure word boundary
                gboolean ok_before = (p == s) || !g_ascii_isalnum((guchar)p[-1]);
                gboolean ok_after = !g_ascii_isalnum((guchar)p[strlen(class_name)]);
                if (ok_before && ok_after) {
                    found = TRUE;
                    break;
                }
            }
        }
    }
    g_strfreev(lines);
    g_free(text);
    return found;
}

static void on_key_released(GtkEventControllerKey *controller, guint keyval, guint keycode, GdkModifierType state, gpointer user_data) {
    GtkWidget *view = GTK_WIDGET(user_data);
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));

    // Ignore navigation/modification releases
    if (keyval == GDK_KEY_Up || keyval == GDK_KEY_Down || keyval == GDK_KEY_Left || keyval == GDK_KEY_Right ||
        keyval == GDK_KEY_Escape || keyval == GDK_KEY_Tab || keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter ||
        keyval == GDK_KEY_Control_L || keyval == GDK_KEY_Control_R || keyval == GDK_KEY_Alt_L || keyval == GDK_KEY_Alt_R ||
        keyval == GDK_KEY_Shift_L || keyval == GDK_KEY_Shift_R || keyval == GDK_KEY_Caps_Lock || keyval == GDK_KEY_Num_Lock) {
        return;
    }

    gboolean has_ghost = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(view), "has-ghost"));
    if (has_ghost) return; // Suffix is already handled or active

    GtkTextIter cursor;
    char *prefix = get_word_under_cursor(GTK_TEXT_VIEW(view), &cursor);

    GtkTextMark *insert_mark = gtk_text_buffer_get_insert(buf);
    GtkTextIter cursor_iter;
    gtk_text_buffer_get_iter_at_mark(buf, &cursor_iter, insert_mark);

    // 1. Check if we are right after "new" (ignoring whitespace)
    gboolean is_after_new = FALSE;
    GtkTextIter new_check = cursor_iter;
    // skip current word prefix if any
    if (prefix && strlen(prefix) > 0) {
        for (size_t i = 0; i < strlen(prefix); i++) {
            gtk_text_iter_backward_char(&new_check);
        }
    }
    // Skip spaces backward
    while (TRUE) {
        GtkTextIter prev = new_check;
        if (!gtk_text_iter_backward_char(&prev)) break;
        gunichar c = gtk_text_iter_get_char(&prev);
        if (isspace(c)) {
            new_check = prev;
        } else {
            break;
        }
    }
    // Now get the word before the spaces
    GtkTextIter word_end = new_check;
    GtkTextIter word_start = word_end;
    while (gtk_text_iter_backward_char(&word_start)) {
        gunichar ch = gtk_text_iter_get_char(&word_start);
        if (!(isalnum(ch) || ch == '_')) {
            gtk_text_iter_forward_char(&word_start);
            break;
        }
    }
    gchar *word = gtk_text_iter_get_text(&word_start, &word_end);
    if (word && strcmp(word, "new") == 0) {
        is_after_new = TRUE;
    }
    g_free(word);

    if (is_after_new) {
        char *suggestion = NULL;
        gchar *assigned_type = detect_assigned_type_for_new(GTK_TEXT_VIEW(view), cursor_iter);
        
        if (assigned_type && strlen(assigned_type) > 0) {
            // If they started typing (e.g. new P), filter first
            if (prefix && strlen(prefix) > 0) {
                gchar *lower_assigned = g_utf8_strdown(assigned_type, -1);
                gchar *lower_prefix = g_utf8_strdown(prefix, -1);
                if (g_str_has_prefix(lower_assigned, lower_prefix)) {
                    suggestion = g_strconcat(assigned_type, "()", NULL);
                }
                g_free(lower_assigned);
                g_free(lower_prefix);
            } else {
                suggestion = g_strconcat(assigned_type, "()", NULL);
            }
        }
        
        if (!suggestion) {
            // Suggest first class matching prefix
            GPtrArray *classes = get_class_suggestions();
            if (classes) {
                for (guint i = 0; i < classes->len; i++) {
                    char *cls = g_ptr_array_index(classes, i);
                    if (prefix && strlen(prefix) > 0) {
                        gchar *lower_cls = g_utf8_strdown(cls, -1);
                        gchar *lower_prefix = g_utf8_strdown(prefix, -1);
                        gboolean match = g_str_has_prefix(lower_cls, lower_prefix);
                        g_free(lower_cls);
                        g_free(lower_prefix);
                        if (match) {
                            suggestion = g_strconcat(cls, "()", NULL);
                            break;
                        }
                    } else {
                        suggestion = g_strconcat(cls, "()", NULL);
                        break;
                    }
                }
                g_ptr_array_free(classes, TRUE);
            }
        }
        
        if (assigned_type) g_free(assigned_type);

        if (suggestion) {
            int prefix_len = prefix ? (int)strlen(prefix) : 0;
            const char *suffix = suggestion + prefix_len;

            if (strlen(suffix) > 0) {
                gulong mark_set_id = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(view), "mark-set-handler-id"));
                if (mark_set_id) {
                    g_signal_handler_block(buf, mark_set_id);
                }

                GtkTextIter insert_iter = cursor_iter;
                GtkTextMark *start_mark = gtk_text_buffer_create_mark(buf, NULL, &insert_iter, TRUE);
                gtk_text_buffer_insert(buf, &insert_iter, suffix, -1);
                GtkTextMark *end_mark = gtk_text_buffer_create_mark(buf, NULL, &insert_iter, FALSE);

                GtkTextTagTable *tags = gtk_text_buffer_get_tag_table(buf);
                GtkTextTag *tag = gtk_text_tag_table_lookup(tags, "ghost-text");
                if (!tag) {
                    tag = gtk_text_buffer_create_tag(buf, "ghost-text",
                                                     "foreground", "#5c6370",
                                                     "style", PANGO_STYLE_ITALIC,
                                                     NULL);
                }
                
                GtkTextIter start_iter, end_iter;
                gtk_text_buffer_get_iter_at_mark(buf, &start_iter, start_mark);
                gtk_text_buffer_get_iter_at_mark(buf, &end_iter, end_mark);
                gtk_text_buffer_apply_tag(buf, tag, &start_iter, &end_iter);

                GtkTextIter cursor_reset;
                gtk_text_buffer_get_iter_at_mark(buf, &cursor_reset, start_mark);
                gtk_text_buffer_place_cursor(buf, &cursor_reset);

                g_object_set_data(G_OBJECT(view), "has-ghost", GINT_TO_POINTER(TRUE));
                g_object_set_data(G_OBJECT(view), "ghost-start", start_mark);
                g_object_set_data(G_OBJECT(view), "ghost-end", end_mark);
                g_object_set_data(G_OBJECT(view), "ghost-suggestion", g_strdup(suggestion));

                if (mark_set_id) {
                    g_signal_handler_unblock(buf, mark_set_id);
                }
            }
            g_free(suggestion);
        }
        if (prefix) g_free(prefix);
        return;
    }

    // 2. Member Access Context
    GtkTextIter dot_pos;
    gchar *var_name = detect_member_access(GTK_TEXT_VIEW(view), cursor_iter, &dot_pos);

    if (var_name) {
        // Member Access Context!
        if (strlen(var_name) > 0) {
            char *class_type = find_variable_type(GTK_TEXT_VIEW(view), var_name);
            if (!class_type && (indexer_is_class_name(var_name) || buffer_has_class(GTK_TEXT_VIEW(view), var_name) ||
                                strcmp(var_name, "System") == 0 ||
                                strcmp(var_name, "System.out") == 0 ||
                                strcmp(var_name, "System.err") == 0)) {
                class_type = g_strdup(var_name);
            }
            if (class_type) {
                GPtrArray *member_suggestions = get_member_suggestions(class_type);
                char *suggestion = find_best_member_suggestion(member_suggestions, prefix, class_type);
                
                if (suggestion) {
                    gboolean is_method = is_method_suggestion(class_type, suggestion);
                    if (is_method && !strstr(suggestion, "(")) {
                        char *tmp = g_strconcat(suggestion, "()", NULL);
                        g_free(suggestion);
                        suggestion = tmp;
                    }

                    int prefix_len = prefix ? (int)strlen(prefix) : 0;
                    const char *suffix = suggestion + prefix_len;

                    if (strlen(suffix) > 0) {
                        gulong mark_set_id = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(view), "mark-set-handler-id"));
                        if (mark_set_id) {
                            g_signal_handler_block(buf, mark_set_id);
                        }

                        GtkTextIter insert_iter = cursor_iter;
                        
                        // Set start mark
                        GtkTextMark *start_mark = gtk_text_buffer_create_mark(buf, NULL, &insert_iter, TRUE);
                        
                        // Insert suggestion suffix
                        gtk_text_buffer_insert(buf, &insert_iter, suffix, -1);
                        
                        // Set end mark
                        GtkTextMark *end_mark = gtk_text_buffer_create_mark(buf, NULL, &insert_iter, FALSE);

                        // Configure tag
                        GtkTextTagTable *tags = gtk_text_buffer_get_tag_table(buf);
                        GtkTextTag *tag = gtk_text_tag_table_lookup(tags, "ghost-text");
                        if (!tag) {
                            tag = gtk_text_buffer_create_tag(buf, "ghost-text",
                                                             "foreground", "#5c6370",
                                                             "style", PANGO_STYLE_ITALIC,
                                                             NULL);
                        }
                        
                        GtkTextIter start_iter, end_iter;
                        gtk_text_buffer_get_iter_at_mark(buf, &start_iter, start_mark);
                        gtk_text_buffer_get_iter_at_mark(buf, &end_iter, end_mark);
                        gtk_text_buffer_apply_tag(buf, tag, &start_iter, &end_iter);

                        // Place cursor BEFORE the ghost text
                        GtkTextIter cursor_reset;
                        gtk_text_buffer_get_iter_at_mark(buf, &cursor_reset, start_mark);
                        gtk_text_buffer_place_cursor(buf, &cursor_reset);

                        // Save marks and state
                        g_object_set_data(G_OBJECT(view), "has-ghost", GINT_TO_POINTER(TRUE));
                        g_object_set_data(G_OBJECT(view), "ghost-start", start_mark);
                        g_object_set_data(G_OBJECT(view), "ghost-end", end_mark);
                        g_object_set_data(G_OBJECT(view), "ghost-suggestion", g_strdup(suggestion));

                        if (mark_set_id) {
                            g_signal_handler_unblock(buf, mark_set_id);
                        }
                    }
                    g_free(suggestion);
                }
                g_ptr_array_free(member_suggestions, TRUE);
                g_free(class_type);
            }
        }
        g_free(var_name);
        if (prefix) g_free(prefix);
        return;
    }

    // Regular symbol suggestion (not member access)
    if (prefix && strlen(prefix) >= 1) {
        SymbolType type;
        char *suggestion = find_best_suggestion(view, prefix, &type);
        
        if (suggestion) {
            // Append parenthesis to methods
            if (type == SYMBOL_METHOD && !strstr(suggestion, "(")) {
                char *tmp = g_strconcat(suggestion, "()", NULL);
                g_free(suggestion);
                suggestion = tmp;
            }

            int prefix_len = (int)strlen(prefix);
            const char *suffix = suggestion + prefix_len;

            if (strlen(suffix) > 0) {
                gulong mark_set_id = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(view), "mark-set-handler-id"));
                if (mark_set_id) {
                    g_signal_handler_block(buf, mark_set_id);
                }

                GtkTextIter insert_iter = cursor_iter;
                
                // Set start mark
                GtkTextMark *start_mark = gtk_text_buffer_create_mark(buf, NULL, &insert_iter, TRUE);
                
                // Insert suggestion suffix
                gtk_text_buffer_insert(buf, &insert_iter, suffix, -1);
                
                // Set end mark
                GtkTextMark *end_mark = gtk_text_buffer_create_mark(buf, NULL, &insert_iter, FALSE);

                // Configure tag
                GtkTextTagTable *tags = gtk_text_buffer_get_tag_table(buf);
                GtkTextTag *tag = gtk_text_tag_table_lookup(tags, "ghost-text");
                if (!tag) {
                    tag = gtk_text_buffer_create_tag(buf, "ghost-text",
                                                     "foreground", "#5c6370",
                                                     "style", PANGO_STYLE_ITALIC,
                                                     NULL);
                }
                
                GtkTextIter start_iter, end_iter;
                gtk_text_buffer_get_iter_at_mark(buf, &start_iter, start_mark);
                gtk_text_buffer_get_iter_at_mark(buf, &end_iter, end_mark);
                gtk_text_buffer_apply_tag(buf, tag, &start_iter, &end_iter);

                // Place cursor BEFORE the ghost text (at the end of prefix)
                GtkTextIter cursor_reset;
                gtk_text_buffer_get_iter_at_mark(buf, &cursor_reset, start_mark);
                gtk_text_buffer_place_cursor(buf, &cursor_reset);

                // Save marks and state in the GObject
                g_object_set_data(G_OBJECT(view), "has-ghost", GINT_TO_POINTER(TRUE));
                g_object_set_data(G_OBJECT(view), "ghost-start", start_mark);
                g_object_set_data(G_OBJECT(view), "ghost-end", end_mark);
                g_object_set_data(G_OBJECT(view), "ghost-suggestion", g_strdup(suggestion));

                if (mark_set_id) {
                    g_signal_handler_unblock(buf, mark_set_id);
                }
            }
            g_free(suggestion);
        }
    }
    if (prefix) g_free(prefix);
}

// Binds controllers to editor tabs
void autocomplete_attach(GtkWidget *view) {
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));

    // Connect mark-set handler to watch manual cursor movements
    gulong handler_id = g_signal_connect(buf, "mark-set", G_CALLBACK(on_buffer_mark_set), view);
    g_object_set_data(G_OBJECT(view), "mark-set-handler-id", GSIZE_TO_POINTER(handler_id));

    // Capture pressed events
    GtkEventController *key_ctrl = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(key_ctrl, GTK_PHASE_CAPTURE);
    g_signal_connect(key_ctrl, "key-pressed", G_CALLBACK(on_key_pressed), view);
    gtk_widget_add_controller(view, key_ctrl);

    // Capture released events
    GtkEventController *release_ctrl = gtk_event_controller_key_new();
    g_signal_connect(release_ctrl, "key-released", G_CALLBACK(on_key_released), view);
    gtk_widget_add_controller(view, release_ctrl);
}
