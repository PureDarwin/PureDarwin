#ifndef SWC_WINDOW_POSITION_H
#define SWC_WINDOW_POSITION_H

#include <stdbool.h>

struct wl_client;
struct wl_display;

// tells clients where their windows are, Wayland keeps that with the compositor
struct wl_global *
window_position_create(struct wl_display *display);

// tells bound clients the first screen's usable area changed
void
window_position_usable_area_changed(void);

// whether a display mode this client sets goes away with it
bool
window_position_modes_are_temporary(struct wl_client *client);

#endif
