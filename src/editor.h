#ifndef EDITOR_H
#define EDITOR_H

#include <gtk/gtk.h>
#include <gtksourceview/gtksource.h>

typedef struct _EditorTab EditorTab;

// Called when is_modified state changes (TRUE=dirty, FALSE=clean after save)
typedef void (*TabModifiedCallback)(EditorTab *tab, gboolean is_modified, gpointer user_data);

struct _EditorTab {
    GtkWidget *box;               // Outer box containing the scrolled window
    GtkWidget *scrolled;          // Scroll container for the text view
    GtkWidget *view;              // GtkSourceView widget
    GtkSourceBuffer *buffer;      // GtkSourceBuffer for the editor
    char *file_path;              // Path to the open file (NULL for unsaved new file)
    gboolean is_modified;         // Has the buffer changed since last save?
    TabModifiedCallback on_modified;      // Notified when dirty state changes
    gpointer on_modified_data;           // User data for the callback
};

// Create a new editor tab (optionally loading a file)
EditorTab *editor_tab_new(const char *file_path);

// Save the content of an editor tab to disk
gboolean editor_tab_save(EditorTab *tab);

// Load a file into the tab buffer
gboolean editor_tab_load_file(EditorTab *tab, const char *file_path);

// Clean up and free an editor tab structure
void editor_tab_free(EditorTab *tab);

#endif // EDITOR_H
