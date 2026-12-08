#ifndef SWC_VIEWPORTER_H
#define SWC_VIEWPORTER_H

struct wl_display;
struct wl_global;

// wp_viewporter: clients give a surface a source rectangle and a destination size
struct wl_global *
viewporter_create(struct wl_display *display);

#endif
