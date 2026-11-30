// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#include <linux/of.h>
#include "pd_msm.h"

static const struct pd_msm_display_device *const displays[] = {
    &pd_msm_x13s_display,
};

const struct pd_msm_display_device *pd_msm_display_match(struct device_node *gpu,
    uint64_t phys, uint32_t width, uint32_t height, uint32_t pitch)
{
    struct device_node *root = gpu;
    while (root && root->parent)
        root = root->parent;
    if (!root)
        return NULL;
    for (unsigned i = 0; i < ARRAY_SIZE(displays); i++) {
        const struct pd_msm_display_device *device = displays[i];
        if (!of_device_is_compatible(root, device->board_compatible) ||
            (device->width && device->width != width) ||
            (device->height && device->height != height))
            continue;
        struct device_node *first = of_find_compatible_node(NULL, NULL,
            device->controller_compatible);
        if (!first)
            continue;
        struct device_node *controller;
        for_each_available_child_of_node(first->parent, controller) {
            if (of_device_is_compatible(controller, device->controller_compatible) &&
                !device->probe(device, controller, phys, width, height, pitch))
                return device;
        }
    }
    return NULL;
}
