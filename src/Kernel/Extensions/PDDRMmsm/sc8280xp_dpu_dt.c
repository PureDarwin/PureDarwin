// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#include <linux/of_address.h>
#include "pd_msm.h"
#include "sc8280xp_dpu.h"

static bool sc8280xp_panel_route(struct device_node *dpu)
{
    struct device_node *ports = of_get_child_by_name(dpu, "ports");
    struct device_node *port, *endpoint;
    for_each_available_child_of_node(ports, port) {
        u32 id;
        if (of_property_read_u32(port, "reg", &id) || id != 5)
            continue;
        for_each_available_child_of_node(port, endpoint) {
            struct device_node *remote = of_parse_phandle(endpoint, "remote-endpoint", 0);
            for (struct device_node *node = remote; node && node != dpu->parent;
                 node = node->parent) {
                if (!of_device_is_available(node))
                    break;
                if (of_device_is_compatible(node, "qcom,sc8280xp-edp"))
                    return node->parent == dpu->parent;
            }
        }
    }
    return false;
}

static bool sc8280xp_resources(struct device_node *mdss, struct sc8280xp_scanout *config)
{
    struct device_node *dpu, *gic = NULL;
    struct resource top, core, mmu;
    struct of_phandle_args stream;
    u32 irq[3], cells;
    for (struct device_node *n = mdss; n && !gic; n = n->parent)
        gic = of_parse_phandle(n, "interrupt-parent", 0);
    if (!gic || !of_device_is_compatible(gic, "arm,gic-v3") ||
        of_property_read_u32(gic, "#interrupt-cells", &cells) || cells != 3 ||
        of_property_count_u32_elems(mdss, "interrupts") != 3 ||
        of_property_read_u32_array(mdss, "interrupts", irq, 3) ||
        irq[0] != 0 || irq[1] >= 988 || irq[2] != 4)
        return false;
    if (of_parse_phandle_with_args(mdss, "iommus", "#iommu-cells", 0, &stream) ||
        stream.args_count != 2 || stream.args[0] != 0x1000 || stream.args[1] != 0x402 ||
        !of_device_is_available(stream.np) ||
        !of_device_is_compatible(stream.np, "qcom,sc8280xp-smmu-500") ||
        of_address_to_resource(stream.np, 0, &mmu) || mmu.end < mmu.start ||
        mmu.end - mmu.start < 0xfffff)
        return false;
    int index = of_property_match_string(mdss, "reg-names", "mdss");
    if (index < 0 || of_address_to_resource(mdss, index, &top) ||
        top.end < top.start || top.end - top.start != 0xfff)
        return false;
    for_each_available_child_of_node(mdss, dpu) {
        u32 source;
        if (!of_device_is_compatible(dpu, "qcom,sc8280xp-dpu") ||
            of_parse_phandle(dpu, "interrupt-parent", 0) != mdss ||
            of_property_count_u32_elems(dpu, "interrupts") != 1 ||
            of_property_read_u32(dpu, "interrupts", &source) || source != 0 ||
            !sc8280xp_panel_route(dpu))
            continue;
        index = of_property_match_string(dpu, "reg-names", "mdp");
        if (index < 0 || of_address_to_resource(dpu, index, &core) ||
            core.start != top.end + 1 || core.end < core.start ||
            core.end - core.start < SC8280XP_MDSS_BYTES - 0x1000 - 1)
            continue;
        config->mdss = top.start;
        config->smmu = mmu.start;
        config->irq = irq[1] + 32;
        return true;
    }
    return false;
}

static int sc8280xp_probe_controller(const struct pd_msm_display_device *device,
    struct device_node *controller, uint64_t phys, uint32_t width, uint32_t height,
    uint32_t pitch)
{
    struct sc8280xp_scanout config = {
        .console_phys = phys, .width = width, .height = height, .pitch = pitch,
        .lines_per_frame = device->lines_per_frame, .line_period_ns = device->line_period_ns,
    };
    if (!sc8280xp_resources(controller, &config)) {
        printf("pd msm: fb: SC8280XP display resources or panel route unavailable\n");
        return -ENODEV;
    }
    int err = sc8280xp_dpu_probe(&config);
    if (err)
        printf("pd msm: fb: SC8280XP inherited scanout probe failed (%d)\n", err);
    return err;
}

// Inherited panel mode measured in sc8280xp-display.md §20.2.
const struct pd_msm_display_device pd_msm_x13s_display = {
    .board_compatible = "lenovo,thinkpad-x13s",
    .zap_firmware = "qcom/sc8280xp/LENOVO/21BX/qcdxkmsuc8280.mbn",
    .controller_compatible = "qcom,sc8280xp-mdss",
    .width = 1920, .height = 1200, .refresh = 60,
    .lines_per_frame = 1232, .line_period_ns = 13530,
    .probe = sc8280xp_probe_controller,
    .start = sc8280xp_dpu_start,
    .stop = sc8280xp_dpu_stop,
    .flip = sc8280xp_dpu_flip,
    .interrupt = sc8280xp_dpu_interrupt,
    .panic = sc8280xp_dpu_panic,
    .cursor_image = sc8280xp_dpu_cursor_image,
    .cursor_move = sc8280xp_dpu_cursor_move,
};
