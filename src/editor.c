#include "editor.h"
#include "indexer.h"
#include <string.h>
#include <graphene.h>
#include <cairo.h>

static void on_view_snapshot(GtkWidget *widget, GtkSnapshot *snapshot, gpointer user_data);

static void on_buffer_changed(GtkTextBuffer *buffer, gpointer user_data) {
    EditorTab *tab = (EditorTab *)user_data;
    if (!tab->is_modified) {
        tab->is_modified = TRUE;
        if (tab->on_modified)
            tab->on_modified(tab, TRUE, tab->on_modified_data);
    }
}

static gboolean on_draw_bg(GtkWidget *widget, cairo_t *cr, gpointer user_data) {
    GtkAllocation alloc;
    gtk_widget_get_allocation(widget, &alloc);
    cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
    cairo_rectangle(cr, 0, 0, alloc.width, alloc.height);
    cairo_fill(cr);
    return TRUE;
}

EditorTab *editor_tab_new(const char *file_path) {
    EditorTab *tab = g_new0(EditorTab, 1);
    tab->is_modified = FALSE;

    // 1. Create containers
    tab->box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    tab->scrolled = gtk_scrolled_window_new();
    gtk_widget_add_css_class(tab->scrolled, "editor-scrolled");
    gtk_widget_set_hexpand(tab->scrolled, TRUE);
    gtk_widget_set_vexpand(tab->scrolled, TRUE);

    // 2. Create GtkSourceBuffer and GtkSourceView
    tab->buffer = gtk_source_buffer_new(NULL);
    // Ensure no gtksourceview style scheme is applied so CSS controls background
    gtk_source_buffer_set_style_scheme(GTK_SOURCE_BUFFER(tab->buffer), NULL);
    tab->view = gtk_source_view_new_with_buffer(tab->buffer);
    
    // Add custom CSS class to the editor view
    gtk_widget_add_css_class(tab->view, "editor-view");

    // Connect snapshot to paint a solid background behind the view
    g_signal_connect(tab->view, "snapshot", G_CALLBACK(on_view_snapshot), NULL);

    // 3. Configure Editor Preferences
    gtk_source_view_set_show_line_numbers(GTK_SOURCE_VIEW(tab->view), TRUE);
    gtk_source_view_set_highlight_current_line(GTK_SOURCE_VIEW(tab->view), FALSE);
    gtk_source_view_set_show_right_margin(GTK_SOURCE_VIEW(tab->view), TRUE);
    gtk_source_view_set_right_margin_position(GTK_SOURCE_VIEW(tab->view), 120);
    gtk_source_view_set_tab_width(GTK_SOURCE_VIEW(tab->view), 4);
    gtk_source_view_set_auto_indent(GTK_SOURCE_VIEW(tab->view), TRUE);
    gtk_source_view_set_insert_spaces_instead_of_tabs(GTK_SOURCE_VIEW(tab->view), TRUE);
    gtk_source_view_set_smart_backspace(GTK_SOURCE_VIEW(tab->view), TRUE);
    

    // 5. Do not apply a gtksourceview style scheme here so CSS rules
    // can control the background color. Applying a scheme often overrides
    // widget CSS and can introduce lighter background bands.

    // 6. Connect widgets
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(tab->scrolled), tab->view);

    // Create a drawing area to paint a solid black background behind the editor
    GtkWidget *bg = gtk_drawing_area_new();
    gtk_widget_set_hexpand(bg, TRUE);
    gtk_widget_set_vexpand(bg, TRUE);
    g_signal_connect(bg, "draw", G_CALLBACK(on_draw_bg), NULL);

    // Use an overlay so the scrolled editor sits above the background drawing area
    GtkWidget *overlay = gtk_overlay_new();
    gtk_widget_set_hexpand(overlay, TRUE);
    gtk_widget_set_vexpand(overlay, TRUE);
    gtk_overlay_set_child(GTK_OVERLAY(overlay), bg);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), tab->scrolled);

    gtk_box_append(GTK_BOX(tab->box), overlay);

    // Diagnostic: create a text tag that can force a background color for the buffer
    // We'll apply this tag in `editor_tab_load_file` to help identify where the gray comes from.
    GtkTextBuffer *textbuf = GTK_TEXT_BUFFER(tab->buffer);
    if (textbuf) {
        // Remove existing tag if present
        GtkTextTagTable *tt = gtk_text_buffer_get_tag_table(textbuf);
        if (tt && gtk_text_tag_table_lookup(tt, "diagnostic-bg") == NULL) {
         //   gtk_text_buffer_create_tag(textbuf, "diagnostic-bg", "background", "#ff0000", NULL);
        }
    }

    // Connect changed signal before initial load to prevent setting modified flag
    g_signal_connect(tab->buffer, "changed", G_CALLBACK(on_buffer_changed), tab);

    // 7. Load file if path provided
    if (file_path) {
        editor_tab_load_file(tab, file_path);
    } else {
        // Default syntax: Java
        GtkSourceLanguageManager *lang_mgr = gtk_source_language_manager_get_default();
        GtkSourceLanguage *lang = gtk_source_language_manager_get_language(lang_mgr, "java");
        if (lang) {
            gtk_source_buffer_set_language(tab->buffer, lang);
        }
        gtk_source_buffer_set_highlight_syntax(tab->buffer, TRUE);
    }

    return tab;
}

static void on_view_snapshot(GtkWidget *widget, GtkSnapshot *snapshot, gpointer user_data) {
    GdkRGBA color = {0.0, 0.0, 0.0, 1.0};
    int width = gtk_widget_get_allocated_width(widget);
    int height = gtk_widget_get_allocated_height(widget);
    graphene_rect_t rect;
    graphene_rect_init(&rect, 0.0f, 0.0f, (float)width, (float)height);
    gtk_snapshot_append_color(snapshot, &color, &rect);
}

gboolean editor_tab_load_file(EditorTab *tab, const char *file_path) {
    if (!tab || !file_path) return FALSE;

    gchar *contents = NULL;
    gsize length = 0;
    GError *error = NULL;

    // Load file contents
    if (!g_file_get_contents(file_path, &contents, &length, &error)) {
        g_warning("Error reading file '%s': %s", file_path, error->message);
        g_clear_error(&error);
        return FALSE;
    }

    // Block the changed signal during loading so we don't trigger modifications
    g_signal_handlers_block_by_func(tab->buffer, G_CALLBACK(on_buffer_changed), tab);

    // Set text in buffer
    gtk_text_buffer_set_text(GTK_TEXT_BUFFER(tab->buffer), contents, (gssize)length);
    g_free(contents);

    // Assign path
    g_free(tab->file_path);
    tab->file_path = g_strdup(file_path);
    tab->is_modified = FALSE;

    // Set appropriate syntax highlighting language
    GtkSourceLanguageManager *lang_mgr = gtk_source_language_manager_get_default();
    GtkSourceLanguage *lang = NULL;

    if (g_str_has_suffix(file_path, ".java")) {
        lang = gtk_source_language_manager_get_language(lang_mgr, "java");
    } else if (g_str_has_suffix(file_path, ".xml")) {
        lang = gtk_source_language_manager_get_language(lang_mgr, "xml");
    } else if (g_str_has_suffix(file_path, ".properties")) {
        lang = gtk_source_language_manager_get_language(lang_mgr, "properties");
    } else if (g_str_has_suffix(file_path, ".md")) {
        lang = gtk_source_language_manager_get_language(lang_mgr, "markdown");
    }

    if (lang) {
        gtk_source_buffer_set_language(tab->buffer, lang);
    }
    gtk_source_buffer_set_highlight_syntax(tab->buffer, TRUE);

    // Diagnostic: apply the red background tag over the entire buffer to test
    GtkTextIter start, end;
    GtkTextBuffer *textbuf = GTK_TEXT_BUFFER(tab->buffer);
    gtk_text_buffer_get_start_iter(textbuf, &start);
    gtk_text_buffer_get_end_iter(textbuf, &end);
    if (gtk_text_buffer_get_tag_table(textbuf) && gtk_text_tag_table_lookup(gtk_text_buffer_get_tag_table(textbuf), "diagnostic-bg")) {
       // gtk_text_buffer_apply_tag_by_name(textbuf, "diagnostic-bg", &start, &end);
    }

    // Unblock the changed signal
    g_signal_handlers_unblock_by_func(tab->buffer, G_CALLBACK(on_buffer_changed), tab);

    return TRUE;
}

gboolean editor_tab_save(EditorTab *tab) {
    if (!tab || !tab->file_path) return FALSE;

    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(GTK_TEXT_BUFFER(tab->buffer), &start, &end);
    char *text = gtk_text_buffer_get_text(GTK_TEXT_BUFFER(tab->buffer), &start, &end, FALSE);

    GError *error = NULL;
    if (!g_file_set_contents(tab->file_path, text, -1, &error)) {
        g_warning("Error saving file '%s': %s", tab->file_path, error->message);
        g_clear_error(&error);
        g_free(text);
        return FALSE;
    }

    g_free(text);
    tab->is_modified = FALSE;

    // Notify UI that file is now clean
    if (tab->on_modified)
        tab->on_modified(tab, FALSE, tab->on_modified_data);

    // Re-index this file in our symbol table upon save!
    indexer_index_file(tab->file_path);

    return TRUE;
}

void editor_tab_free(EditorTab *tab) {
    if (!tab) return;
    g_free(tab->file_path);
    g_free(tab);
}
