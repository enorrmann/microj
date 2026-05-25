#include "search.h"
#include "indexer.h"
#include <string.h>
#include <ctype.h>

// Prototype of the open file function defined in main.c
extern void main_window_open_file(gpointer main_win, const char *path);

// Fuzzy match algorithm
static int fuzzy_match(const char *str, const char *pattern) {
    if (!pattern || strlen(pattern) == 0) return 100;
    if (!str) return 0;

    int str_len = (int)strlen(str);
    int pat_len = (int)strlen(pattern);
    int str_idx = 0;
    int pat_idx = 0;

    int score = 100;
    int gaps = 0;
    int consecutive_matches = 0;

    while (pat_idx < pat_len && str_idx < str_len) {
        char s_char = tolower((unsigned char)str[str_idx]);
        char p_char = tolower((unsigned char)pattern[pat_idx]);

        if (s_char == p_char) {
            consecutive_matches++;
            score += consecutive_matches * 5;

            // Boundary match bonus (after slash, dot, underscore, or capitals)
            if (str_idx == 0 || str[str_idx - 1] == '/' || str[str_idx - 1] == '.' || 
                str[str_idx - 1] == '_' || isupper((unsigned char)str[str_idx])) {
                score += 40;
            }

            pat_idx++;
        } else {
            consecutive_matches = 0;
            gaps++;
            score -= 2; // Penalty for mismatch gaps
        }
        str_idx++;
    }

    if (pat_idx < pat_len) {
        return 0; // Not a complete subsequence match
    }

    // Basename match bonus (matching file name itself, not folder tree)
    const char *basename = strrchr(str, '/');
    if (basename) {
        basename++;
        gchar *low_base = g_ascii_strdown(basename, -1);
        gchar *low_pat = g_ascii_strdown(pattern, -1);
        if (strstr(low_base, low_pat)) {
            score += 60;
        }
        g_free(low_base);
        g_free(low_pat);
    }

    return score;
}

// Compare function for sorting results
static int compare_results(const SearchResult *a, const SearchResult *b) {
    return b->score - a->score;
}

// Update the list of results based on current search entry text
static void update_search_results(GtkWidget *search_box, const char *query) {
    GtkWidget *list_box = GTK_WIDGET(g_object_get_data(G_OBJECT(search_box), "list_box"));
    if (!list_box) return;

    // Clear list box
    GtkWidget *child = gtk_widget_get_first_child(list_box);
    while (child) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_list_box_remove(GTK_LIST_BOX(list_box), child);
        child = next;
    }

    if (!project_files || project_files->len == 0) {
        GtkWidget *lbl = gtk_label_new("No Java files indexed in project");
        gtk_widget_add_css_class(lbl, "search-empty-label");
        gtk_list_box_append(GTK_LIST_BOX(list_box), lbl);
        return;
    }

    // Match and score
    GArray *results = g_array_new(FALSE, FALSE, sizeof(SearchResult));
    for (guint i = 0; i < project_files->len; i++) {
        char *path = g_ptr_array_index(project_files, i);
        int score = fuzzy_match(path, query);
        if (score > 0) {
            SearchResult res = { path, score };
            g_array_append_val(results, res);
        }
    }

    // Sort by score
    g_array_sort(results, (GCompareFunc)compare_results);

    // Append top 10 items
    int limit = MIN((int)results->len, 10);
    for (int i = 0; i < limit; i++) {
        SearchResult res = g_array_index(results, SearchResult, i);

        GtkWidget *row_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_margin_start(row_box, 8);
        gtk_widget_set_margin_end(row_box, 8);
        gtk_widget_set_margin_top(row_box, 6);
        gtk_widget_set_margin_bottom(row_box, 6);

        // Get only filename for top display
        const char *filename = strrchr(res.file_path, '/');
        filename = filename ? filename + 1 : res.file_path;

        GtkWidget *lbl_filename = gtk_label_new(filename);
        gtk_widget_add_css_class(lbl_filename, "search-item-title");
        gtk_label_set_xalign(GTK_LABEL(lbl_filename), 0.0);

        GtkWidget *lbl_path = gtk_label_new(res.file_path);
        gtk_widget_add_css_class(lbl_path, "search-item-path");
        gtk_label_set_xalign(GTK_LABEL(lbl_path), 0.0);

        gtk_box_append(GTK_BOX(row_box), lbl_filename);
        gtk_box_append(GTK_BOX(row_box), lbl_path);

        GtkWidget *row = gtk_list_box_row_new();
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), row_box);
        g_object_set_data_full(G_OBJECT(row), "file-path", g_strdup(res.file_path), g_free);

        gtk_list_box_append(GTK_LIST_BOX(list_box), row);
    }

    g_array_free(results, TRUE);

    // Select the first item
    GtkListBoxRow *first = gtk_list_box_get_row_at_index(GTK_LIST_BOX(list_box), 0);
    if (first) {
        gtk_list_box_select_row(GTK_LIST_BOX(list_box), first);
    }
}

// search entry changed callback
static void on_search_entry_changed(GtkSearchEntry *entry, gpointer user_data) {
    GtkWidget *search_box = GTK_WIDGET(user_data);
    const char *text = gtk_editable_get_text(GTK_EDITABLE(entry));
    update_search_results(search_box, text);
}

// Key interception inside search entry (Arrow navigation, Enter, Esc)
static gboolean on_search_key_pressed(GtkEventControllerKey *controller, guint keyval, guint keycode, GdkModifierType state, gpointer user_data) {
    GtkWidget *search_box = GTK_WIDGET(user_data);
    GtkWidget *list_box = GTK_WIDGET(g_object_get_data(G_OBJECT(search_box), "list_box"));
    gpointer main_win = g_object_get_data(G_OBJECT(search_box), "main_window");

    if (keyval == GDK_KEY_Escape) {
        search_overlay_hide(search_box);
        return TRUE;
    }

    if (keyval == GDK_KEY_Down) {
        GtkListBoxRow *sel = gtk_list_box_get_selected_row(GTK_LIST_BOX(list_box));
        int idx = sel ? gtk_list_box_row_get_index(sel) : -1;
        GtkListBoxRow *next = gtk_list_box_get_row_at_index(GTK_LIST_BOX(list_box), idx + 1);
        if (next) {
            gtk_list_box_select_row(GTK_LIST_BOX(list_box), next);
        }
        return TRUE;
    }

    if (keyval == GDK_KEY_Up) {
        GtkListBoxRow *sel = gtk_list_box_get_selected_row(GTK_LIST_BOX(list_box));
        int idx = sel ? gtk_list_box_row_get_index(sel) : -1;
        if (idx > 0) {
            GtkListBoxRow *prev = gtk_list_box_get_row_at_index(GTK_LIST_BOX(list_box), idx - 1);
            if (prev) {
                gtk_list_box_select_row(GTK_LIST_BOX(list_box), prev);
            }
        }
        return TRUE;
    }

    if (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter) {
        GtkListBoxRow *sel = gtk_list_box_get_selected_row(GTK_LIST_BOX(list_box));
        if (sel) {
            const char *file_path = g_object_get_data(G_OBJECT(sel), "file-path");
            if (file_path) {
                main_window_open_file(main_win, file_path);
            }
        }
        search_overlay_hide(search_box);
        return TRUE;
    }

    return FALSE;
}

GtkWidget *search_overlay_create(GtkWidget *parent_overlay, gpointer main_window) {
    GtkWidget *search_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(search_box, "search-overlay-box");
    
    // Layout centering matching Sublime floating palette
    gtk_widget_set_halign(search_box, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(search_box, GTK_ALIGN_START);
    gtk_widget_set_margin_top(search_box, 30);
    gtk_widget_set_size_request(search_box, 500, -1);

    GtkWidget *entry = gtk_search_entry_new();
    gtk_widget_add_css_class(entry, "search-entry");
    gtk_widget_set_margin_start(entry, 8);
    gtk_widget_set_margin_end(entry, 8);
    gtk_widget_set_margin_top(entry, 8);
    gtk_widget_set_margin_bottom(entry, 8);
    g_object_set(entry, "placeholder-text", "Search files (fuzzy)...", NULL);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(scroll, -1, 220);

    GtkWidget *list_box = gtk_list_box_new();
    gtk_widget_add_css_class(list_box, "search-list");
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list_box), GTK_SELECTION_SINGLE);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), list_box);
    gtk_box_append(GTK_BOX(search_box), entry);
    gtk_box_append(GTK_BOX(search_box), scroll);

    // Save refs for easy retrieval
    g_object_set_data(G_OBJECT(search_box), "entry", entry);
    g_object_set_data(G_OBJECT(search_box), "list_box", list_box);
    g_object_set_data(G_OBJECT(search_box), "main_window", main_window);

    // Hook events
    g_signal_connect(entry, "search-changed", G_CALLBACK(on_search_entry_changed), search_box);
    
    GtkEventController *key_ctrl = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(key_ctrl, GTK_PHASE_CAPTURE);
    g_signal_connect(key_ctrl, "key-pressed", G_CALLBACK(on_search_key_pressed), search_box);
    gtk_widget_add_controller(entry, key_ctrl);

    // Add to main layout overlay
    gtk_overlay_add_overlay(GTK_OVERLAY(parent_overlay), search_box);
    gtk_widget_set_visible(search_box, FALSE);

    return search_box;
}

void search_overlay_show(GtkWidget *search_box) {
    if (!search_box) return;

    GtkWidget *entry = GTK_WIDGET(g_object_get_data(G_OBJECT(search_box), "entry"));
    
    // Clear previous search and update
    gtk_editable_set_text(GTK_EDITABLE(entry), "");
    update_search_results(search_box, "");

    gtk_widget_set_visible(search_box, TRUE);
    gtk_widget_grab_focus(entry);
}

void search_overlay_hide(GtkWidget *search_box) {
    if (!search_box) return;
    gtk_widget_set_visible(search_box, FALSE);
}

gboolean search_overlay_is_visible(GtkWidget *search_box) {
    return search_box && gtk_widget_get_visible(search_box);
}
