// vt_vulkan.c - Vulkan Video (VK_KHR_video_decode_h264) hardware decoder for AMD amdgpu (RADV)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "vt_hwdec.h"
#include "vt_h264_parse.h"

typedef struct {
    void *lib;
    PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
    PFN_vkCreateInstance vkCreateInstance;
    PFN_vkDestroyInstance vkDestroyInstance;
    PFN_vkEnumeratePhysicalDevices vkEnumeratePhysicalDevices;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties2 vkGetPhysicalDeviceQueueFamilyProperties2;
    PFN_vkEnumerateDeviceExtensionProperties vkEnumerateDeviceExtensionProperties;
    PFN_vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties;
    PFN_vkGetPhysicalDeviceVideoCapabilitiesKHR vkGetPhysicalDeviceVideoCapabilitiesKHR;
    PFN_vkCreateDevice vkCreateDevice;
    PFN_vkGetDeviceProcAddr vkGetDeviceProcAddr;
    PFN_vkDestroyDevice vkDestroyDevice;
    PFN_vkGetDeviceQueue vkGetDeviceQueue;
    PFN_vkCreateCommandPool vkCreateCommandPool;
    PFN_vkDestroyCommandPool vkDestroyCommandPool;
    PFN_vkAllocateCommandBuffers vkAllocateCommandBuffers;
    PFN_vkBeginCommandBuffer vkBeginCommandBuffer;
    PFN_vkEndCommandBuffer vkEndCommandBuffer;
    PFN_vkResetCommandBuffer vkResetCommandBuffer;
    PFN_vkQueueSubmit vkQueueSubmit;
    PFN_vkQueueWaitIdle vkQueueWaitIdle;
    PFN_vkCreateFence vkCreateFence;
    PFN_vkDestroyFence vkDestroyFence;
    PFN_vkWaitForFences vkWaitForFences;
    PFN_vkResetFences vkResetFences;
    PFN_vkCreateBuffer vkCreateBuffer;
    PFN_vkDestroyBuffer vkDestroyBuffer;
    PFN_vkGetBufferMemoryRequirements vkGetBufferMemoryRequirements;
    PFN_vkAllocateMemory vkAllocateMemory;
    PFN_vkFreeMemory vkFreeMemory;
    PFN_vkBindBufferMemory vkBindBufferMemory;
    PFN_vkMapMemory vkMapMemory;
    PFN_vkUnmapMemory vkUnmapMemory;
    PFN_vkCreateImage vkCreateImage;
    PFN_vkDestroyImage vkDestroyImage;
    PFN_vkGetImageMemoryRequirements vkGetImageMemoryRequirements;
    PFN_vkBindImageMemory vkBindImageMemory;
    PFN_vkCreateImageView vkCreateImageView;
    PFN_vkDestroyImageView vkDestroyImageView;
    PFN_vkCmdPipelineBarrier vkCmdPipelineBarrier;
    PFN_vkCmdCopyImageToBuffer vkCmdCopyImageToBuffer;
    PFN_vkCreateVideoSessionKHR vkCreateVideoSessionKHR;
    PFN_vkDestroyVideoSessionKHR vkDestroyVideoSessionKHR;
    PFN_vkGetVideoSessionMemoryRequirementsKHR vkGetVideoSessionMemoryRequirementsKHR;
    PFN_vkBindVideoSessionMemoryKHR vkBindVideoSessionMemoryKHR;
    PFN_vkCreateVideoSessionParametersKHR vkCreateVideoSessionParametersKHR;
    PFN_vkDestroyVideoSessionParametersKHR vkDestroyVideoSessionParametersKHR;
    PFN_vkCmdBeginVideoCodingKHR vkCmdBeginVideoCodingKHR;
    PFN_vkCmdEndVideoCodingKHR vkCmdEndVideoCodingKHR;
    PFN_vkCmdControlVideoCodingKHR vkCmdControlVideoCodingKHR;
    PFN_vkCmdDecodeVideoKHR vkCmdDecodeVideoKHR;
} vk_funcs_t;

static int vk_load_instance(vk_funcs_t *f, VkInstance *instOut)
{
    memset(f, 0, sizeof(*f));
    static const char *const paths[] = { "/usr/lib/libvulkan.1.dylib", "libvulkan.1.dylib", "libvulkan.dylib" };
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]) && !f->lib; i++)
        f->lib = dlopen(paths[i], RTLD_LAZY | RTLD_LOCAL);
    if (!f->lib)
        return -1;
    f->vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)dlsym(f->lib, "vkGetInstanceProcAddr");
    if (!f->vkGetInstanceProcAddr) {
        dlclose(f->lib);
        return -1;
    }
    f->vkCreateInstance = (PFN_vkCreateInstance)f->vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkCreateInstance");
    if (!f->vkCreateInstance) {
        dlclose(f->lib);
        return -1;
    }

    VkApplicationInfo app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "VideoToolbox",
        .apiVersion = VK_API_VERSION_1_3,
    };
    VkInstanceCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
    };
    if (f->vkCreateInstance(&ci, NULL, instOut) != VK_SUCCESS) {
        dlclose(f->lib);
        return -1;
    }
    VkInstance inst = *instOut;
#define ILOAD(sym) f->sym = (PFN_##sym)f->vkGetInstanceProcAddr(inst, #sym)
    ILOAD(vkDestroyInstance);
    ILOAD(vkEnumeratePhysicalDevices);
    ILOAD(vkGetPhysicalDeviceQueueFamilyProperties2);
    ILOAD(vkEnumerateDeviceExtensionProperties);
    ILOAD(vkGetPhysicalDeviceMemoryProperties);
    ILOAD(vkGetPhysicalDeviceVideoCapabilitiesKHR);
    ILOAD(vkCreateDevice);
    ILOAD(vkGetDeviceProcAddr);
#undef ILOAD
    if (!f->vkDestroyInstance || !f->vkEnumeratePhysicalDevices ||
        !f->vkGetPhysicalDeviceQueueFamilyProperties2 || !f->vkEnumerateDeviceExtensionProperties ||
        !f->vkCreateDevice || !f->vkGetDeviceProcAddr) {
        if (f->vkDestroyInstance) f->vkDestroyInstance(inst, NULL);
        dlclose(f->lib);
        return -1;
    }
    return 0;
}

static uint32_t probe_phys_video_codecs(const vk_funcs_t *f, VkPhysicalDevice phys,
                                        uint32_t *decQOut, uint32_t *xferQOut)
{
    uint32_t qcount = 0;
    f->vkGetPhysicalDeviceQueueFamilyProperties2(phys, &qcount, NULL);
    if (qcount == 0) return 0;
    VkQueueFamilyProperties2 *qprops = calloc(qcount, sizeof(*qprops));
    if (!qprops) return 0;
    for (uint32_t i = 0; i < qcount; i++)
        qprops[i].sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2;
    f->vkGetPhysicalDeviceQueueFamilyProperties2(phys, &qcount, qprops);

    uint32_t decQ = UINT32_MAX, xferQ = UINT32_MAX;
    for (uint32_t i = 0; i < qcount; i++) {
        VkQueueFlags fl = qprops[i].queueFamilyProperties.queueFlags;
        if ((fl & VK_QUEUE_VIDEO_DECODE_BIT_KHR) && decQ == UINT32_MAX)
            decQ = i;
        if ((fl & (VK_QUEUE_TRANSFER_BIT | VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) && xferQ == UINT32_MAX)
            xferQ = i;
    }
    free(qprops);
    if (decQ == UINT32_MAX) return 0;
    if (xferQ == UINT32_MAX) xferQ = decQ;

    uint32_t ecount = 0;
    f->vkEnumerateDeviceExtensionProperties(phys, NULL, &ecount, NULL);
    if (ecount == 0) return 0;
    VkExtensionProperties *exts = calloc(ecount, sizeof(*exts));
    if (!exts) return 0;
    f->vkEnumerateDeviceExtensionProperties(phys, NULL, &ecount, exts);

    int has_vq = 0, has_vdq = 0;
    uint32_t mask = 0;
    for (uint32_t i = 0; i < ecount; i++) {
        if (strcmp(exts[i].extensionName, VK_KHR_VIDEO_QUEUE_EXTENSION_NAME) == 0) has_vq = 1;
        else if (strcmp(exts[i].extensionName, VK_KHR_VIDEO_DECODE_QUEUE_EXTENSION_NAME) == 0) has_vdq = 1;
        else if (strcmp(exts[i].extensionName, VK_KHR_VIDEO_DECODE_H264_EXTENSION_NAME) == 0) mask |= PDVD_CODEC_H264;
        else if (strcmp(exts[i].extensionName, VK_KHR_VIDEO_DECODE_H265_EXTENSION_NAME) == 0) mask |= PDVD_CODEC_HEVC;
        else if (strcmp(exts[i].extensionName, VK_KHR_VIDEO_DECODE_AV1_EXTENSION_NAME) == 0) mask |= PDVD_CODEC_AV1;
#ifdef VK_KHR_VIDEO_DECODE_VP9_EXTENSION_NAME
        else if (strcmp(exts[i].extensionName, VK_KHR_VIDEO_DECODE_VP9_EXTENSION_NAME) == 0) mask |= PDVD_CODEC_VP9;
#endif
    }
    free(exts);
    if (!has_vq || !has_vdq) return 0;
    if (decQOut) *decQOut = decQ;
    if (xferQOut) *xferQOut = xferQ;
    return mask;
}

uint32_t vt_vk_supported_codecs(void)
{
    vk_funcs_t f;
    VkInstance inst = VK_NULL_HANDLE;
    if (vk_load_instance(&f, &inst) < 0)
        return 0;

    uint32_t pcount = 0;
    uint32_t mask = 0;
    if (f.vkEnumeratePhysicalDevices(inst, &pcount, NULL) == VK_SUCCESS && pcount > 0) {
        VkPhysicalDevice *phys = calloc(pcount, sizeof(*phys));
        if (phys && f.vkEnumeratePhysicalDevices(inst, &pcount, phys) == VK_SUCCESS) {
            for (uint32_t i = 0; i < pcount; i++)
                mask |= probe_phys_video_codecs(&f, phys[i], NULL, NULL);
        }
        free(phys);
    }
    f.vkDestroyInstance(inst, NULL);
    dlclose(f.lib);
    return mask;
}

#define VK_MAX_SESSION_MEM 8
#define VK_DPB_SLOTS       4

struct vt_vk_session {
    vk_funcs_t f;
    VkInstance inst;
    VkPhysicalDevice phys;
    VkDevice dev;
    uint32_t dec_qfam;
    uint32_t xfer_qfam;
    VkQueue dec_q;
    VkQueue xfer_q;
    VkCommandPool dec_pool;
    VkCommandPool xfer_pool;
    VkCommandBuffer dec_cmd;
    VkCommandBuffer xfer_cmd;
    VkFence fence;

    VkVideoSessionKHR vsess;
    VkVideoSessionParametersKHR vparams;
    VkDeviceMemory sess_mem[VK_MAX_SESSION_MEM];
    uint32_t num_sess_mem;

    VkImage dpb_img[VK_DPB_SLOTS];
    VkDeviceMemory dpb_mem[VK_DPB_SLOTS];
    VkImageView dpb_view[VK_DPB_SLOTS];
    int dpb_layout_init[VK_DPB_SLOTS];
    int cur_slot;
    int session_reset_done;
    int coincide_dpb;
    VkDeviceSize bs_align;

    VkBuffer bs_buf;
    VkDeviceMemory bs_mem;
    size_t bs_size;

    VkBuffer readback_buf;
    VkDeviceMemory readback_mem;
    size_t readback_size;

    uint32_t coded_w;
    uint32_t coded_h;
    vt_h264_sps_t sps;
    vt_h264_pps_t pps;
};

static uint32_t find_mem_type(const vk_funcs_t *f, VkPhysicalDevice phys, uint32_t bits, VkMemoryPropertyFlags req)
{
    VkPhysicalDeviceMemoryProperties mp;
    f->vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & req) == req)
            return i;
    }
    return UINT32_MAX;
}

static void vk_parse_annexb_ps(vt_vk_session_t *s, const uint8_t *data, size_t len)
{
    size_t i = 0;
    while (i + 3 < len) {
        size_t sc = 0;
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) sc = 3;
        else if (i + 4 < len && data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 0 && data[i + 3] == 1) sc = 4;
        if (!sc) { i++; continue; }
        size_t start = i + sc;
        size_t j = start;
        while (j + 2 < len) {
            if (data[j] == 0 && data[j + 1] == 0 &&
                (data[j + 2] == 1 || (j + 3 < len && data[j + 2] == 0 && data[j + 3] == 1)))
                break;
            j++;
        }
        if (j + 2 >= len) j = len;
        if (j > start) {
            uint8_t nt = data[start] & 0x1fu;
            if (nt == 7) vt_h264_parse_sps(data + start, j - start, &s->sps);
            else if (nt == 8) vt_h264_parse_pps(data + start, j - start, &s->pps);
        }
        i = j;
    }
}

static int vk_ensure_buffer(vt_vk_session_t *s, VkBuffer *buf, VkDeviceMemory *mem, size_t *cap,
                            size_t need, VkBufferUsageFlags usage, const VkVideoProfileListInfoKHR *vplist)
{
    if (*buf != VK_NULL_HANDLE && *cap >= need)
        return 0;
    if (*buf != VK_NULL_HANDLE) { s->f.vkDestroyBuffer(s->dev, *buf, NULL); *buf = VK_NULL_HANDLE; }
    if (*mem != VK_NULL_HANDLE) { s->f.vkFreeMemory(s->dev, *mem, NULL); *mem = VK_NULL_HANDLE; }
    *cap = 0;

    VkBufferCreateInfo bi = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = vplist,
        .size = need,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    if (s->f.vkCreateBuffer(s->dev, &bi, NULL, buf) != VK_SUCCESS)
        return -1;
    VkMemoryRequirements mr;
    s->f.vkGetBufferMemoryRequirements(s->dev, *buf, &mr);
    uint32_t mt = find_mem_type(&s->f, s->phys, mr.memoryTypeBits,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mt == UINT32_MAX) return -1;
    VkMemoryAllocateInfo ai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = mr.size,
        .memoryTypeIndex = mt,
    };
    if (s->f.vkAllocateMemory(s->dev, &ai, NULL, mem) != VK_SUCCESS ||
        s->f.vkBindBufferMemory(s->dev, *buf, *mem, 0) != VK_SUCCESS)
        return -1;
    *cap = need;
    return 0;
}

static StdVideoH264ProfileIdc map_h264_profile(uint8_t idc)
{
    if (idc == 66) return STD_VIDEO_H264_PROFILE_IDC_BASELINE;
    if (idc == 77) return STD_VIDEO_H264_PROFILE_IDC_MAIN;
    return STD_VIDEO_H264_PROFILE_IDC_HIGH;
}

static int vk_ensure_video_session(vt_vk_session_t *s)
{
    uint32_t cw = (s->sps.width + 15u) & ~15u;
    uint32_t ch = (s->sps.height + 15u) & ~15u;
    if (cw == 0 || ch == 0) return -1;
    if (s->vsess != VK_NULL_HANDLE && s->coded_w == cw && s->coded_h == ch)
        return 0;

    // Tear down any previous session
    if (s->vparams != VK_NULL_HANDLE) { s->f.vkDestroyVideoSessionParametersKHR(s->dev, s->vparams, NULL); s->vparams = VK_NULL_HANDLE; }
    if (s->vsess != VK_NULL_HANDLE) { s->f.vkDestroyVideoSessionKHR(s->dev, s->vsess, NULL); s->vsess = VK_NULL_HANDLE; }
    for (uint32_t i = 0; i < s->num_sess_mem; i++) {
        if (s->sess_mem[i] != VK_NULL_HANDLE) { s->f.vkFreeMemory(s->dev, s->sess_mem[i], NULL); s->sess_mem[i] = VK_NULL_HANDLE; }
    }
    s->num_sess_mem = 0;
    for (int i = 0; i < VK_DPB_SLOTS; i++) {
        if (s->dpb_view[i] != VK_NULL_HANDLE) { s->f.vkDestroyImageView(s->dev, s->dpb_view[i], NULL); s->dpb_view[i] = VK_NULL_HANDLE; }
        if (s->dpb_img[i] != VK_NULL_HANDLE) { s->f.vkDestroyImage(s->dev, s->dpb_img[i], NULL); s->dpb_img[i] = VK_NULL_HANDLE; }
        if (s->dpb_mem[i] != VK_NULL_HANDLE) { s->f.vkFreeMemory(s->dev, s->dpb_mem[i], NULL); s->dpb_mem[i] = VK_NULL_HANDLE; }
        s->dpb_layout_init[i] = 0;
    }

    VkVideoDecodeH264ProfileInfoKHR h264Prof = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_PROFILE_INFO_KHR,
        .stdProfileIdc = map_h264_profile(s->sps.profile_idc),
        .pictureLayout = VK_VIDEO_DECODE_H264_PICTURE_LAYOUT_PROGRESSIVE_KHR,
    };
    VkVideoProfileInfoKHR prof = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR,
        .pNext = &h264Prof,
        .videoCodecOperation = VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR,
        .chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR,
        .lumaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR,
        .chromaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR,
    };
    VkVideoDecodeH264CapabilitiesKHR h264Caps = { .sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_CAPABILITIES_KHR };
    VkVideoDecodeCapabilitiesKHR decCaps = { .sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_CAPABILITIES_KHR, .pNext = &h264Caps };
    VkVideoCapabilitiesKHR caps = { .sType = VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR, .pNext = &decCaps };
    if (s->f.vkGetPhysicalDeviceVideoCapabilitiesKHR(s->phys, &prof, &caps) != VK_SUCCESS)
        return -1;

    s->coincide_dpb = (decCaps.flags & VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_COINCIDE_BIT_KHR) != 0;
    s->bs_align = caps.minBitstreamBufferSizeAlignment > 0 ? caps.minBitstreamBufferSizeAlignment : 256;

    VkExtensionProperties stdVer = caps.stdHeaderVersion;
    VkVideoSessionCreateInfoKHR vsci = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_CREATE_INFO_KHR,
        .queueFamilyIndex = s->dec_qfam,
        .pVideoProfile = &prof,
        .pictureFormat = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
        .maxCodedExtent = { cw, ch },
        .referencePictureFormat = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
        .maxDpbSlots = VK_DPB_SLOTS,
        .maxActiveReferencePictures = VK_DPB_SLOTS - 1,
        .pStdHeaderVersion = &stdVer,
    };
    if (s->f.vkCreateVideoSessionKHR(s->dev, &vsci, NULL, &s->vsess) != VK_SUCCESS)
        return -1;

    uint32_t mcount = 0;
    s->f.vkGetVideoSessionMemoryRequirementsKHR(s->dev, s->vsess, &mcount, NULL);
    if (mcount > VK_MAX_SESSION_MEM) mcount = VK_MAX_SESSION_MEM;
    if (mcount > 0) {
        VkVideoSessionMemoryRequirementsKHR mreqs[VK_MAX_SESSION_MEM];
        VkBindVideoSessionMemoryInfoKHR binds[VK_MAX_SESSION_MEM];
        for (uint32_t i = 0; i < mcount; i++) {
            memset(&mreqs[i], 0, sizeof(mreqs[i]));
            mreqs[i].sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_MEMORY_REQUIREMENTS_KHR;
        }
        if (s->f.vkGetVideoSessionMemoryRequirementsKHR(s->dev, s->vsess, &mcount, mreqs) != VK_SUCCESS)
            return -1;
        for (uint32_t i = 0; i < mcount; i++) {
            uint32_t mt = find_mem_type(&s->f, s->phys, mreqs[i].memoryRequirements.memoryTypeBits,
                                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (mt == UINT32_MAX)
                mt = find_mem_type(&s->f, s->phys, mreqs[i].memoryRequirements.memoryTypeBits, 0);
            if (mt == UINT32_MAX) return -1;
            VkMemoryAllocateInfo ai = {
                .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                .allocationSize = mreqs[i].memoryRequirements.size,
                .memoryTypeIndex = mt,
            };
            if (s->f.vkAllocateMemory(s->dev, &ai, NULL, &s->sess_mem[i]) != VK_SUCCESS)
                return -1;
            s->num_sess_mem = i + 1;
            binds[i] = (VkBindVideoSessionMemoryInfoKHR){
                .sType = VK_STRUCTURE_TYPE_BIND_VIDEO_SESSION_MEMORY_INFO_KHR,
                .memoryBindIndex = mreqs[i].memoryBindIndex,
                .memory = s->sess_mem[i],
                .memoryOffset = 0,
                .memorySize = mreqs[i].memoryRequirements.size,
            };
        }
        if (s->f.vkBindVideoSessionMemoryKHR(s->dev, s->vsess, mcount, binds) != VK_SUCCESS)
            return -1;
    }

    // Build StdVideoH264 SPS + PPS for session parameters
    StdVideoH264SequenceParameterSet stdSps;
    memset(&stdSps, 0, sizeof(stdSps));
    stdSps.flags.frame_mbs_only_flag = s->sps.frame_mbs_only_flag;
    stdSps.flags.direct_8x8_inference_flag = s->sps.direct_8x8_inference_flag;
    stdSps.flags.gaps_in_frame_num_value_allowed_flag = s->sps.gaps_in_frame_num_value_allowed_flag;
    stdSps.flags.mb_adaptive_frame_field_flag = s->sps.mb_adaptive_frame_field_flag;
    stdSps.flags.frame_cropping_flag = s->sps.frame_cropping_flag;
    stdSps.profile_idc = map_h264_profile(s->sps.profile_idc);
    stdSps.level_idc = STD_VIDEO_H264_LEVEL_IDC_4_1;
    stdSps.chroma_format_idc = STD_VIDEO_H264_CHROMA_FORMAT_IDC_420;
    stdSps.seq_parameter_set_id = s->sps.sps_id;
    stdSps.bit_depth_luma_minus8 = s->sps.bit_depth_luma_minus8;
    stdSps.bit_depth_chroma_minus8 = s->sps.bit_depth_chroma_minus8;
    stdSps.log2_max_frame_num_minus4 = s->sps.log2_max_frame_num_minus4;
    stdSps.pic_order_cnt_type = (StdVideoH264PocType)s->sps.pic_order_cnt_type;
    stdSps.log2_max_pic_order_cnt_lsb_minus4 = s->sps.log2_max_pic_order_cnt_lsb_minus4;
    stdSps.max_num_ref_frames = s->sps.max_num_ref_frames;
    stdSps.pic_width_in_mbs_minus1 = s->sps.pic_width_in_mbs_minus1;
    stdSps.pic_height_in_map_units_minus1 = s->sps.pic_height_in_map_units_minus1;
    stdSps.frame_crop_left_offset = s->sps.crop_left;
    stdSps.frame_crop_right_offset = s->sps.crop_right;
    stdSps.frame_crop_top_offset = s->sps.crop_top;
    stdSps.frame_crop_bottom_offset = s->sps.crop_bottom;

    StdVideoH264PictureParameterSet stdPps;
    memset(&stdPps, 0, sizeof(stdPps));
    stdPps.flags.transform_8x8_mode_flag = s->pps.transform_8x8_mode_flag;
    stdPps.flags.redundant_pic_cnt_present_flag = s->pps.redundant_pic_cnt_present_flag;
    stdPps.flags.constrained_intra_pred_flag = s->pps.constrained_intra_pred_flag;
    stdPps.flags.deblocking_filter_control_present_flag = s->pps.deblocking_filter_control_present_flag;
    stdPps.flags.weighted_pred_flag = s->pps.weighted_pred_flag;
    stdPps.flags.bottom_field_pic_order_in_frame_present_flag = s->pps.bottom_field_pic_order_in_frame_present_flag;
    stdPps.flags.entropy_coding_mode_flag = s->pps.entropy_coding_mode_flag;
    stdPps.seq_parameter_set_id = s->pps.sps_id;
    stdPps.pic_parameter_set_id = s->pps.pps_id;
    stdPps.num_ref_idx_l0_default_active_minus1 = s->pps.num_ref_idx_l0_default_active_minus1;
    stdPps.num_ref_idx_l1_default_active_minus1 = s->pps.num_ref_idx_l1_default_active_minus1;
    stdPps.weighted_bipred_idc = (StdVideoH264WeightedBipredIdc)s->pps.weighted_bipred_idc;
    stdPps.pic_init_qp_minus26 = s->pps.pic_init_qp_minus26;
    stdPps.pic_init_qs_minus26 = s->pps.pic_init_qs_minus26;
    stdPps.chroma_qp_index_offset = s->pps.chroma_qp_index_offset;
    stdPps.second_chroma_qp_index_offset = s->pps.second_chroma_qp_index_offset;

    VkVideoDecodeH264SessionParametersAddInfoKHR h264Add = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_SESSION_PARAMETERS_ADD_INFO_KHR,
        .stdSPSCount = 1,
        .pStdSPSs = &stdSps,
        .stdPPSCount = 1,
        .pStdPPSs = &stdPps,
    };
    VkVideoDecodeH264SessionParametersCreateInfoKHR h264P = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_SESSION_PARAMETERS_CREATE_INFO_KHR,
        .maxStdSPSCount = 4,
        .maxStdPPSCount = 4,
        .pParametersAddInfo = &h264Add,
    };
    VkVideoSessionParametersCreateInfoKHR vspci = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_PARAMETERS_CREATE_INFO_KHR,
        .pNext = &h264P,
        .videoSession = s->vsess,
    };
    if (s->f.vkCreateVideoSessionParametersKHR(s->dev, &vspci, NULL, &s->vparams) != VK_SUCCESS)
        return -1;

    VkVideoProfileListInfoKHR plist = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR,
        .profileCount = 1,
        .pProfiles = &prof,
    };
    uint32_t qfams[2] = { s->dec_qfam, s->xfer_qfam };
    for (int i = 0; i < VK_DPB_SLOTS; i++) {
        VkImageCreateInfo ici = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .pNext = &plist,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
            .extent = { cw, ch, 1 },
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR | VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
            .sharingMode = (s->dec_qfam == s->xfer_qfam) ? VK_SHARING_MODE_EXCLUSIVE : VK_SHARING_MODE_CONCURRENT,
            .queueFamilyIndexCount = (s->dec_qfam == s->xfer_qfam) ? 0u : 2u,
            .pQueueFamilyIndices = (s->dec_qfam == s->xfer_qfam) ? NULL : qfams,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        if (s->f.vkCreateImage(s->dev, &ici, NULL, &s->dpb_img[i]) != VK_SUCCESS)
            return -1;
        VkMemoryRequirements mr;
        s->f.vkGetImageMemoryRequirements(s->dev, s->dpb_img[i], &mr);
        uint32_t mt = find_mem_type(&s->f, s->phys, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (mt == UINT32_MAX) mt = find_mem_type(&s->f, s->phys, mr.memoryTypeBits, 0);
        if (mt == UINT32_MAX) return -1;
        VkMemoryAllocateInfo ai = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = mr.size,
            .memoryTypeIndex = mt,
        };
        if (s->f.vkAllocateMemory(s->dev, &ai, NULL, &s->dpb_mem[i]) != VK_SUCCESS ||
            s->f.vkBindImageMemory(s->dev, s->dpb_img[i], s->dpb_mem[i], 0) != VK_SUCCESS)
            return -1;
        VkImageViewCreateInfo ivci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = s->dpb_img[i],
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
            .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
        };
        if (s->f.vkCreateImageView(s->dev, &ivci, NULL, &s->dpb_view[i]) != VK_SUCCESS)
            return -1;
    }

    s->coded_w = cw;
    s->coded_h = ch;
    s->session_reset_done = 0;
    return 0;
}

vt_vk_session_t *vt_vk_create(uint32_t fourcc, uint32_t width, uint32_t height,
                              const uint8_t *extradata_annexb, size_t extradata_len)
{
    (void)width;
    (void)height;
    if (fourcc != 0x61766331u) /* H.264 'avc1' */
        return NULL;

    vt_vk_session_t *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    if (vk_load_instance(&s->f, &s->inst) < 0) {
        free(s);
        return NULL;
    }

    uint32_t pcount = 0;
    if (s->f.vkEnumeratePhysicalDevices(s->inst, &pcount, NULL) != VK_SUCCESS || pcount == 0)
        goto fail;
    VkPhysicalDevice *phys = calloc(pcount, sizeof(*phys));
    if (!phys || s->f.vkEnumeratePhysicalDevices(s->inst, &pcount, phys) != VK_SUCCESS) {
        free(phys);
        goto fail;
    }
    for (uint32_t i = 0; i < pcount; i++) {
        uint32_t dq = 0, xq = 0;
        if (probe_phys_video_codecs(&s->f, phys[i], &dq, &xq) & PDVD_CODEC_H264) {
            s->phys = phys[i];
            s->dec_qfam = dq;
            s->xfer_qfam = xq;
            break;
        }
    }
    free(phys);
    if (s->phys == VK_NULL_HANDLE)
        goto fail;

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qcis[2];
    uint32_t qci_cnt = 1;
    qcis[0] = (VkDeviceQueueCreateInfo){
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = s->dec_qfam,
        .queueCount = 1,
        .pQueuePriorities = &prio,
    };
    if (s->xfer_qfam != s->dec_qfam) {
        qcis[1] = (VkDeviceQueueCreateInfo){
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = s->xfer_qfam,
            .queueCount = 1,
            .pQueuePriorities = &prio,
        };
        qci_cnt = 2;
    }
    static const char *const exts[] = {
        VK_KHR_VIDEO_QUEUE_EXTENSION_NAME,
        VK_KHR_VIDEO_DECODE_QUEUE_EXTENSION_NAME,
        VK_KHR_VIDEO_DECODE_H264_EXTENSION_NAME,
    };
    VkDeviceCreateInfo dci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = qci_cnt,
        .pQueueCreateInfos = qcis,
        .enabledExtensionCount = 3,
        .ppEnabledExtensionNames = exts,
    };
    if (s->f.vkCreateDevice(s->phys, &dci, NULL, &s->dev) != VK_SUCCESS)
        goto fail;

#define DLOAD(sym) s->f.sym = (PFN_##sym)s->f.vkGetDeviceProcAddr(s->dev, #sym)
    DLOAD(vkDestroyDevice);
    DLOAD(vkGetDeviceQueue);
    DLOAD(vkCreateCommandPool);
    DLOAD(vkDestroyCommandPool);
    DLOAD(vkAllocateCommandBuffers);
    DLOAD(vkBeginCommandBuffer);
    DLOAD(vkEndCommandBuffer);
    DLOAD(vkResetCommandBuffer);
    DLOAD(vkQueueSubmit);
    DLOAD(vkQueueWaitIdle);
    DLOAD(vkCreateFence);
    DLOAD(vkDestroyFence);
    DLOAD(vkWaitForFences);
    DLOAD(vkResetFences);
    DLOAD(vkCreateBuffer);
    DLOAD(vkDestroyBuffer);
    DLOAD(vkGetBufferMemoryRequirements);
    DLOAD(vkAllocateMemory);
    DLOAD(vkFreeMemory);
    DLOAD(vkBindBufferMemory);
    DLOAD(vkMapMemory);
    DLOAD(vkUnmapMemory);
    DLOAD(vkCreateImage);
    DLOAD(vkDestroyImage);
    DLOAD(vkGetImageMemoryRequirements);
    DLOAD(vkBindImageMemory);
    DLOAD(vkCreateImageView);
    DLOAD(vkDestroyImageView);
    DLOAD(vkCmdPipelineBarrier);
    DLOAD(vkCmdCopyImageToBuffer);
    DLOAD(vkCreateVideoSessionKHR);
    DLOAD(vkDestroyVideoSessionKHR);
    DLOAD(vkGetVideoSessionMemoryRequirementsKHR);
    DLOAD(vkBindVideoSessionMemoryKHR);
    DLOAD(vkCreateVideoSessionParametersKHR);
    DLOAD(vkDestroyVideoSessionParametersKHR);
    DLOAD(vkCmdBeginVideoCodingKHR);
    DLOAD(vkCmdEndVideoCodingKHR);
    DLOAD(vkCmdControlVideoCodingKHR);
    DLOAD(vkCmdDecodeVideoKHR);
#undef DLOAD

    if (!s->f.vkCreateVideoSessionKHR || !s->f.vkCmdDecodeVideoKHR)
        goto fail;

    s->f.vkGetDeviceQueue(s->dev, s->dec_qfam, 0, &s->dec_q);
    s->f.vkGetDeviceQueue(s->dev, s->xfer_qfam, 0, &s->xfer_q);

    VkCommandPoolCreateInfo cpci = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = s->dec_qfam,
    };
    if (s->f.vkCreateCommandPool(s->dev, &cpci, NULL, &s->dec_pool) != VK_SUCCESS)
        goto fail;
    cpci.queueFamilyIndex = s->xfer_qfam;
    if (s->f.vkCreateCommandPool(s->dev, &cpci, NULL, &s->xfer_pool) != VK_SUCCESS)
        goto fail;

    VkCommandBufferAllocateInfo cbai = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = s->dec_pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    if (s->f.vkAllocateCommandBuffers(s->dev, &cbai, &s->dec_cmd) != VK_SUCCESS)
        goto fail;
    cbai.commandPool = s->xfer_pool;
    if (s->f.vkAllocateCommandBuffers(s->dev, &cbai, &s->xfer_cmd) != VK_SUCCESS)
        goto fail;

    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    if (s->f.vkCreateFence(s->dev, &fci, NULL, &s->fence) != VK_SUCCESS)
        goto fail;

    if (extradata_annexb && extradata_len > 0)
        vk_parse_annexb_ps(s, extradata_annexb, extradata_len);

    return s;
fail:
    vt_vk_destroy(s);
    return NULL;
}

int vt_vk_decode(vt_vk_session_t *s, const uint8_t *annexb, size_t len,
                 int64_t pts, vt_hwdec_frame_cb_t cb, void *cb_ctx)
{
    if (!s || !annexb || len == 0)
        return -1;

    vk_parse_annexb_ps(s, annexb, len);
    if (!s->sps.valid || !s->pps.valid)
        return -1;
    if (vk_ensure_video_session(s) < 0)
        return -1;

    const uint8_t *slice_nal = NULL;
    size_t slice_len = 0;
    size_t i = 0;
    while (i + 3 < len) {
        size_t sc = 0;
        if (annexb[i] == 0 && annexb[i + 1] == 0 && annexb[i + 2] == 1) sc = 3;
        else if (i + 4 < len && annexb[i] == 0 && annexb[i + 1] == 0 && annexb[i + 2] == 0 && annexb[i + 3] == 1) sc = 4;
        if (!sc) { i++; continue; }
        size_t start = i + sc;
        size_t j = start;
        while (j + 2 < len) {
            if (annexb[j] == 0 && annexb[j + 1] == 0 &&
                (annexb[j + 2] == 1 || (j + 3 < len && annexb[j + 2] == 0 && annexb[j + 3] == 1)))
                break;
            j++;
        }
        if (j + 2 >= len) j = len;
        if (j > start) {
            uint8_t nt = annexb[start] & 0x1fu;
            if (nt == 1 || nt == 5) {
                slice_nal = annexb + start;
                slice_len = j - start;
                break;
            }
        }
        i = j;
    }
    if (!slice_nal || slice_len == 0)
        return 0;

    vt_h264_slice_hdr_t sh;
    if (vt_h264_parse_slice_hdr(slice_nal, slice_len, &s->sps, &s->pps, &sh) < 0)
        return -1;

    VkVideoDecodeH264ProfileInfoKHR h264Prof = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_PROFILE_INFO_KHR,
        .stdProfileIdc = map_h264_profile(s->sps.profile_idc),
        .pictureLayout = VK_VIDEO_DECODE_H264_PICTURE_LAYOUT_PROGRESSIVE_KHR,
    };
    VkVideoProfileInfoKHR prof = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR,
        .pNext = &h264Prof,
        .videoCodecOperation = VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR,
        .chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR,
        .lumaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR,
        .chromaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR,
    };
    VkVideoProfileListInfoKHR plist = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR,
        .profileCount = 1,
        .pProfiles = &prof,
    };

    size_t raw_bs = 3 + slice_len;
    size_t aligned_bs = (raw_bs + (size_t)s->bs_align - 1u) & ~((size_t)s->bs_align - 1u);
    if (vk_ensure_buffer(s, &s->bs_buf, &s->bs_mem, &s->bs_size, aligned_bs,
                         VK_BUFFER_USAGE_VIDEO_DECODE_SRC_BIT_KHR, &plist) < 0)
        return -1;

    void *mapped = NULL;
    if (s->f.vkMapMemory(s->dev, s->bs_mem, 0, aligned_bs, 0, &mapped) != VK_SUCCESS)
        return -1;
    uint8_t *bs_dst = (uint8_t *)mapped;
    bs_dst[0] = 0x00; bs_dst[1] = 0x00; bs_dst[2] = 0x01;
    memcpy(bs_dst + 3, slice_nal, slice_len);
    if (aligned_bs > raw_bs)
        memset(bs_dst + raw_bs, 0, aligned_bs - raw_bs);
    s->f.vkUnmapMemory(s->dev, s->bs_mem);

    int slot = s->cur_slot;
    s->cur_slot = (s->cur_slot + 1) % VK_DPB_SLOTS;

    s->f.vkResetCommandBuffer(s->dec_cmd, 0);
    VkCommandBufferBeginInfo cbbi = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    s->f.vkBeginCommandBuffer(s->dec_cmd, &cbbi);

    VkImageMemoryBarrier to_dec = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = 0,
        .dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .oldLayout = s->dpb_layout_init[slot] ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = s->coincide_dpb ? VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR : VK_IMAGE_LAYOUT_VIDEO_DECODE_DST_KHR,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = s->dpb_img[slot],
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
    };
    s->f.vkCmdPipelineBarrier(s->dec_cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                              0, 0, NULL, 0, NULL, 1, &to_dec);

    VkVideoPictureResourceInfoKHR dstRes = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR,
        .codedOffset = { 0, 0 },
        .codedExtent = { s->coded_w, s->coded_h },
        .baseArrayLayer = 0,
        .imageViewBinding = s->dpb_view[slot],
    };
    StdVideoDecodeH264ReferenceInfo stdRef;
    memset(&stdRef, 0, sizeof(stdRef));
    stdRef.FrameNum = sh.frame_num;
    stdRef.PicOrderCnt[0] = sh.pic_order_cnt_lsb;
    stdRef.PicOrderCnt[1] = sh.pic_order_cnt_lsb;
    VkVideoDecodeH264DpbSlotInfoKHR dpbH264 = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_DPB_SLOT_INFO_KHR,
        .pStdReferenceInfo = &stdRef,
    };
    VkVideoReferenceSlotInfoKHR setupSlot = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR,
        .pNext = &dpbH264,
        .slotIndex = slot,
        .pPictureResource = &dstRes,
    };

    VkVideoBeginCodingInfoKHR bci = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_BEGIN_CODING_INFO_KHR,
        .videoSession = s->vsess,
        .videoSessionParameters = s->vparams,
        .referenceSlotCount = 1,
        .pReferenceSlots = &setupSlot,
    };
    s->f.vkCmdBeginVideoCodingKHR(s->dec_cmd, &bci);

    if (!s->session_reset_done) {
        VkVideoCodingControlInfoKHR ctrl = {
            .sType = VK_STRUCTURE_TYPE_VIDEO_CODING_CONTROL_INFO_KHR,
            .flags = VK_VIDEO_CODING_CONTROL_RESET_BIT_KHR,
        };
        s->f.vkCmdControlVideoCodingKHR(s->dec_cmd, &ctrl);
        s->session_reset_done = 1;
    }

    StdVideoDecodeH264PictureInfo stdPic;
    memset(&stdPic, 0, sizeof(stdPic));
    stdPic.flags.is_intra = (sh.slice_type == 2 || sh.slice_type == 4);
    stdPic.flags.IdrPicFlag = (sh.nal_unit_type == 5);
    stdPic.flags.is_reference = (sh.nal_ref_idc != 0);
    stdPic.seq_parameter_set_id = s->sps.sps_id;
    stdPic.pic_parameter_set_id = s->pps.pps_id;
    stdPic.frame_num = sh.frame_num;
    stdPic.idr_pic_id = sh.idr_pic_id;
    stdPic.PicOrderCnt[0] = sh.pic_order_cnt_lsb;
    stdPic.PicOrderCnt[1] = sh.pic_order_cnt_lsb;

    uint32_t sliceOff = 0;
    VkVideoDecodeH264PictureInfoKHR h264Pic = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_PICTURE_INFO_KHR,
        .pStdPictureInfo = &stdPic,
        .sliceCount = 1,
        .pSliceOffsets = &sliceOff,
    };
    VkVideoDecodeInfoKHR decInfo = {
        .sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_INFO_KHR,
        .pNext = &h264Pic,
        .srcBuffer = s->bs_buf,
        .srcBufferOffset = 0,
        .srcBufferRange = aligned_bs,
        .dstPictureResource = dstRes,
        .pSetupReferenceSlot = &setupSlot,
    };
    s->f.vkCmdDecodeVideoKHR(s->dec_cmd, &decInfo);

    VkVideoEndCodingInfoKHR eci = { .sType = VK_STRUCTURE_TYPE_VIDEO_END_CODING_INFO_KHR };
    s->f.vkCmdEndVideoCodingKHR(s->dec_cmd, &eci);
    s->f.vkEndCommandBuffer(s->dec_cmd);

    s->f.vkResetFences(s->dev, 1, &s->fence);
    VkSubmitInfo si = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers = &s->dec_cmd,
    };
    if (s->f.vkQueueSubmit(s->dec_q, 1, &si, s->fence) != VK_SUCCESS ||
        s->f.vkWaitForFences(s->dev, 1, &s->fence, VK_TRUE, 5000000000ULL) != VK_SUCCESS)
        return -1;

    // Copy NV12 planes to host-visible readback buffer
    uint32_t w = s->sps.width;
    uint32_t h = s->sps.height;
    size_t y_bytes = (size_t)w * (size_t)h;
    size_t uv_bytes = (size_t)w * (size_t)(h / 2);
    size_t total_bytes = y_bytes + uv_bytes;
    if (vk_ensure_buffer(s, &s->readback_buf, &s->readback_mem, &s->readback_size, total_bytes,
                         VK_BUFFER_USAGE_TRANSFER_DST_BIT, NULL) < 0)
        return -1;

    s->f.vkResetCommandBuffer(s->xfer_cmd, 0);
    s->f.vkBeginCommandBuffer(s->xfer_cmd, &cbbi);

    VkImageMemoryBarrier to_xfer = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
        .oldLayout = s->coincide_dpb ? VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR : VK_IMAGE_LAYOUT_VIDEO_DECODE_DST_KHR,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = s->dpb_img[slot],
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
    };
    s->f.vkCmdPipelineBarrier(s->xfer_cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                              0, 0, NULL, 0, NULL, 1, &to_xfer);

    VkBufferImageCopy copies[2] = {
        {
            .bufferOffset = 0,
            .bufferRowLength = w,
            .bufferImageHeight = h,
            .imageSubresource = { VK_IMAGE_ASPECT_PLANE_0_BIT, 0, 0, 1 },
            .imageExtent = { w, h, 1 },
        },
        {
            .bufferOffset = y_bytes,
            .bufferRowLength = w / 2,
            .bufferImageHeight = h / 2,
            .imageSubresource = { VK_IMAGE_ASPECT_PLANE_1_BIT, 0, 0, 1 },
            .imageExtent = { w / 2, h / 2, 1 },
        },
    };
    s->f.vkCmdCopyImageToBuffer(s->xfer_cmd, s->dpb_img[slot], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                s->readback_buf, 2, copies);
    s->f.vkEndCommandBuffer(s->xfer_cmd);
    s->dpb_layout_init[slot] = 1;

    s->f.vkResetFences(s->dev, 1, &s->fence);
    si.pCommandBuffers = &s->xfer_cmd;
    if (s->f.vkQueueSubmit(s->xfer_q, 1, &si, s->fence) != VK_SUCCESS ||
        s->f.vkWaitForFences(s->dev, 1, &s->fence, VK_TRUE, 5000000000ULL) != VK_SUCCESS)
        return -1;

    if (s->f.vkMapMemory(s->dev, s->readback_mem, 0, total_bytes, 0, &mapped) != VK_SUCCESS)
        return -1;
    const uint8_t *base = (const uint8_t *)mapped;
    if (cb)
        cb(cb_ctx, pts, w, h, base, w, base + y_bytes, w);
    s->f.vkUnmapMemory(s->dev, s->readback_mem);
    return 0;
}

void vt_vk_destroy(vt_vk_session_t *s)
{
    if (!s) return;
    if (s->dev != VK_NULL_HANDLE) {
        if (s->dec_q) s->f.vkQueueWaitIdle(s->dec_q);
        if (s->xfer_q && s->xfer_q != s->dec_q) s->f.vkQueueWaitIdle(s->xfer_q);
        if (s->readback_buf != VK_NULL_HANDLE) s->f.vkDestroyBuffer(s->dev, s->readback_buf, NULL);
        if (s->readback_mem != VK_NULL_HANDLE) s->f.vkFreeMemory(s->dev, s->readback_mem, NULL);
        if (s->bs_buf != VK_NULL_HANDLE) s->f.vkDestroyBuffer(s->dev, s->bs_buf, NULL);
        if (s->bs_mem != VK_NULL_HANDLE) s->f.vkFreeMemory(s->dev, s->bs_mem, NULL);
        for (int i = 0; i < VK_DPB_SLOTS; i++) {
            if (s->dpb_view[i] != VK_NULL_HANDLE) s->f.vkDestroyImageView(s->dev, s->dpb_view[i], NULL);
            if (s->dpb_img[i] != VK_NULL_HANDLE) s->f.vkDestroyImage(s->dev, s->dpb_img[i], NULL);
            if (s->dpb_mem[i] != VK_NULL_HANDLE) s->f.vkFreeMemory(s->dev, s->dpb_mem[i], NULL);
        }
        if (s->vparams != VK_NULL_HANDLE) s->f.vkDestroyVideoSessionParametersKHR(s->dev, s->vparams, NULL);
        if (s->vsess != VK_NULL_HANDLE) s->f.vkDestroyVideoSessionKHR(s->dev, s->vsess, NULL);
        for (uint32_t i = 0; i < s->num_sess_mem; i++) {
            if (s->sess_mem[i] != VK_NULL_HANDLE) s->f.vkFreeMemory(s->dev, s->sess_mem[i], NULL);
        }
        if (s->fence != VK_NULL_HANDLE) s->f.vkDestroyFence(s->dev, s->fence, NULL);
        if (s->dec_pool != VK_NULL_HANDLE) s->f.vkDestroyCommandPool(s->dev, s->dec_pool, NULL);
        if (s->xfer_pool != VK_NULL_HANDLE) s->f.vkDestroyCommandPool(s->dev, s->xfer_pool, NULL);
        s->f.vkDestroyDevice(s->dev, NULL);
    }
    if (s->inst != VK_NULL_HANDLE)
        s->f.vkDestroyInstance(s->inst, NULL);
    if (s->f.lib)
        dlclose(s->f.lib);
    free(s);
}
