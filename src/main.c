#include <gtk/gtk.h>
#include <ctype.h>
#include "editor.h"
#include "indexer.h"
#include "autocomplete.h"
#include "search.h"

// Forward declaration
void main_window_open_file(gpointer main_win_ptr, const char *file_path);

typedef struct {
    GtkWidget *window;
    GtkWidget *overlay;
    GtkWidget *notebook;
    GtkWidget *tree_view;
    GtkTreeStore *tree_store;
    GtkWidget *search_box;
    GtkWidget *status_bar_label;
    GtkWidget *sidebar_scroll;
    GtkWidget *header_bar;
    char *workspace_dir;
    GPtrArray *tabs; // Array of EditorTab*
} MainWindow;

static MainWindow *app_window = NULL;

// File browser selection response (single-click / arrow keys)
static void on_sidebar_cursor_changed(GtkTreeView *tree_view, gpointer user_data);

// Key pressed in main window controller (globally catches Ctrl+P, F12, etc.)
static gboolean on_window_key_pressed(GtkEventControllerKey *controller, guint keyval, guint keycode, GdkModifierType state, gpointer user_data);

// Open folder chooser response
static void on_folder_chooser_response(GtkNativeDialog *dialog, int response_id, gpointer user_data);

// Load files recursively into Sidebar GtkTreeStore
static void add_dir_to_store(GtkTreeStore *store, GtkTreeIter *parent, const char *dir_path);

// Helper to update tree view browser
static void sidebar_reload(MainWindow *main_win);

// Prototype of helpers
static void on_tab_close_clicked(GtkButton *btn, gpointer user_data);
static void close_tab_confirmed(MainWindow *main_win, EditorTab *tab);

// Called by editor.c whenever is_modified changes — updates the ● dot on the tab
static void on_tab_modified_cb(EditorTab *tab, gboolean is_modified, gpointer user_data) {
    GtkWidget *dot = GTK_WIDGET(user_data);
    gtk_widget_set_visible(dot, is_modified);
}

// Updates the status bar cursor coordinates
static void on_cursor_moved(GtkTextBuffer *buffer, GtkTextIter *location, GtkTextMark *mark, gpointer user_data) {
    MainWindow *main_win = (MainWindow *)user_data;
    GtkTextMark *insert_mark = gtk_text_buffer_get_insert(buffer);
    if (mark == insert_mark) {
        GtkTextIter iter;
        gtk_text_buffer_get_iter_at_mark(buffer, &iter, insert_mark);
        int line = gtk_text_iter_get_line(&iter) + 1;
        int col = gtk_text_iter_get_line_offset(&iter) + 1;

        int page_num = gtk_notebook_get_current_page(GTK_NOTEBOOK(main_win->notebook));
        GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(main_win->notebook), page_num);
        char status_msg[256];
        if (page) {
            EditorTab *tab = g_object_get_data(G_OBJECT(page), "tab-data");
            const char *filename = tab->file_path ? strrchr(tab->file_path, '/') : NULL;
            filename = filename ? filename + 1 : (tab->file_path ? tab->file_path : "Untitled");
            g_snprintf(status_msg, sizeof(status_msg), "  %s  |  Line: %d, Col: %d  |  Language: Java", filename, line, col);
        } else {
            g_snprintf(status_msg, sizeof(status_msg), "  Line: %d, Col: %d", line, col);
        }
        gtk_label_set_text(GTK_LABEL(main_win->status_bar_label), status_msg);
    }
}

// Helper to retrieve the word under the cursor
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

    GtkTextIter word_end = cursor;
    while (TRUE) {
        gunichar c = gtk_text_iter_get_char(&word_end);
        if (isalnum(c) || c == '_') {
            if (!gtk_text_iter_forward_char(&word_end)) break;
        } else {
            break;
        }
    }

    return gtk_text_iter_get_text(&word_start, &word_end);
}

// Jump to symbol definition
static void main_window_jump_to_definition(MainWindow *main_win, Symbol *def) {
    if (!def) return;
    
    // 1. Open the file containing the definition
    main_window_open_file(main_win, def->file_path);

    // 2. Locate the active tab
    int page_num = gtk_notebook_get_current_page(GTK_NOTEBOOK(main_win->notebook));
    GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(main_win->notebook), page_num);
    if (!page) return;

    EditorTab *tab = g_object_get_data(G_OBJECT(page), "tab-data");
    if (!tab) return;

    // 3. Move cursor to the definition line
    GtkTextIter line_iter;
    gtk_text_buffer_get_iter_at_line(GTK_TEXT_BUFFER(tab->buffer), &line_iter, def->line - 1);
    gtk_text_buffer_place_cursor(GTK_TEXT_BUFFER(tab->buffer), &line_iter);

    // 4. Center viewport around that line
    GtkTextMark *insert_mark = gtk_text_buffer_get_insert(GTK_TEXT_BUFFER(tab->buffer));
    gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(tab->view), insert_mark, 0.0, TRUE, 0.5, 0.5);
    
    // Highlight definition row
    g_print("Jumping to definition of '%s' at %s:%d\n", def->name, def->file_path, def->line);
}

// Click callback (Ctrl + Click) inside editor views to Go to Definition
static void on_editor_clicked(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data) {
    MainWindow *main_win = (MainWindow *)user_data;
    GdkModifierType state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gesture));
    
    if (state & GDK_CONTROL_MASK) {
        GtkWidget *view = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
        GtkTextIter iter;
        int win_x = (int)x;
        int win_y = (int)y;
        
        gtk_text_view_window_to_buffer_coords(GTK_TEXT_VIEW(view), GTK_TEXT_WINDOW_WIDGET, win_x, win_y, &win_x, &win_y);
        gtk_text_view_get_iter_at_location(GTK_TEXT_VIEW(view), &iter, win_x, win_y);
        
        GtkTextIter word_start = iter;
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
        
        GtkTextIter word_end = iter;
        while (TRUE) {
            gunichar c = gtk_text_iter_get_char(&word_end);
            if (isalnum(c) || c == '_') {
                if (!gtk_text_iter_forward_char(&word_end)) break;
            } else {
                break;
            }
        }
        
        char *word = gtk_text_iter_get_text(&word_start, &word_end);
        if (word && strlen(word) > 0) {
            int page_num = gtk_notebook_get_current_page(GTK_NOTEBOOK(main_win->notebook));
            GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(main_win->notebook), page_num);
            if (page) {
                EditorTab *tab = g_object_get_data(G_OBJECT(page), "tab-data");
                Symbol *def = indexer_lookup_definition(word, tab->file_path);
                if (def) {
                    main_window_jump_to_definition(main_win, def);
                }
            }
            g_free(word);
        }
    }
}

// Global key controller bindings
static gboolean on_window_key_pressed(GtkEventControllerKey *controller, guint keyval, guint keycode, GdkModifierType state, gpointer user_data) {
    MainWindow *main_win = (MainWindow *)user_data;

    // F12: Go to Definition
    if (keyval == GDK_KEY_F12) {
        int page_num = gtk_notebook_get_current_page(GTK_NOTEBOOK(main_win->notebook));
        GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(main_win->notebook), page_num);
        if (page) {
            EditorTab *tab = g_object_get_data(G_OBJECT(page), "tab-data");
            char *word = get_word_under_cursor(GTK_TEXT_VIEW(tab->view), NULL);
            if (word && strlen(word) > 0) {
                Symbol *def = indexer_lookup_definition(word, tab->file_path);
                if (def) {
                    main_window_jump_to_definition(main_win, def);
                }
                g_free(word);
            }
        }
        return TRUE;
    }

    // Ctrl+P: Sublime Goto Anything overlay search
    if (keyval == GDK_KEY_p && (state & GDK_CONTROL_MASK)) {
        if (search_overlay_is_visible(main_win->search_box)) {
            search_overlay_hide(main_win->search_box);
        } else {
            search_overlay_show(main_win->search_box);
        }
        return TRUE;
    }

    // Ctrl+S: Save file
    if (keyval == GDK_KEY_s && (state & GDK_CONTROL_MASK)) {
        int page_num = gtk_notebook_get_current_page(GTK_NOTEBOOK(main_win->notebook));
        GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(main_win->notebook), page_num);
        if (page) {
            EditorTab *tab = g_object_get_data(G_OBJECT(page), "tab-data");
            if (editor_tab_save(tab)) {
                g_print("File saved successfully: %s\n", tab->file_path);
            }
        }
        return TRUE;
    }

    return FALSE;
}

void main_window_open_file(gpointer main_win_ptr, const char *file_path) {
    MainWindow *main_win = (MainWindow *)main_win_ptr;
    if (!file_path) return;

    // Check if the file is already open in a tab
    for (guint i = 0; i < main_win->tabs->len; i++) {
        EditorTab *existing = g_ptr_array_index(main_win->tabs, i);
        if (existing->file_path && strcmp(existing->file_path, file_path) == 0) {
            // Find page index and switch
            int page_idx = gtk_notebook_page_num(GTK_NOTEBOOK(main_win->notebook), existing->box);
            gtk_notebook_set_current_page(GTK_NOTEBOOK(main_win->notebook), page_idx);
            return;
        }
    }

    // Load and create new editor tab
    EditorTab *tab = editor_tab_new(file_path);
    g_ptr_array_add(main_win->tabs, tab);

    // Create custom tab header box with Close Button
    GtkWidget *tab_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);

    const char *filename = strrchr(file_path, '/');
    filename = filename ? filename + 1 : file_path;

    // ● modified dot — hidden until buffer is dirtied
    GtkWidget *dot = gtk_label_new("●");
    gtk_widget_add_css_class(dot, "tab-modified-dot");
    gtk_widget_set_visible(dot, FALSE);

    GtkWidget *lbl = gtk_label_new(filename);
    gtk_widget_add_css_class(lbl, "tab-title-label");

    GtkWidget *btn = gtk_button_new_with_label("×");
    gtk_widget_add_css_class(btn, "tab-close-btn");
    gtk_button_set_has_frame(GTK_BUTTON(btn), FALSE);

    gtk_box_append(GTK_BOX(tab_box), dot);
    gtk_box_append(GTK_BOX(tab_box), lbl);
    gtk_box_append(GTK_BOX(tab_box), btn);

    // Wire the modified callback so ● appears/disappears automatically
    tab->on_modified = on_tab_modified_cb;
    tab->on_modified_data = dot;

    // Store tab data ref
    g_object_set_data(G_OBJECT(tab_box), "tab-ref", tab);
    g_object_set_data(G_OBJECT(tab->box), "tab-data", tab);

    // Close button callback
    g_signal_connect(btn, "clicked", G_CALLBACK(on_tab_close_clicked), tab_box);

    // Append to GtkNotebook
    gtk_notebook_append_page(GTK_NOTEBOOK(main_win->notebook), tab->box, tab_box);

    // Switch to new tab
    int page_idx = gtk_notebook_page_num(GTK_NOTEBOOK(main_win->notebook), tab->box);
    gtk_notebook_set_current_page(GTK_NOTEBOOK(main_win->notebook), page_idx);

    // Store file path on the view so autocomplete can prioritize local symbols
    g_object_set_data_full(G_OBJECT(tab->view), "file-path", g_strdup(file_path), g_free);

    // Attach Autocomplete
    autocomplete_attach(tab->view);

    // Attach local key events directly to this view too for standard F12 definitions
    GtkEventController *view_key_ctrl = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(view_key_ctrl, GTK_PHASE_CAPTURE);
    g_signal_connect(view_key_ctrl, "key-pressed", G_CALLBACK(on_window_key_pressed), main_win);
    gtk_widget_add_controller(tab->view, view_key_ctrl);

    // Ctrl+Click definition tracking
    GtkGesture *click_gest = gtk_gesture_click_new();
    g_signal_connect(click_gest, "pressed", G_CALLBACK(on_editor_clicked), main_win);
    gtk_widget_add_controller(tab->view, GTK_EVENT_CONTROLLER(click_gest));

    // Connect cursor-changed status updater
    g_signal_connect(tab->buffer, "mark-set", G_CALLBACK(on_cursor_moved), main_win);
}

// Actually removes the tab after confirmation
static void close_tab_confirmed(MainWindow *main_win, EditorTab *tab) {
    int idx = gtk_notebook_page_num(GTK_NOTEBOOK(main_win->notebook), tab->box);
    if (idx != -1)
        gtk_notebook_remove_page(GTK_NOTEBOOK(main_win->notebook), idx);
    g_ptr_array_remove(main_win->tabs, tab);
    editor_tab_free(tab);
}

typedef struct { MainWindow *main_win; EditorTab *tab; } CloseCtx;

static void on_close_dialog_response(GtkDialog *dialog, int response, gpointer user_data) {
    CloseCtx *ctx = (CloseCtx *)user_data;
    if (response == GTK_RESPONSE_ACCEPT) {        // Save & Close
        editor_tab_save(ctx->tab);
        close_tab_confirmed(ctx->main_win, ctx->tab);
    } else if (response == GTK_RESPONSE_REJECT) { // Discard
        close_tab_confirmed(ctx->main_win, ctx->tab);
    }
    // GTK_RESPONSE_CANCEL / delete-event: do nothing
    gtk_window_destroy(GTK_WINDOW(dialog));
    g_free(ctx);
}

static void on_tab_close_clicked(GtkButton *btn, gpointer user_data) {
    GtkWidget *tab_box = GTK_WIDGET(user_data);
    EditorTab *tab = g_object_get_data(G_OBJECT(tab_box), "tab-ref");
    if (!tab) return;

    MainWindow *main_win = app_window;

    if (tab->is_modified) {
        const char *fname = tab->file_path ? strrchr(tab->file_path, '/') : NULL;
        fname = fname ? fname + 1 : (tab->file_path ? tab->file_path : "Untitled");
        char msg[512];
        g_snprintf(msg, sizeof(msg), "'%s' tiene cambios sin guardar.\n¿Qué deseas hacer?", fname);

        GtkWidget *dialog = gtk_message_dialog_new(
            GTK_WINDOW(main_win->window),
            GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
            GTK_MESSAGE_WARNING,
            GTK_BUTTONS_NONE,
            "%s", msg);
        gtk_window_set_title(GTK_WINDOW(dialog), "Cambios sin guardar");
        gtk_dialog_add_button(GTK_DIALOG(dialog), "Cancelar",       GTK_RESPONSE_CANCEL);
        gtk_dialog_add_button(GTK_DIALOG(dialog), "Descartar",      GTK_RESPONSE_REJECT);
        gtk_dialog_add_button(GTK_DIALOG(dialog), "Guardar y cerrar", GTK_RESPONSE_ACCEPT);
        gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);

        CloseCtx *ctx = g_new0(CloseCtx, 1);
        ctx->main_win = main_win;
        ctx->tab = tab;
        g_signal_connect(dialog, "response", G_CALLBACK(on_close_dialog_response), ctx);
        gtk_window_present(GTK_WINDOW(dialog));
    } else {
        close_tab_confirmed(main_win, tab);
    }
}

// Window close-request: block if any tab has unsaved changes
typedef struct { MainWindow *main_win; int remaining; } WinCloseCtx;

static void on_win_close_dialog_response(GtkDialog *dialog, int response, gpointer user_data) {
    WinCloseCtx *ctx = (WinCloseCtx *)user_data;
    gtk_window_destroy(GTK_WINDOW(dialog));

    if (response == GTK_RESPONSE_ACCEPT) {
        // Save all modified tabs, then destroy window
        for (guint i = 0; i < ctx->main_win->tabs->len; i++) {
            EditorTab *tab = g_ptr_array_index(ctx->main_win->tabs, i);
            if (tab->is_modified)
                editor_tab_save(tab);
        }
        gtk_window_destroy(GTK_WINDOW(ctx->main_win->window));
    } else if (response == GTK_RESPONSE_REJECT) {
        // Discard all — just close
        gtk_window_destroy(GTK_WINDOW(ctx->main_win->window));
    }
    // GTK_RESPONSE_CANCEL: do nothing, keep window open
    g_free(ctx);
}

static gboolean on_window_close_request(GtkWindow *window, gpointer user_data) {
    MainWindow *main_win = (MainWindow *)user_data;

    // Count dirty tabs
    int dirty = 0;
    for (guint i = 0; i < main_win->tabs->len; i++) {
        EditorTab *tab = g_ptr_array_index(main_win->tabs, i);
        if (tab->is_modified) dirty++;
    }

    if (dirty == 0) return FALSE; // No unsaved changes — allow close

    char msg[256];
    g_snprintf(msg, sizeof(msg),
               "Hay %d archivo%s con cambios sin guardar.\n¿Qué deseas hacer?",
               dirty, dirty == 1 ? "" : "s");

    GtkWidget *dialog = gtk_message_dialog_new(
        window,
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_WARNING,
        GTK_BUTTONS_NONE,
        "%s", msg);
    gtk_window_set_title(GTK_WINDOW(dialog), "Cambios sin guardar");
    gtk_dialog_add_button(GTK_DIALOG(dialog), "Cancelar",        GTK_RESPONSE_CANCEL);
    gtk_dialog_add_button(GTK_DIALOG(dialog), "Descartar todo",  GTK_RESPONSE_REJECT);
    gtk_dialog_add_button(GTK_DIALOG(dialog), "Guardar todo",    GTK_RESPONSE_ACCEPT);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);

    WinCloseCtx *ctx = g_new0(WinCloseCtx, 1);
    ctx->main_win = main_win;
    g_signal_connect(dialog, "response", G_CALLBACK(on_win_close_dialog_response), ctx);
    gtk_window_present(GTK_WINDOW(dialog));

    return TRUE; // Block the default close — dialog will handle it
}

// Workspace directory recursive tree store builder
static void add_dir_to_store(GtkTreeStore *store, GtkTreeIter *parent, const char *dir_path) {
    GDir *dir = g_dir_open(dir_path, 0, NULL);
    if (!dir) return;

    const char *name;
    while ((name = g_dir_read_name(dir))) {
        if (name[0] == '.') continue;
        if (strcmp(name, "build") == 0 || strcmp(name, "target") == 0 || 
            strcmp(name, "out") == 0 || strcmp(name, "gradle") == 0) continue;

        char *full_path = g_build_filename(dir_path, name, NULL);
        gboolean is_dir = g_file_test(full_path, G_FILE_TEST_IS_DIR);

        const char *icon_name = is_dir ? "folder" : (g_str_has_suffix(name, ".java") ? "text-x-source" : "text-x-generic");

        GtkTreeIter child;
        gtk_tree_store_append(store, &child, parent);
        gtk_tree_store_set(store, &child,
                           0, name,
                           1, full_path,
                           2, is_dir,
                           3, icon_name,
                           -1);

        if (is_dir) {
            add_dir_to_store(store, &child, full_path);
        }
        g_free(full_path);
    }
    g_dir_close(dir);
}

static void sidebar_reload(MainWindow *main_win) {
    gtk_tree_store_clear(main_win->tree_store);
    if (!main_win->workspace_dir) return;

    add_dir_to_store(main_win->tree_store, NULL, main_win->workspace_dir);
}

static void on_sidebar_cursor_changed(GtkTreeView *tree_view, gpointer user_data) {
    MainWindow *main_win = (MainWindow *)user_data;
    GtkTreeSelection *selection = gtk_tree_view_get_selection(tree_view);
    GtkTreeModel *model;
    GtkTreeIter iter;

    if (gtk_tree_selection_get_selected(selection, &model, &iter)) {
        char *full_path;
        gboolean is_dir;
        gtk_tree_model_get(model, &iter, 1, &full_path, 2, &is_dir, -1);

        if (!is_dir) {
            main_window_open_file(main_win, full_path);
        }
        g_free(full_path);
    }
}

// Folder selected response
static void on_folder_chooser_response(GtkNativeDialog *dialog, int response_id, gpointer user_data) {
    MainWindow *main_win = (MainWindow *)user_data;

    if (response_id == GTK_RESPONSE_ACCEPT) {
        GFile *folder = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(dialog));
        if (folder) {
            g_free(main_win->workspace_dir);
            main_win->workspace_dir = g_file_get_path(folder);
            g_object_unref(folder);

            // Re-scan workspace indexer
            indexer_scan_directory(main_win->workspace_dir);
            
            // Reload sidebar explorer
            sidebar_reload(main_win);

            // Set title with workspace folder
            char title[512];
            g_snprintf(title, sizeof(title), "MicroJEditor - %s", main_win->workspace_dir);
            gtk_window_set_title(GTK_WINDOW(main_win->window), title);
        }
    }
    g_object_unref(dialog);
}

// Action for clicking Open Folder
static void on_open_folder_clicked(GtkButton *btn, gpointer user_data) {
    MainWindow *main_win = (MainWindow *)user_data;
    GtkFileChooserNative *chooser = gtk_file_chooser_native_new(
        "Choose Workspace Folder",
        GTK_WINDOW(main_win->window),
        GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
        "Select Workspace",
        "Cancel"
    );
    g_signal_connect(chooser, "response", G_CALLBACK(on_folder_chooser_response), main_win);
    gtk_native_dialog_show(GTK_NATIVE_DIALOG(chooser));
}

// Action to toggle sidebar visibility
static void on_toggle_sidebar_clicked(GtkButton *btn, gpointer user_data) {
    MainWindow *main_win = (MainWindow *)user_data;
    gboolean is_visible = gtk_widget_get_visible(main_win->sidebar_scroll);
    gtk_widget_set_visible(main_win->sidebar_scroll, !is_visible);
}

// Load CSS global style sheet
static void load_css(void) {
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_path(provider, "src/style.css");
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_USER
    );
    g_object_unref(provider);
}

// Build primary window layout
static void create_main_window(GtkApplication *app, const char *initial_dir) {
    MainWindow *main_win = g_new0(MainWindow, 1);
    app_window = main_win;
    main_win->tabs = g_ptr_array_new();
    main_win->workspace_dir = initial_dir ? g_strdup(initial_dir) : g_get_current_dir();

    // 1. Create main window
    main_win->window = gtk_application_window_new(app);
    gtk_window_set_default_size(GTK_WINDOW(main_win->window), 1080, 720);
    
    char win_title[512];
    g_snprintf(win_title, sizeof(win_title), "MicroJEditor - %s", main_win->workspace_dir);
    gtk_window_set_title(GTK_WINDOW(main_win->window), win_title);

    // 2. Custom header bar (modern title bar styling)
    main_win->header_bar = gtk_header_bar_new();
    gtk_window_set_titlebar(GTK_WINDOW(main_win->window), main_win->header_bar);

    GtkWidget *btn_folder = gtk_button_new_from_icon_name("folder-open-symbolic");
    gtk_widget_set_tooltip_text(btn_folder, "Open Folder Workspace");
    g_signal_connect(btn_folder, "clicked", G_CALLBACK(on_open_folder_clicked), main_win);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(main_win->header_bar), btn_folder);

    GtkWidget *btn_sidebar = gtk_button_new_from_icon_name("sidebar-show-symbolic");
    if (!btn_sidebar) {
        btn_sidebar = gtk_button_new_with_label("Sidebar");
    }
    gtk_widget_set_tooltip_text(btn_sidebar, "Toggle Sidebar browser");
    g_signal_connect(btn_sidebar, "clicked", G_CALLBACK(on_toggle_sidebar_clicked), main_win);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(main_win->header_bar), btn_sidebar);

    GtkWidget *lbl_shortcut = gtk_label_new("  Ctrl+P (Search files)  |  F12 (Go to Definition)");
    gtk_widget_add_css_class(lbl_shortcut, "header-shortcut-label");
    gtk_header_bar_pack_end(GTK_HEADER_BAR(main_win->header_bar), lbl_shortcut);

    // 3. Overlay wrapping layout for the Ctrl+P popup search container
    main_win->overlay = gtk_overlay_new();
    gtk_window_set_child(GTK_WINDOW(main_win->window), main_win->overlay);

    // 4. Primary outer VBox container
    GtkWidget *main_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_overlay_set_child(GTK_OVERLAY(main_win->overlay), main_vbox);

    // 5. Horizontal split pane
    GtkWidget *main_paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_position(GTK_PANED(main_paned), 220); // Width of sidebar
    gtk_widget_set_hexpand(main_paned, TRUE);
    gtk_widget_set_vexpand(main_paned, TRUE);
    gtk_box_append(GTK_BOX(main_vbox), main_paned);

    // 6. Sidebar file explorer container
    main_win->sidebar_scroll = gtk_scrolled_window_new();
    gtk_widget_add_css_class(main_win->sidebar_scroll, "sidebar-container");
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(main_win->sidebar_scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_paned_set_start_child(GTK_PANED(main_paned), main_win->sidebar_scroll);

    // GtkTreeStore for directory items
    // Col 0: Display Name, Col 1: Full Path, Col 2: Is Directory, Col 3: Icon Name
    main_win->tree_store = gtk_tree_store_new(4, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_BOOLEAN, G_TYPE_STRING);
    main_win->tree_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(main_win->tree_store));
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(main_win->tree_view), FALSE);
    gtk_widget_add_css_class(main_win->tree_view, "sidebar-tree");
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(main_win->sidebar_scroll), main_win->tree_view);

    // Sidebar columns
    GtkTreeViewColumn *col = gtk_tree_view_column_new();
    
    // Icon renderer
    GtkCellRenderer *icon_render = gtk_cell_renderer_pixbuf_new();
    gtk_tree_view_column_pack_start(col, icon_render, FALSE);
    gtk_tree_view_column_add_attribute(col, icon_render, "icon-name", 3);

    // Text renderer
    GtkCellRenderer *txt_render = gtk_cell_renderer_text_new();
    gtk_tree_view_column_pack_start(col, txt_render, TRUE);
    gtk_tree_view_column_add_attribute(col, txt_render, "text", 0);

    gtk_tree_view_append_column(GTK_TREE_VIEW(main_win->tree_view), col);
    g_signal_connect(main_win->tree_view, "cursor-changed", G_CALLBACK(on_sidebar_cursor_changed), main_win);

    // 7. Right panel editor tab manager (GtkNotebook)
    main_win->notebook = gtk_notebook_new();
    gtk_widget_add_css_class(main_win->notebook, "main-notebook");
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(main_win->notebook), TRUE);
    gtk_notebook_set_show_border(GTK_NOTEBOOK(main_win->notebook), FALSE);
    gtk_paned_set_end_child(GTK_PANED(main_paned), main_win->notebook);

    // 8. Status bar at the bottom
    GtkWidget *status_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(status_bar, "status-bar");
    gtk_widget_set_size_request(status_bar, -1, 24);
    gtk_box_append(GTK_BOX(main_vbox), status_bar);

    main_win->status_bar_label = gtk_label_new("  Welcome to MicroJEditor. Open a workspace folder or press Ctrl+P.");
    gtk_widget_add_css_class(main_win->status_bar_label, "status-label");
    gtk_box_append(GTK_BOX(status_bar), main_win->status_bar_label);

    // 9. Floating fuzzy search overlay creation
    main_win->search_box = search_overlay_create(main_win->overlay, main_win);

    // 10. Load Styles and workspace indexer
    load_css();
    indexer_scan_directory(main_win->workspace_dir);
    sidebar_reload(main_win);

    // 11. Bind global window keys
    GtkEventController *win_key_ctrl = gtk_event_controller_key_new();
    g_signal_connect(win_key_ctrl, "key-pressed", G_CALLBACK(on_window_key_pressed), main_win);
    gtk_widget_add_controller(main_win->window, win_key_ctrl);

    // 12. Warn before closing the window if any tab has unsaved changes
    g_signal_connect(main_win->window, "close-request", G_CALLBACK(on_window_close_request), main_win);

    // Show window
    gtk_window_present(GTK_WINDOW(main_win->window));
}

static void on_activate(GtkApplication *app, gpointer user_data) {
    create_main_window(app, (const char *)user_data);
}

int main(int argc, char *argv[]) {
    // Determine initial workspace directory
    char *initial_dir = NULL;
    if (argc > 1) {
        if (g_file_test(argv[1], G_FILE_TEST_IS_DIR)) {
            initial_dir = argv[1];
        }
    }

    GtkApplication *app = gtk_application_new("org.antigravity.microjeditor", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), initial_dir);

    int status = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);

    // Cleanup globals
    indexer_clear();

    return status;
}
