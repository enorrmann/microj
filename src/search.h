#ifndef SEARCH_H
#define SEARCH_H

#include <gtk/gtk.h>

// Create the search overlay widget (a floating box) and attach it to the parent GtkOverlay
GtkWidget *search_overlay_create(GtkWidget *parent_overlay, gpointer main_window);

// Show the search overlay, reload project files, and grab keyboard focus
void search_overlay_show(GtkWidget *search_box);

// Hide the search overlay and return focus to the editor
void search_overlay_hide(GtkWidget *search_box);

// Check if search overlay is currently visible
gboolean search_overlay_is_visible(GtkWidget *search_box);

// Structure for scoring file search results
typedef struct {
    char *file_path;
    int score;
} SearchResult;

#endif // SEARCH_H
