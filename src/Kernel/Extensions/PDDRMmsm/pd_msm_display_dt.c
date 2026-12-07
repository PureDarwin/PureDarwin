// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#include <linux/of.h>
#include "pd_msm.h"

static const struct pd_msm_display_device *const displays[] = {
    &pd_msm_x13s_display,
};

static bool board_matches(const struct pd_msm_display_device *device, struct device_node *gpu)
{
    bool synthetic_root = false;
    for (struct device_node *node = gpu; node; node = node->parent) {
        if (of_device_is_compatible(node, "ACPI") || of_device_is_compatible(node, "VMA2MACOSAP"))
            synthetic_root = true;
        if (of_device_is_compatible(node, device->board_compatible))
            return true;
    }

    // The ARM64 loader can replace the FDT root compatible while preserving
    // the board-specific zap-shader child of the GPU being probed.
    if (!synthetic_root || !device->zap_firmware)
        return false;
    struct device_node *zap = of_get_child_by_name(gpu, "zap-shader");
    return zap && of_property_match_string(zap, "firmware-name", device->zap_firmware) >= 0;
}

const struct pd_msm_display_device *pd_msm_display_match(struct device_node *gpu,
    uint64_t phys, uint32_t width, uint32_t height, uint32_t pitch)
{
    if (!gpu)
        return NULL;
    for (unsigned i = 0; i < ARRAY_SIZE(displays); i++) {
        const struct pd_msm_display_device *device = displays[i];
        if (!board_matches(device, gpu) ||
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
