/*
 * main.c - Web: PureDarwin's web browser, a GTK3 window around WebKitGTK.
 *
 * The minimal built-in browser, there to get online and fetch a full
 * browser. It uses only the public GTK3 and webkit2gtk-4.1 API.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#include <gtk/gtk.h>
#include <webkit2/webkit2.h>
#include <glib-unix.h>
#include <mach-o/dyld.h>
#include <libproc.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>

#define APP_NAME "Web"
#define SEARCH_URL "https://duckduckgo.com/?q="

typedef struct Window Window;

typedef struct {
    Window *win;
    WebKitWebView *view;
    GtkWidget *label;
} Tab;

struct Window {
    GtkWidget *window;
    GtkWidget *notebook;
    GtkWidget *back, *forward, *reload, *entry;
    GtkWidget *search_bar, *search_entry;
    GtkWidget *infobar, *info_label;
    WebKitWebContext *context;
    gboolean private_window;
};

static int window_count;
static char *start_uri;
static WebKitWebContext *shared_context;

static Window *window_new(gboolean private_window);
static Tab *tab_new(Window *w, WebKitWebView *related, const char *uri, gboolean focus);

/* paths */

static void find_start_page(void)
{
    char exe[PATH_MAX];
    uint32_t size = sizeof(exe);
    char resolved[PATH_MAX];

    if (_NSGetExecutablePath(exe, &size) == 0 && realpath(exe, resolved)) {
        /* Contents/MacOS/Web -> Contents/Resources/start.html */
        char *dir = g_path_get_dirname(resolved);
        char *contents = g_path_get_dirname(dir);
        char *page = g_build_filename(contents, "Resources", "start.html", NULL);
        if (g_file_test(page, G_FILE_TEST_EXISTS))
            start_uri = g_filename_to_uri(page, NULL, NULL);
        g_free(page);
        g_free(contents);
        g_free(dir);
    }
    if (!start_uri)
        start_uri = g_strdup("file:///Applications/Web.app/Contents/Resources/start.html");
}

static char *support_dir(const char *leaf)
{
    char *dir = g_build_filename(g_get_home_dir(), "Library", "Application Support", "Web", leaf, NULL);
    g_mkdir_with_parents(dir, 0700);
    return dir;
}

/* what the user typed: a URL, a host or a search */

static char *uri_from_input(const char *text)
{
    char *t = g_strstrip(g_strdup(text));
    char *out;

    if (!*t) {
        g_free(t);
        return g_strdup(start_uri);
    }
    if (g_uri_peek_scheme(t) && (strstr(t, "://") || g_str_has_prefix(t, "about:") ||
                                 g_str_has_prefix(t, "data:"))) {
        out = g_strdup(t);
    } else if (t[0] == '/') {
        out = g_filename_to_uri(t, NULL, NULL);
    } else if (!strchr(t, ' ') && (strchr(t, '.') || g_str_has_prefix(t, "localhost"))) {
        out = g_strconcat("https://", t, NULL);
    } else {
        char *q = g_uri_escape_string(t, NULL, FALSE);
        out = g_strconcat(SEARCH_URL, q, NULL);
        g_free(q);
    }
    g_free(t);
    if (!out)
        out = g_strdup(start_uri);
    return out;
}

/* tab and window helpers */

static Tab *current_tab(Window *w)
{
    int n = gtk_notebook_get_current_page(GTK_NOTEBOOK(w->notebook));
    GtkWidget *page;

    if (n < 0)
        return NULL;
    page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(w->notebook), n);
    return page ? g_object_get_data(G_OBJECT(page), "web-tab") : NULL;
}

static gboolean is_start_page(const char *uri)
{
    return uri && start_uri && strcmp(uri, start_uri) == 0;
}

static void update_title(Window *w)
{
    Tab *t = current_tab(w);
    const char *title = t ? webkit_web_view_get_title(t->view) : NULL;
    char *s;

    if (!title || !*title)
        title = APP_NAME;
    s = w->private_window ? g_strdup_printf("%s - %s (Private)", title, APP_NAME)
                          : g_strdup_printf("%s - %s", title, APP_NAME);
    gtk_window_set_title(GTK_WINDOW(w->window), strcmp(title, APP_NAME) ? s :
                         (w->private_window ? APP_NAME " (Private)" : APP_NAME));
    g_free(s);
}

static void update_security(Window *w, Tab *t)
{
    const char *uri = webkit_web_view_get_uri(t->view);
    GTlsCertificate *cert = NULL;
    GTlsCertificateFlags errors = 0;
    const char *icon = NULL, *tip = NULL;

    if (uri && g_str_has_prefix(uri, "https://")) {
        if (webkit_web_view_get_tls_info(t->view, &cert, &errors) && errors == 0) {
            icon = "channel-secure-symbolic";
            tip = "Secure connection";
        } else if (cert) {
            icon = "channel-insecure-symbolic";
            tip = "The certificate of this site is not trusted";
        }
    } else if (uri && g_str_has_prefix(uri, "http://")) {
        icon = "channel-insecure-symbolic";
        tip = "Not secure, the connection is not encrypted";
    }
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(w->entry), GTK_ENTRY_ICON_PRIMARY, icon);
    gtk_entry_set_icon_tooltip_text(GTK_ENTRY(w->entry), GTK_ENTRY_ICON_PRIMARY, tip);
}

static void update_toolbar(Window *w)
{
    Tab *t = current_tab(w);
    const char *uri;
    gboolean loading;

    if (!t)
        return;
    gtk_widget_set_sensitive(w->back, webkit_web_view_can_go_back(t->view));
    gtk_widget_set_sensitive(w->forward, webkit_web_view_can_go_forward(t->view));
    loading = webkit_web_view_is_loading(t->view);
    gtk_button_set_image(GTK_BUTTON(w->reload),
        gtk_image_new_from_icon_name(loading ? "process-stop-symbolic" : "view-refresh-symbolic",
                                     GTK_ICON_SIZE_BUTTON));
    gtk_widget_set_tooltip_text(w->reload, loading ? "Stop" : "Reload");
    if (!gtk_widget_has_focus(w->entry)) {
        uri = webkit_web_view_get_uri(t->view);
        gtk_entry_set_text(GTK_ENTRY(w->entry), (uri && !is_start_page(uri)) ? uri : "");
    }
    gtk_entry_set_progress_fraction(GTK_ENTRY(w->entry),
        loading ? webkit_web_view_get_estimated_load_progress(t->view) : 0.0);
    update_security(w, t);
    update_title(w);
}

static void show_info(Window *w, const char *text)
{
    gtk_label_set_text(GTK_LABEL(w->info_label), text);
    gtk_widget_show(w->infobar);
    gtk_info_bar_set_revealed(GTK_INFO_BAR(w->infobar), TRUE);
}

/* web view signals */

static void on_title(WebKitWebView *view, GParamSpec *ps, Tab *t)
{
    const char *title = webkit_web_view_get_title(view);
    (void)ps;
    if (!title || !*title)
        title = "New Tab";
    gtk_label_set_text(GTK_LABEL(t->label), title);
    gtk_widget_set_tooltip_text(t->label, title);
    if (current_tab(t->win) == t)
        update_title(t->win);
}

static void on_view_changed(WebKitWebView *view, GParamSpec *ps, Tab *t)
{
    (void)view; (void)ps;
    if (current_tab(t->win) == t)
        update_toolbar(t->win);
}

static void on_load_changed(WebKitWebView *view, WebKitLoadEvent ev, Tab *t)
{
    (void)view; (void)ev;
    if (current_tab(t->win) == t)
        update_toolbar(t->win);
}

static gboolean on_load_failed(WebKitWebView *view, WebKitLoadEvent ev, char *uri, GError *err, Tab *t)
{
    char *esc_uri, *esc_msg, *html;
    (void)ev; (void)t;

    if (g_error_matches(err, WEBKIT_NETWORK_ERROR, WEBKIT_NETWORK_ERROR_CANCELLED) ||
        g_error_matches(err, WEBKIT_POLICY_ERROR, WEBKIT_POLICY_ERROR_FRAME_LOAD_INTERRUPTED_BY_POLICY_CHANGE) ||
        g_error_matches(err, WEBKIT_PLUGIN_ERROR, WEBKIT_PLUGIN_ERROR_WILL_HANDLE_LOAD))
        return FALSE;

    esc_uri = g_markup_escape_text(uri ? uri : "", -1);
    esc_msg = g_markup_escape_text(err && err->message ? err->message : "Unknown error", -1);
    html = g_strdup_printf(
        "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>Page not loaded</title>"
        "<style>body{font-family:sans-serif;background:#f4f4f6;color:#222;margin:0}"
        "div{max-width:560px;margin:15vh auto;padding:0 24px}"
        "h1{font-weight:600;font-size:24px}p{color:#555;line-height:1.5}"
        "code{word-break:break-all}a{color:#0a64d6}</style></head><body><div>"
        "<h1>Web could not open this page</h1>"
        "<p><code>%s</code></p><p>%s</p>"
        "<p><a href=\"%s\">Try again</a></p></div></body></html>",
        esc_uri, esc_msg, esc_uri);
    webkit_web_view_load_alternate_html(view, html, uri, NULL);
    g_free(html);
    g_free(esc_msg);
    g_free(esc_uri);
    return TRUE;
}

static GtkWidget *on_create(WebKitWebView *view, WebKitNavigationAction *action, Tab *t)
{
    Tab *nt;
    (void)action;
    /* new windows and target=_blank links become tabs of this window */
    nt = tab_new(t->win, view, NULL, TRUE);
    return GTK_WIDGET(nt->view);
}

static void on_ready_to_show(WebKitWebView *view, Tab *t)
{
    (void)view;
    gtk_widget_show(GTK_WIDGET(t->view));
}

static void tab_close(Tab *t);

static void on_close(WebKitWebView *view, Tab *t)
{
    (void)view;
    tab_close(t);
}

static gboolean on_decide_policy(WebKitWebView *view, WebKitPolicyDecision *d,
                                 WebKitPolicyDecisionType type, Tab *t)
{
    (void)view; (void)t;
    if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE) {
        WebKitResponsePolicyDecision *rd = WEBKIT_RESPONSE_POLICY_DECISION(d);
        if (!webkit_response_policy_decision_is_mime_type_supported(rd) &&
            webkit_response_policy_decision_is_main_frame_main_resource(rd)) {
            webkit_policy_decision_download(d);
            return TRUE;
        }
    }
    return FALSE;
}

/* downloads */

static gboolean on_decide_destination(WebKitDownload *dl, char *suggested, gpointer data)
{
    char *dir = g_build_filename(g_get_home_dir(), "Downloads", NULL);
    char *base = g_path_get_basename(suggested && *suggested ? suggested : "download");
    char *path = g_build_filename(dir, base, NULL);
    char *uri;
    int n = 1;
    (void)data;

    g_mkdir_with_parents(dir, 0755);
    while (g_file_test(path, G_FILE_TEST_EXISTS)) {
        char *alt = g_strdup_printf("%d-%s", n++, base);
        g_free(path);
        path = g_build_filename(dir, alt, NULL);
        g_free(alt);
    }
    uri = g_filename_to_uri(path, NULL, NULL);
    webkit_download_set_destination(dl, uri);
    g_free(uri);
    g_free(path);
    g_free(base);
    g_free(dir);
    return TRUE;
}

static Window *download_window(WebKitDownload *dl)
{
    WebKitWebView *v = webkit_download_get_web_view(dl);
    GtkWidget *top;

    if (!v)
        return NULL;
    top = gtk_widget_get_toplevel(GTK_WIDGET(v));
    return top ? g_object_get_data(G_OBJECT(top), "web-window") : NULL;
}

static void on_download_finished(WebKitDownload *dl, gpointer data)
{
    Window *w = download_window(dl);
    const char *dest = webkit_download_get_destination(dl);
    char *path = dest ? g_filename_from_uri(dest, NULL, NULL) : NULL;
    char *base = path ? g_path_get_basename(path) : g_strdup("file");
    char *msg = g_strdup_printf("Downloaded %s to the Downloads folder", base);
    (void)data;

    if (w)
        show_info(w, msg);
    g_free(msg);
    g_free(base);
    g_free(path);
}

static void on_download_failed(WebKitDownload *dl, GError *err, gpointer data)
{
    Window *w = download_window(dl);
    char *msg;
    (void)data;

    if (g_error_matches(err, WEBKIT_DOWNLOAD_ERROR, WEBKIT_DOWNLOAD_ERROR_CANCELLED_BY_USER))
        return;
    msg = g_strdup_printf("Download failed: %s", err ? err->message : "unknown error");
    if (w)
        show_info(w, msg);
    g_free(msg);
}

static void on_download_started(WebKitWebContext *ctx, WebKitDownload *dl, gpointer data)
{
    Window *w = download_window(dl);
    (void)ctx; (void)data;
    g_signal_connect(dl, "decide-destination", G_CALLBACK(on_decide_destination), NULL);
    g_signal_connect(dl, "finished", G_CALLBACK(on_download_finished), NULL);
    g_signal_connect(dl, "failed", G_CALLBACK(on_download_failed), NULL);
    if (w)
        show_info(w, "Downloading to the Downloads folder");
}

/* tabs */

static void tab_destroyed(GtkWidget *widget, Tab *t)
{
    (void)widget;
    g_free(t);
}

static void tab_close(Tab *t)
{
    Window *w = t->win;
    int n = gtk_notebook_page_num(GTK_NOTEBOOK(w->notebook), GTK_WIDGET(t->view));

    if (n < 0)
        return;
    if (gtk_notebook_get_n_pages(GTK_NOTEBOOK(w->notebook)) == 1) {
        gtk_widget_destroy(w->window);
        return;
    }
    gtk_notebook_remove_page(GTK_NOTEBOOK(w->notebook), n);
}

static void on_tab_close_clicked(GtkButton *b, Tab *t)
{
    (void)b;
    tab_close(t);
}

static Tab *tab_new(Window *w, WebKitWebView *related, const char *uri, gboolean focus)
{
    Tab *t = g_new0(Tab, 1);
    GtkWidget *box, *close;
    WebKitSettings *settings;
    int n;

    t->win = w;
    if (related)
        t->view = WEBKIT_WEB_VIEW(webkit_web_view_new_with_related_view(related));
    else
        t->view = WEBKIT_WEB_VIEW(webkit_web_view_new_with_context(w->context));

    settings = webkit_web_view_get_settings(t->view);
    webkit_settings_set_enable_developer_extras(settings, TRUE);
    webkit_settings_set_javascript_can_open_windows_automatically(settings, FALSE);

    g_object_set_data(G_OBJECT(t->view), "web-tab", t);
    g_signal_connect(t->view, "destroy", G_CALLBACK(tab_destroyed), t);
    g_signal_connect(t->view, "notify::title", G_CALLBACK(on_title), t);
    g_signal_connect(t->view, "notify::uri", G_CALLBACK(on_view_changed), t);
    g_signal_connect(t->view, "notify::estimated-load-progress", G_CALLBACK(on_view_changed), t);
    g_signal_connect(t->view, "notify::is-loading", G_CALLBACK(on_view_changed), t);
    g_signal_connect(t->view, "load-changed", G_CALLBACK(on_load_changed), t);
    g_signal_connect(t->view, "load-failed", G_CALLBACK(on_load_failed), t);
    g_signal_connect(t->view, "create", G_CALLBACK(on_create), t);
    g_signal_connect(t->view, "ready-to-show", G_CALLBACK(on_ready_to_show), t);
    g_signal_connect(t->view, "close", G_CALLBACK(on_close), t);
    g_signal_connect(t->view, "decide-policy", G_CALLBACK(on_decide_policy), t);

    box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    t->label = gtk_label_new("New Tab");
    gtk_label_set_ellipsize(GTK_LABEL(t->label), PANGO_ELLIPSIZE_END);
    gtk_label_set_width_chars(GTK_LABEL(t->label), 18);
    gtk_label_set_max_width_chars(GTK_LABEL(t->label), 18);
    gtk_widget_set_hexpand(t->label, TRUE);
    close = gtk_button_new_from_icon_name("window-close-symbolic", GTK_ICON_SIZE_MENU);
    gtk_button_set_relief(GTK_BUTTON(close), GTK_RELIEF_NONE);
    gtk_widget_set_focus_on_click(close, FALSE);
    gtk_widget_set_tooltip_text(close, "Close Tab");
    g_signal_connect(close, "clicked", G_CALLBACK(on_tab_close_clicked), t);
    gtk_box_pack_start(GTK_BOX(box), t->label, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(box), close, FALSE, FALSE, 0);
    gtk_widget_show_all(box);

    gtk_widget_show(GTK_WIDGET(t->view));
    n = gtk_notebook_insert_page(GTK_NOTEBOOK(w->notebook), GTK_WIDGET(t->view), box,
                                 gtk_notebook_get_current_page(GTK_NOTEBOOK(w->notebook)) + 1);
    gtk_notebook_set_tab_reorderable(GTK_NOTEBOOK(w->notebook), GTK_WIDGET(t->view), TRUE);
    gtk_container_child_set(GTK_CONTAINER(w->notebook), GTK_WIDGET(t->view), "tab-expand", TRUE, NULL);
    if (focus)
        gtk_notebook_set_current_page(GTK_NOTEBOOK(w->notebook), n);

    if (uri)
        webkit_web_view_load_uri(t->view, uri);
    return t;
}

/* actions */

static void act_new_tab(Window *w)
{
    tab_new(w, NULL, start_uri, TRUE);
    gtk_widget_grab_focus(w->entry);
}

static void act_close_tab(Window *w)
{
    Tab *t = current_tab(w);
    if (t)
        tab_close(t);
}

static void act_reload(Window *w)
{
    Tab *t = current_tab(w);
    if (t)
        webkit_web_view_reload(t->view);
}

static void act_back(Window *w)
{
    Tab *t = current_tab(w);
    if (t)
        webkit_web_view_go_back(t->view);
}

static void act_forward(Window *w)
{
    Tab *t = current_tab(w);
    if (t)
        webkit_web_view_go_forward(t->view);
}

static void act_zoom(Window *w, int dir)
{
    Tab *t = current_tab(w);
    double z;

    if (!t)
        return;
    z = webkit_web_view_get_zoom_level(t->view);
    if (dir == 0)
        z = 1.0;
    else
        z = dir > 0 ? z * 1.1 : z / 1.1;
    if (z < 0.3)
        z = 0.3;
    if (z > 5.0)
        z = 5.0;
    webkit_web_view_set_zoom_level(t->view, z);
}

static void act_find(Window *w)
{
    gtk_search_bar_set_search_mode(GTK_SEARCH_BAR(w->search_bar), TRUE);
    gtk_widget_grab_focus(w->search_entry);
}

static void act_focus_location(Window *w)
{
    gtk_widget_grab_focus(w->entry);
    gtk_editable_select_region(GTK_EDITABLE(w->entry), 0, -1);
}

static void act_about(Window *w)
{
    const char *authors[] = { "The PureDarwin Project", NULL };
    char *webkit = g_strdup_printf("WebKitGTK %u.%u.%u", webkit_get_major_version(),
                                   webkit_get_minor_version(), webkit_get_micro_version());
    char *comments = g_strdup_printf("Web is PureDarwin's minimal built-in browser, built on WebKitGTK. "
                                     "For everyday browsing, install a full browser: native PureDarwin ports "
                                     "of Ladybird and Firefox are planned.\n\n%s", webkit);

    gtk_show_about_dialog(GTK_WINDOW(w->window),
        "program-name", APP_NAME,
        "version", "0.1",
        "comments", comments,
        "logo-icon-name", "web-browser",
        "website", "https://www.puredarwin.org",
        "website-label", "puredarwin.org",
        "copyright", "Copyright 2026 The PureDarwin Project",
        "license", "Web is available under the Mozilla Public License 2.0 or the BSD 2-Clause License.\n"
                   "WebKitGTK and GTK are available under the GNU Lesser General Public License.",
        "wrap-license", TRUE,
        "authors", authors,
        NULL);
    g_free(comments);
    g_free(webkit);
}

/* window signals */

static void on_entry_activate(GtkEntry *e, Window *w)
{
    Tab *t = current_tab(w);
    char *uri = uri_from_input(gtk_entry_get_text(e));

    if (!t)
        t = tab_new(w, NULL, NULL, TRUE);
    webkit_web_view_load_uri(t->view, uri);
    gtk_widget_grab_focus(GTK_WIDGET(t->view));
    g_free(uri);
}

static void on_reload_clicked(GtkButton *b, Window *w)
{
    Tab *t = current_tab(w);
    (void)b;
    if (!t)
        return;
    if (webkit_web_view_is_loading(t->view))
        webkit_web_view_stop_loading(t->view);
    else
        webkit_web_view_reload(t->view);
}

static void on_back_clicked(GtkButton *b, Window *w) { (void)b; act_back(w); }
static void on_forward_clicked(GtkButton *b, Window *w) { (void)b; act_forward(w); }
static void on_newtab_clicked(GtkButton *b, Window *w) { (void)b; act_new_tab(w); }

/* runs once: update_toolbar returns nothing, and cast to a GSourceFunc its stray return value kept the source
   alive, a busy loop at high idle priority that starved the resize and redraw of GTK, so the page never got its width */
static gboolean update_toolbar_once(gpointer data)
{
    update_toolbar(data);
    return G_SOURCE_REMOVE;
}

static void on_switch_page(GtkNotebook *nb, GtkWidget *page, guint n, Window *w)
{
    (void)nb; (void)page; (void)n;
    /* the notebook reports the old page as current inside this signal */
    g_idle_add_full(G_PRIORITY_HIGH_IDLE, update_toolbar_once, w, NULL);
}

static void on_page_count(GtkNotebook *nb, GtkWidget *child, guint n, Window *w)
{
    (void)child; (void)n;
    gtk_notebook_set_show_tabs(nb, gtk_notebook_get_n_pages(nb) > 1);
    (void)w;
}

static void on_find_changed(GtkSearchEntry *e, Window *w)
{
    Tab *t = current_tab(w);
    const char *text = gtk_entry_get_text(GTK_ENTRY(e));
    WebKitFindController *fc;

    if (!t)
        return;
    fc = webkit_web_view_get_find_controller(t->view);
    if (!*text)
        webkit_find_controller_search_finish(fc);
    else
        webkit_find_controller_search(fc, text,
            WEBKIT_FIND_OPTIONS_CASE_INSENSITIVE | WEBKIT_FIND_OPTIONS_WRAP_AROUND, G_MAXUINT);
}

static void on_find_next(GtkSearchEntry *e, Window *w)
{
    Tab *t = current_tab(w);
    (void)e;
    if (t)
        webkit_find_controller_search_next(webkit_web_view_get_find_controller(t->view));
}

static void on_find_prev(GtkSearchEntry *e, Window *w)
{
    Tab *t = current_tab(w);
    (void)e;
    if (t)
        webkit_find_controller_search_previous(webkit_web_view_get_find_controller(t->view));
}

static void on_search_mode(GtkSearchBar *bar, GParamSpec *ps, Window *w)
{
    Tab *t = current_tab(w);
    (void)ps;
    if (t && !gtk_search_bar_get_search_mode(bar))
        webkit_find_controller_search_finish(webkit_web_view_get_find_controller(t->view));
}

static void on_infobar_response(GtkInfoBar *bar, int resp, Window *w)
{
    (void)resp; (void)w;
    gtk_info_bar_set_revealed(bar, FALSE);
    gtk_widget_hide(GTK_WIDGET(bar));
}

static gboolean on_key(GtkWidget *widget, GdkEventKey *ev, Window *w)
{
    GdkModifierType mods = ev->state & gtk_accelerator_get_default_mod_mask();
    gboolean cmd = (mods & (GDK_CONTROL_MASK | GDK_META_MASK | GDK_SUPER_MASK)) != 0;
    gboolean shift = (mods & GDK_SHIFT_MASK) != 0;
    guint key = gdk_keyval_to_lower(ev->keyval);
    (void)widget;

    if (key == GDK_KEY_Escape && gtk_search_bar_get_search_mode(GTK_SEARCH_BAR(w->search_bar))) {
        gtk_search_bar_set_search_mode(GTK_SEARCH_BAR(w->search_bar), FALSE);
        return TRUE;
    }
    if (!(mods & GDK_CONTROL_MASK) && (mods & GDK_MOD1_MASK) && !shift) {
        if (ev->keyval == GDK_KEY_Left) { act_back(w); return TRUE; }
        if (ev->keyval == GDK_KEY_Right) { act_forward(w); return TRUE; }
    }
    if (ev->keyval == GDK_KEY_F5) { act_reload(w); return TRUE; }
    if (!cmd)
        return FALSE;

    switch (key) {
    case GDK_KEY_t: act_new_tab(w); return TRUE;
    case GDK_KEY_w: act_close_tab(w); return TRUE;
    case GDK_KEY_l: act_focus_location(w); return TRUE;
    case GDK_KEY_r: act_reload(w); return TRUE;
    case GDK_KEY_f: act_find(w); return TRUE;
    case GDK_KEY_g:
        if (shift) on_find_prev(NULL, w); else on_find_next(NULL, w);
        return TRUE;
    case GDK_KEY_n:
        window_new(shift);
        return TRUE;
    case GDK_KEY_bracketleft: act_back(w); return TRUE;
    case GDK_KEY_bracketright: act_forward(w); return TRUE;
    case GDK_KEY_plus: case GDK_KEY_equal: case GDK_KEY_KP_Add: act_zoom(w, 1); return TRUE;
    case GDK_KEY_minus: case GDK_KEY_KP_Subtract: act_zoom(w, -1); return TRUE;
    case GDK_KEY_0: case GDK_KEY_KP_0: act_zoom(w, 0); return TRUE;
    case GDK_KEY_q:
        gtk_main_quit();
        return TRUE;
    case GDK_KEY_Tab:
    case GDK_KEY_ISO_Left_Tab: {
        GtkNotebook *nb = GTK_NOTEBOOK(w->notebook);
        int n = gtk_notebook_get_n_pages(nb), c = gtk_notebook_get_current_page(nb);
        gtk_notebook_set_current_page(nb, (c + (shift ? n - 1 : 1)) % n);
        return TRUE;
    }
    default:
        break;
    }
    if (key >= GDK_KEY_1 && key <= GDK_KEY_9) {
        GtkNotebook *nb = GTK_NOTEBOOK(w->notebook);
        int n = gtk_notebook_get_n_pages(nb);
        int i = key == GDK_KEY_9 ? n - 1 : (int)(key - GDK_KEY_1);
        if (i < n)
            gtk_notebook_set_current_page(nb, i);
        return TRUE;
    }
    return FALSE;
}

static void on_window_destroy(GtkWidget *widget, Window *w)
{
    (void)widget;
    if (w->private_window)
        g_object_unref(w->context);
    g_free(w);
    if (--window_count == 0)
        gtk_main_quit();
}

/* the menu behind the toolbar's menu button */

static void menu_new_tab(GtkMenuItem *i, Window *w) { (void)i; act_new_tab(w); }
static void menu_new_window(GtkMenuItem *i, Window *w) { (void)i; (void)w; window_new(FALSE); }
static void menu_new_private(GtkMenuItem *i, Window *w) { (void)i; (void)w; window_new(TRUE); }
static void menu_find(GtkMenuItem *i, Window *w) { (void)i; act_find(w); }
static void menu_zoom_in(GtkMenuItem *i, Window *w) { (void)i; act_zoom(w, 1); }
static void menu_zoom_out(GtkMenuItem *i, Window *w) { (void)i; act_zoom(w, -1); }
static void menu_zoom_reset(GtkMenuItem *i, Window *w) { (void)i; act_zoom(w, 0); }
static void menu_home(GtkMenuItem *i, Window *w)
{
    Tab *t = current_tab(w);
    (void)i;
    if (t)
        webkit_web_view_load_uri(t->view, start_uri);
}
static void menu_downloads(GtkMenuItem *i, Window *w)
{
    char *dir = g_build_filename(g_get_home_dir(), "Downloads", NULL);
    char *uri = g_filename_to_uri(dir, NULL, NULL);
    (void)i;
    g_mkdir_with_parents(dir, 0755);
    tab_new(w, NULL, uri, TRUE);
    g_free(uri);
    g_free(dir);
}
static void menu_about(GtkMenuItem *i, Window *w) { (void)i; act_about(w); }
static void menu_quit(GtkMenuItem *i, Window *w) { (void)i; (void)w; gtk_main_quit(); }

static void menu_add(GtkWidget *menu, const char *label, const char *accel, GCallback cb, Window *w)
{
    GtkWidget *item = gtk_menu_item_new_with_label(label);
    if (accel) {
        guint key;
        GdkModifierType mods;
        gtk_accelerator_parse(accel, &key, &mods);
        gtk_accel_label_set_accel(GTK_ACCEL_LABEL(gtk_bin_get_child(GTK_BIN(item))), key, mods);
    }
    g_signal_connect(item, "activate", cb, w);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
}

static GtkWidget *build_menu(Window *w)
{
    GtkWidget *menu = gtk_menu_new();

    menu_add(menu, "New Tab", "<Control>t", G_CALLBACK(menu_new_tab), w);
    menu_add(menu, "New Window", "<Control>n", G_CALLBACK(menu_new_window), w);
    menu_add(menu, "New Private Window", "<Control><Shift>n", G_CALLBACK(menu_new_private), w);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    menu_add(menu, "Home", NULL, G_CALLBACK(menu_home), w);
    menu_add(menu, "Find in Page", "<Control>f", G_CALLBACK(menu_find), w);
    menu_add(menu, "Zoom In", "<Control>plus", G_CALLBACK(menu_zoom_in), w);
    menu_add(menu, "Zoom Out", "<Control>minus", G_CALLBACK(menu_zoom_out), w);
    menu_add(menu, "Actual Size", "<Control>0", G_CALLBACK(menu_zoom_reset), w);
    menu_add(menu, "Downloads", NULL, G_CALLBACK(menu_downloads), w);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    menu_add(menu, "About Web", NULL, G_CALLBACK(menu_about), w);
    menu_add(menu, "Quit Web", "<Control>q", G_CALLBACK(menu_quit), w);
    gtk_widget_show_all(menu);
    return menu;
}

static GtkWidget *tool_button(const char *icon, const char *tip, GCallback cb, Window *w)
{
    GtkWidget *b = gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_BUTTON);
    gtk_widget_set_tooltip_text(b, tip);
    gtk_widget_set_focus_on_click(b, FALSE);
    gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
    g_signal_connect(b, "clicked", cb, w);
    return b;
}

/* contexts: one persistent for normal windows, an ephemeral one per private window */

static WebKitWebContext *make_context(gboolean ephemeral)
{
    WebKitWebsiteDataManager *mgr;
    WebKitWebContext *ctx;

    if (ephemeral) {
        mgr = webkit_website_data_manager_new_ephemeral();
    } else {
        char *data = support_dir("Data");
        char *cache = support_dir("Cache");
        char *cookies;
        mgr = webkit_website_data_manager_new("base-data-directory", data,
                                              "base-cache-directory", cache, NULL);
        cookies = g_build_filename(data, "cookies.sqlite", NULL);
        webkit_cookie_manager_set_persistent_storage(webkit_website_data_manager_get_cookie_manager(mgr),
                                                     cookies, WEBKIT_COOKIE_PERSISTENT_STORAGE_SQLITE);
        g_free(cookies);
        g_free(cache);
        g_free(data);
    }
    webkit_cookie_manager_set_accept_policy(webkit_website_data_manager_get_cookie_manager(mgr),
                                            WEBKIT_COOKIE_POLICY_ACCEPT_NO_THIRD_PARTY);
    ctx = webkit_web_context_new_with_website_data_manager(mgr);
    g_object_unref(mgr);
    webkit_web_context_set_cache_model(ctx, WEBKIT_CACHE_MODEL_WEB_BROWSER);
    g_signal_connect(ctx, "download-started", G_CALLBACK(on_download_started), NULL);
    return ctx;
}

static Window *window_new(gboolean private_window)
{
    Window *w = g_new0(Window, 1);
    GtkWidget *vbox, *bar, *newtab, *menu_button, *find_box, *prev, *next;

    w->private_window = private_window;
    if (private_window) {
        w->context = make_context(TRUE);
    } else {
        if (!shared_context)
            shared_context = make_context(FALSE);
        w->context = shared_context;
    }

    w->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    g_object_set_data(G_OBJECT(w->window), "web-window", w);
    gtk_window_set_default_size(GTK_WINDOW(w->window), 1024, 720);
    gtk_window_set_icon_name(GTK_WINDOW(w->window), "web-browser");
    g_signal_connect(w->window, "destroy", G_CALLBACK(on_window_destroy), w);
    g_signal_connect(w->window, "key-press-event", G_CALLBACK(on_key), w);
    window_count++;

    vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(w->window), vbox);

    bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_container_set_border_width(GTK_CONTAINER(bar), 4);
    w->back = tool_button("go-previous-symbolic", "Back", G_CALLBACK(on_back_clicked), w);
    w->forward = tool_button("go-next-symbolic", "Forward", G_CALLBACK(on_forward_clicked), w);
    w->reload = tool_button("view-refresh-symbolic", "Reload", G_CALLBACK(on_reload_clicked), w);
    w->entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(w->entry), "Search DuckDuckGo or enter an address");
    gtk_entry_set_input_purpose(GTK_ENTRY(w->entry), GTK_INPUT_PURPOSE_URL);
    gtk_widget_set_hexpand(w->entry, TRUE);
    g_signal_connect(w->entry, "activate", G_CALLBACK(on_entry_activate), w);
    newtab = tool_button("tab-new-symbolic", "New Tab", G_CALLBACK(on_newtab_clicked), w);
    menu_button = gtk_menu_button_new();
    gtk_button_set_image(GTK_BUTTON(menu_button),
                         gtk_image_new_from_icon_name("open-menu-symbolic", GTK_ICON_SIZE_BUTTON));
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(menu_button), build_menu(w));
    gtk_widget_set_valign(menu_button, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(menu_button, "Menu");
    gtk_box_pack_start(GTK_BOX(bar), w->back, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar), w->forward, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar), w->reload, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar), w->entry, TRUE, TRUE, 4);
    gtk_box_pack_start(GTK_BOX(bar), newtab, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar), menu_button, FALSE, FALSE, 0);
    if (private_window) {
        GtkWidget *l = gtk_label_new("Private");
        gtk_widget_set_tooltip_text(l, "Nothing from this window is kept after it closes");
        gtk_box_pack_end(GTK_BOX(bar), l, FALSE, FALSE, 4);
    }
    gtk_box_pack_start(GTK_BOX(vbox), bar, FALSE, FALSE, 0);

    /* find in page */
    w->search_bar = gtk_search_bar_new();
    find_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    w->search_entry = gtk_search_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(w->search_entry), 30);
    prev = tool_button("go-up-symbolic", "Previous Match", G_CALLBACK(on_find_prev), w);
    next = tool_button("go-down-symbolic", "Next Match", G_CALLBACK(on_find_next), w);
    gtk_box_pack_start(GTK_BOX(find_box), w->search_entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(find_box), prev, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(find_box), next, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w->search_bar), find_box);
    gtk_search_bar_connect_entry(GTK_SEARCH_BAR(w->search_bar), GTK_ENTRY(w->search_entry));
    gtk_search_bar_set_show_close_button(GTK_SEARCH_BAR(w->search_bar), TRUE);
    g_signal_connect(w->search_entry, "search-changed", G_CALLBACK(on_find_changed), w);
    g_signal_connect(w->search_entry, "activate", G_CALLBACK(on_find_next), w);
    g_signal_connect(w->search_entry, "next-match", G_CALLBACK(on_find_next), w);
    g_signal_connect(w->search_entry, "previous-match", G_CALLBACK(on_find_prev), w);
    g_signal_connect(w->search_bar, "notify::search-mode-enabled", G_CALLBACK(on_search_mode), w);
    gtk_box_pack_start(GTK_BOX(vbox), w->search_bar, FALSE, FALSE, 0);

    /* download notices */
    w->infobar = gtk_info_bar_new();
    gtk_info_bar_set_show_close_button(GTK_INFO_BAR(w->infobar), TRUE);
    w->info_label = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(w->info_label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_container_add(GTK_CONTAINER(gtk_info_bar_get_content_area(GTK_INFO_BAR(w->infobar))), w->info_label);
    g_signal_connect(w->infobar, "response", G_CALLBACK(on_infobar_response), w);
    gtk_box_pack_start(GTK_BOX(vbox), w->infobar, FALSE, FALSE, 0);

    w->notebook = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(w->notebook), TRUE);
    gtk_notebook_set_show_border(GTK_NOTEBOOK(w->notebook), FALSE);
    g_signal_connect(w->notebook, "switch-page", G_CALLBACK(on_switch_page), w);
    g_signal_connect(w->notebook, "page-added", G_CALLBACK(on_page_count), w);
    g_signal_connect(w->notebook, "page-removed", G_CALLBACK(on_page_count), w);
    gtk_box_pack_start(GTK_BOX(vbox), w->notebook, TRUE, TRUE, 0);

    gtk_widget_show_all(w->window);
    gtk_widget_hide(w->infobar);
    tab_new(w, NULL, start_uri, TRUE);
    update_title(w);
    return w;
}

/*
 * WebKitGTK's network and web processes notice the UI process going away when
 * their IPC socket reports a hangup. On xnu that socket is a datagram pair
 * (AF_UNIX has no SOCK_SEQPACKET), which never reports one, so they would live
 * on, reparented to launchd. Quitting ends them here instead.
 */
static void end_children(void)
{
    pid_t pids[64];
    int n = proc_listchildpids(getpid(), pids, sizeof(pids)), i, tries;

    if (n <= 0)
        return;
    if (n > (int)G_N_ELEMENTS(pids))
        n = G_N_ELEMENTS(pids);
    for (i = 0; i < n; i++)
        kill(pids[i], SIGTERM);
    for (tries = 0; tries < 20; tries++) {
        int left = 0;
        for (i = 0; i < n; i++) {
            if (!pids[i])
                continue;
            if (waitpid(pids[i], NULL, WNOHANG) != 0 || (kill(pids[i], 0) && errno == ESRCH))
                pids[i] = 0;
            else
                left++;
        }
        if (!left)
            return;
        g_usleep(50000);
    }
    for (i = 0; i < n; i++)
        if (pids[i])
            kill(pids[i], SIGKILL);
}

static gboolean on_quit_signal(gpointer data)
{
    (void)data;
    gtk_main_quit();
    return G_SOURCE_CONTINUE;
}

int main(int argc, char **argv)
{
    Window *w;
    int i;

    gtk_init(&argc, &argv);
    g_set_application_name(APP_NAME);
    g_set_prgname("org.puredarwin.Web");
    find_start_page();
    g_unix_signal_add(SIGTERM, on_quit_signal, NULL);
    g_unix_signal_add(SIGINT, on_quit_signal, NULL);
    g_unix_signal_add(SIGHUP, on_quit_signal, NULL);

    w = window_new(FALSE);
    for (i = 1; i < argc; i++) {
        char *uri;
        if (g_str_has_prefix(argv[i], "-psn_") || argv[i][0] == '-')
            continue;
        uri = uri_from_input(argv[i]);
        if (i == 1 || gtk_notebook_get_n_pages(GTK_NOTEBOOK(w->notebook)) == 1) {
            Tab *t = current_tab(w);
            if (t && is_start_page(webkit_web_view_get_uri(t->view))) {
                webkit_web_view_load_uri(t->view, uri);
                g_free(uri);
                continue;
            }
        }
        tab_new(w, NULL, uri, TRUE);
        g_free(uri);
    }

    gtk_main();
    end_children();
    return 0;
}
