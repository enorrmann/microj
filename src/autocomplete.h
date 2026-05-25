#ifndef AUTOCOMPLETE_H
#define AUTOCOMPLETE_H

#include <gtk/gtk.h>

// Initialize autocomplete system
void autocomplete_init(void);

// Attach autocompletion event controllers to a text view (called when a new tab is created)
void autocomplete_attach(GtkWidget *view);

// Hide autocomplete popup if open
void autocomplete_hide(void);

// Check if autocomplete popup is currently visible
gboolean autocomplete_is_visible(void);

#endif // AUTOCOMPLETE_H
