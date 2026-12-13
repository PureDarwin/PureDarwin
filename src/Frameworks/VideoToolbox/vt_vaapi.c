// vt_vaapi.c - VA-API DRM hardware video decoder for AMD radeon (r600 UVD) and amdgpu (radeonsi UVD/VCN)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <dlfcn.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <va/va.h>
#include <va/va_drm.h>

#include "vt_hwdec.h"
#include "vt_h264_parse.h"

typedef struct {
    void *libva;
    void *libva_drm;
    VADisplay (*vaGetDisplayDRM)(int fd);
    VAStatus (*vaInitialize)(VADisplay dpy, int *major, int *minor);
    VAStatus (*vaTerminate)(VADisplay dpy);
    int (*vaMaxNumProfiles)(VADisplay dpy);
    int (*vaMaxNumEntrypoints)(VADisplay dpy);
    VAStatus (*vaQueryConfigProfiles)(VADisplay dpy, VAProfile *profiles, int *num);
    VAStatus (*vaQueryConfigEntrypoints)(VADisplay dpy, VAProfile profile, VAEntrypoint *eps, int *num);
    VAStatus (*vaCreateConfig)(VADisplay dpy, VAProfile profile, VAEntrypoint ep, VAConfigAttrib *attribs, int nattribs, VAConfigID *cfg);
    VAStatus (*vaDestroyConfig)(VADisplay dpy, VAConfigID cfg);
    VAStatus (*vaCreateSurfaces)(VADisplay dpy, unsigned int fmt, unsigned int w, unsigned int h, VASurfaceID *surfs, unsigned int nsurfs, VASurfaceAttrib *attribs, unsigned int nattribs);
    VAStatus (*vaDestroySurfaces)(VADisplay dpy, VASurfaceID *surfs, int nsurfs);
    VAStatus (*vaCreateContext)(VADisplay dpy, VAConfigID cfg, int w, int h, int flag, VASurfaceID *rt, int nrt, VAContextID *ctx);
    VAStatus (*vaDestroyContext)(VADisplay dpy, VAContextID ctx);
    VAStatus (*vaCreateBuffer)(VADisplay dpy, VAContextID ctx, VABufferType type, unsigned int size, unsigned int num, void *data, VABufferID *buf);
    VAStatus (*vaDestroyBuffer)(VADisplay dpy, VABufferID buf);
    VAStatus (*vaBeginPicture)(VADisplay dpy, VAContextID ctx, VASurfaceID rt);
    VAStatus (*vaRenderPicture)(VADisplay dpy, VAContextID ctx, VABufferID *bufs, int nbufs);
    VAStatus (*vaEndPicture)(VADisplay dpy, VAContextID ctx);
    VAStatus (*vaSyncSurface)(VADisplay dpy, VASurfaceID surf);
    VAStatus (*vaDeriveImage)(VADisplay dpy, VASurfaceID surf, VAImage *img);
    VAStatus (*vaQueryImageFormats)(VADisplay dpy, VAImageFormat *fmts, int *num);
    int (*vaMaxNumImageFormats)(VADisplay dpy);
    VAStatus (*vaCreateImage)(VADisplay dpy, VAImageFormat *fmt, int w, int h, VAImage *img);
    VAStatus (*vaGetImage)(VADisplay dpy, VASurfaceID surf, int x, int y, unsigned int w, unsigned int h, VAImageID img);
    VAStatus (*vaDestroyImage)(VADisplay dpy, VAImageID img);
    VAStatus (*vaMapBuffer)(VADisplay dpy, VABufferID buf, void **pbuf);
    VAStatus (*vaUnmapBuffer)(VADisplay dpy, VABufferID buf);
} va_funcs_t;

static int va_load(va_funcs_t *f)
{
    memset(f, 0, sizeof(*f));
    f->libva = dlopen("/usr/lib/libva.2.dylib", RTLD_LAZY | RTLD_LOCAL);
    if (!f->libva)
        f->libva = dlopen("libva.2.dylib", RTLD_LAZY | RTLD_LOCAL);
    f->libva_drm = dlopen("/usr/lib/libva-drm.2.dylib", RTLD_LAZY | RTLD_LOCAL);
    if (!f->libva_drm)
        f->libva_drm = dlopen("libva-drm.2.dylib", RTLD_LAZY | RTLD_LOCAL);
    if (!f->libva || !f->libva_drm) {
        if (f->libva_drm) dlclose(f->libva_drm);
        if (f->libva) dlclose(f->libva);
        return -1;
    }
#define LOAD(lib, sym) do { f->sym = dlsym(f->lib, #sym); if (!f->sym) goto fail; } while (0)
    LOAD(libva_drm, vaGetDisplayDRM);
    LOAD(libva, vaInitialize);
    LOAD(libva, vaTerminate);
    LOAD(libva, vaMaxNumProfiles);
    LOAD(libva, vaMaxNumEntrypoints);
    LOAD(libva, vaQueryConfigProfiles);
    LOAD(libva, vaQueryConfigEntrypoints);
    LOAD(libva, vaCreateConfig);
    LOAD(libva, vaDestroyConfig);
    LOAD(libva, vaCreateSurfaces);
    LOAD(libva, vaDestroySurfaces);
    LOAD(libva, vaCreateContext);
    LOAD(libva, vaDestroyContext);
    LOAD(libva, vaCreateBuffer);
    LOAD(libva, vaDestroyBuffer);
    LOAD(libva, vaBeginPicture);
    LOAD(libva, vaRenderPicture);
    LOAD(libva, vaEndPicture);
    LOAD(libva, vaSyncSurface);
    LOAD(libva, vaDeriveImage);
    LOAD(libva, vaQueryImageFormats);
    LOAD(libva, vaMaxNumImageFormats);
    LOAD(libva, vaCreateImage);
    LOAD(libva, vaGetImage);
    LOAD(libva, vaDestroyImage);
    LOAD(libva, vaMapBuffer);
    LOAD(libva, vaUnmapBuffer);
#undef LOAD
    return 0;
fail:
    dlclose(f->libva_drm);
    dlclose(f->libva);
    memset(f, 0, sizeof(*f));
    return -1;
}

static void va_unload(va_funcs_t *f)
{
    if (f->libva_drm) dlclose(f->libva_drm);
    if (f->libva) dlclose(f->libva);
    memset(f, 0, sizeof(*f));
}

static int open_drm_node(void)
{
    const char *env = getenv("PD_DRM_RENDER_NODE");
    if (env && env[0] != '\0') {
        int fd = open(env, O_RDWR | O_CLOEXEC);
        if (fd >= 0) return fd;
    }
    static const char *const nodes[] = {
        "/dev/dri/renderD128", "/dev/dri/renderD129",
        "/dev/dri/card0", "/dev/dri/card1"
    };
    for (size_t i = 0; i < sizeof(nodes) / sizeof(nodes[0]); i++) {
        int fd = open(nodes[i], O_RDWR | O_CLOEXEC);
        if (fd >= 0) return fd;
    }
    return -1;
}

static uint32_t va_profile_to_codec_bit(VAProfile p)
{
    switch (p) {
    case VAProfileH264ConstrainedBaseline:
    case VAProfileH264Main:
    case VAProfileH264High:
        return PDVD_CODEC_H264;
    case VAProfileHEVCMain:
    case VAProfileHEVCMain10:
        return PDVD_CODEC_HEVC;
    case VAProfileVP9Profile0:
    case VAProfileVP9Profile2:
        return PDVD_CODEC_VP9;
    case VAProfileAV1Profile0:
        return PDVD_CODEC_AV1;
    case VAProfileMPEG2Simple:
    case VAProfileMPEG2Main:
        return PDVD_CODEC_MPEG2;
    default:
        return 0;
    }
}

uint32_t vt_va_supported_codecs(void)
{
    va_funcs_t va;
    if (va_load(&va) < 0)
        return 0;
    int fd = open_drm_node();
    if (fd < 0) {
        va_unload(&va);
        return 0;
    }
    VADisplay dpy = va.vaGetDisplayDRM(fd);
    int major = 0, minor = 0;
    uint32_t mask = 0;
    if (dpy && va.vaInitialize(dpy, &major, &minor) == VA_STATUS_SUCCESS) {
        int max_p = va.vaMaxNumProfiles(dpy);
        int max_e = va.vaMaxNumEntrypoints(dpy);
        VAProfile *profiles = max_p > 0 ? malloc((size_t)max_p * sizeof(VAProfile)) : NULL;
        VAEntrypoint *eps = max_e > 0 ? malloc((size_t)max_e * sizeof(VAEntrypoint)) : NULL;
        int nprof = 0;
        if (profiles && eps && va.vaQueryConfigProfiles(dpy, profiles, &nprof) == VA_STATUS_SUCCESS) {
            for (int i = 0; i < nprof; i++) {
                uint32_t bit = va_profile_to_codec_bit(profiles[i]);
                if (!bit || (mask & bit))
                    continue;
                int neps = 0;
                if (va.vaQueryConfigEntrypoints(dpy, profiles[i], eps, &neps) == VA_STATUS_SUCCESS) {
                    for (int j = 0; j < neps; j++) {
                        if (eps[j] == VAEntrypointVLD) {
                            mask |= bit;
                            break;
                        }
                    }
                }
            }
        }
        free(profiles);
        free(eps);
        va.vaTerminate(dpy);
    }
    close(fd);
    va_unload(&va);
    return mask;
}

#define VA_DPB_SURFACES 16

struct vt_va_session {
    va_funcs_t va;
    int drm_fd;
    VADisplay dpy;
    VAConfigID cfg;
    VAContextID ctx;
    VASurfaceID surfaces[VA_DPB_SURFACES];
    int num_surfaces;
    int surf_idx;
    uint32_t coded_w;
    uint32_t coded_h;
    vt_h264_sps_t sps;
    vt_h264_pps_t pps;
    VAPictureH264 ref_frames[16];
    int num_refs;
};

static void va_parse_annexb_ps(vt_va_session_t *s, const uint8_t *data, size_t len)
{
    size_t i = 0;
    while (i + 3 < len) {
        size_t sc = 0;
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1)
            sc = 3;
        else if (i + 4 < len && data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 0 && data[i + 3] == 1)
            sc = 4;
        if (!sc) {
            i++;
            continue;
        }
        size_t start = i + sc;
        size_t j = start;
        while (j + 2 < len) {
            if (data[j] == 0 && data[j + 1] == 0 && (data[j + 2] == 1 || (j + 3 < len && data[j + 2] == 0 && data[j + 3] == 1)))
                break;
            j++;
        }
        if (j + 2 >= len) j = len;
        if (j > start) {
            uint8_t ntype = data[start] & 0x1fu;
            if (ntype == 7)
                vt_h264_parse_sps(data + start, j - start, &s->sps);
            else if (ntype == 8)
                vt_h264_parse_pps(data + start, j - start, &s->pps);
        }
        i = j;
    }
}

static int va_ensure_context(vt_va_session_t *s, uint32_t w, uint32_t h)
{
    uint32_t cw = (w + 15u) & ~15u;
    uint32_t ch = (h + 15u) & ~15u;
    if (cw == 0 || ch == 0)
        return -1;
    if (s->ctx != VA_INVALID_ID && s->coded_w == cw && s->coded_h == ch)
        return 0;

    if (s->ctx != VA_INVALID_ID) {
        s->va.vaDestroyContext(s->dpy, s->ctx);
        s->ctx = VA_INVALID_ID;
    }
    if (s->num_surfaces > 0) {
        s->va.vaDestroySurfaces(s->dpy, s->surfaces, s->num_surfaces);
        s->num_surfaces = 0;
    }
    if (s->cfg != VA_INVALID_ID) {
        s->va.vaDestroyConfig(s->dpy, s->cfg);
        s->cfg = VA_INVALID_ID;
    }

    VAProfile prof = VAProfileH264High;
    if (s->sps.valid) {
        if (s->sps.profile_idc == 66) prof = VAProfileH264ConstrainedBaseline;
        else if (s->sps.profile_idc == 77) prof = VAProfileH264Main;
    }

    VAConfigAttrib attr = { VAConfigAttribRTFormat, VA_RT_FORMAT_YUV420 };
    if (s->va.vaCreateConfig(s->dpy, prof, VAEntrypointVLD, &attr, 1, &s->cfg) != VA_STATUS_SUCCESS) {
        if (s->va.vaCreateConfig(s->dpy, VAProfileH264High, VAEntrypointVLD, &attr, 1, &s->cfg) != VA_STATUS_SUCCESS)
            return -1;
    }
    if (s->va.vaCreateSurfaces(s->dpy, VA_RT_FORMAT_YUV420, cw, ch, s->surfaces, VA_DPB_SURFACES, NULL, 0) != VA_STATUS_SUCCESS)
        return -1;
    s->num_surfaces = VA_DPB_SURFACES;
    if (s->va.vaCreateContext(s->dpy, s->cfg, (int)cw, (int)ch, VA_PROGRESSIVE, s->surfaces, s->num_surfaces, &s->ctx) != VA_STATUS_SUCCESS)
        return -1;
    s->coded_w = cw;
    s->coded_h = ch;
    return 0;
}

vt_va_session_t *vt_va_create(uint32_t fourcc, uint32_t width, uint32_t height,
                              const uint8_t *extradata_annexb, size_t extradata_len)
{
    if (fourcc != 0x61766331u) /* H.264 'avc1' */
        return NULL;

    vt_va_session_t *s = calloc(1, sizeof(*s));
    if (!s)
        return NULL;
    s->drm_fd = -1;
    s->cfg = VA_INVALID_ID;
    s->ctx = VA_INVALID_ID;
    for (int i = 0; i < 16; i++) {
        s->ref_frames[i].picture_id = VA_INVALID_SURFACE;
        s->ref_frames[i].flags = VA_PICTURE_H264_INVALID;
    }

    if (va_load(&s->va) < 0)
        goto fail;
    s->drm_fd = open_drm_node();
    if (s->drm_fd < 0)
        goto fail;
    s->dpy = s->va.vaGetDisplayDRM(s->drm_fd);
    int major = 0, minor = 0;
    if (!s->dpy || s->va.vaInitialize(s->dpy, &major, &minor) != VA_STATUS_SUCCESS)
        goto fail;

    if (extradata_annexb && extradata_len > 0)
        va_parse_annexb_ps(s, extradata_annexb, extradata_len);

    uint32_t w = s->sps.valid ? s->sps.width : width;
    uint32_t h = s->sps.valid ? s->sps.height : height;
    if (w > 0 && h > 0 && va_ensure_context(s, w, h) < 0)
        goto fail;

    return s;
fail:
    vt_va_destroy(s);
    return NULL;
}

int vt_va_decode(vt_va_session_t *s, const uint8_t *annexb, size_t len,
                 int64_t pts, vt_hwdec_frame_cb_t cb, void *cb_ctx)
{
    if (!s || !annexb || len == 0)
        return -1;

    va_parse_annexb_ps(s, annexb, len);
    if (!s->sps.valid || !s->pps.valid)
        return -1;
    if (va_ensure_context(s, s->sps.width, s->sps.height) < 0)
        return -1;

    // Locate first slice NAL unit (type 1 or 5)
    const uint8_t *slice_nal = NULL;
    size_t slice_len = 0;
    size_t i = 0;
    while (i + 3 < len) {
        size_t sc = 0;
        if (annexb[i] == 0 && annexb[i + 1] == 0 && annexb[i + 2] == 1)
            sc = 3;
        else if (i + 4 < len && annexb[i] == 0 && annexb[i + 1] == 0 && annexb[i + 2] == 0 && annexb[i + 3] == 1)
            sc = 4;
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

    if (sh.nal_unit_type == 5) {
        for (int r = 0; r < 16; r++) {
            s->ref_frames[r].picture_id = VA_INVALID_SURFACE;
            s->ref_frames[r].flags = VA_PICTURE_H264_INVALID;
        }
        s->num_refs = 0;
    }

    VASurfaceID surf = s->surfaces[s->surf_idx];
    s->surf_idx = (s->surf_idx + 1) % s->num_surfaces;

    VAPictureParameterBufferH264 pic;
    memset(&pic, 0, sizeof(pic));
    pic.CurrPic.picture_id = surf;
    pic.CurrPic.frame_idx = sh.frame_num;
    pic.CurrPic.TopFieldOrderCnt = sh.pic_order_cnt_lsb;
    pic.CurrPic.BottomFieldOrderCnt = sh.pic_order_cnt_lsb;
    memcpy(pic.ReferenceFrames, s->ref_frames, sizeof(pic.ReferenceFrames));
    pic.picture_width_in_mbs_minus1 = s->sps.pic_width_in_mbs_minus1;
    pic.picture_height_in_mbs_minus1 = (uint16_t)(((s->sps.pic_height_in_map_units_minus1 + 1u) * (2u - s->sps.frame_mbs_only_flag)) - 1u);
    pic.bit_depth_luma_minus8 = s->sps.bit_depth_luma_minus8;
    pic.bit_depth_chroma_minus8 = s->sps.bit_depth_chroma_minus8;
    pic.num_ref_frames = s->sps.max_num_ref_frames;
    pic.seq_fields.bits.chroma_format_idc = s->sps.chroma_format_idc;
    pic.seq_fields.bits.residual_colour_transform_flag = s->sps.separate_colour_plane_flag;
    pic.seq_fields.bits.gaps_in_frame_num_value_allowed_flag = s->sps.gaps_in_frame_num_value_allowed_flag;
    pic.seq_fields.bits.frame_mbs_only_flag = s->sps.frame_mbs_only_flag;
    pic.seq_fields.bits.mb_adaptive_frame_field_flag = s->sps.mb_adaptive_frame_field_flag;
    pic.seq_fields.bits.direct_8x8_inference_flag = s->sps.direct_8x8_inference_flag;
    pic.seq_fields.bits.log2_max_frame_num_minus4 = s->sps.log2_max_frame_num_minus4;
    pic.seq_fields.bits.pic_order_cnt_type = s->sps.pic_order_cnt_type;
    pic.seq_fields.bits.log2_max_pic_order_cnt_lsb_minus4 = s->sps.log2_max_pic_order_cnt_lsb_minus4;
    pic.seq_fields.bits.delta_pic_order_always_zero_flag = s->sps.delta_pic_order_always_zero_flag;
    pic.pic_init_qp_minus26 = s->pps.pic_init_qp_minus26;
    pic.pic_init_qs_minus26 = s->pps.pic_init_qs_minus26;
    pic.chroma_qp_index_offset = s->pps.chroma_qp_index_offset;
    pic.second_chroma_qp_index_offset = s->pps.second_chroma_qp_index_offset;
    pic.pic_fields.bits.entropy_coding_mode_flag = s->pps.entropy_coding_mode_flag;
    pic.pic_fields.bits.weighted_pred_flag = s->pps.weighted_pred_flag;
    pic.pic_fields.bits.weighted_bipred_idc = s->pps.weighted_bipred_idc;
    pic.pic_fields.bits.transform_8x8_mode_flag = s->pps.transform_8x8_mode_flag;
    pic.pic_fields.bits.field_pic_flag = sh.field_pic_flag;
    pic.pic_fields.bits.constrained_intra_pred_flag = s->pps.constrained_intra_pred_flag;
    pic.pic_fields.bits.pic_order_present_flag = s->pps.bottom_field_pic_order_in_frame_present_flag;
    pic.pic_fields.bits.deblocking_filter_control_present_flag = s->pps.deblocking_filter_control_present_flag;
    pic.pic_fields.bits.redundant_pic_cnt_present_flag = s->pps.redundant_pic_cnt_present_flag;
    pic.pic_fields.bits.reference_pic_flag = (sh.nal_ref_idc != 0);
    pic.frame_num = sh.frame_num;

    VAIQMatrixBufferH264 iq;
    memset(&iq, 16, sizeof(iq));

    VASliceParameterBufferH264 sp;
    memset(&sp, 0, sizeof(sp));
    sp.slice_data_size = (unsigned int)slice_len;
    sp.slice_data_offset = 0;
    sp.slice_data_flag = VA_SLICE_DATA_FLAG_ALL;
    sp.slice_data_bit_offset = (unsigned short)sh.slice_data_bit_offset;
    sp.first_mb_in_slice = (unsigned short)sh.first_mb_in_slice;
    sp.slice_type = sh.slice_type;
    sp.direct_spatial_mv_pred_flag = sh.direct_spatial_mv_pred_flag;
    sp.num_ref_idx_l0_active_minus1 = sh.num_ref_idx_l0_active_minus1;
    sp.num_ref_idx_l1_active_minus1 = sh.num_ref_idx_l1_active_minus1;
    sp.cabac_init_idc = sh.cabac_init_idc;
    sp.slice_qp_delta = sh.slice_qp_delta;
    sp.disable_deblocking_filter_idc = sh.disable_deblocking_filter_idc;
    sp.slice_alpha_c0_offset_div2 = sh.slice_alpha_c0_offset_div2;
    sp.slice_beta_offset_div2 = sh.slice_beta_offset_div2;
    for (int r = 0; r < 32; r++) {
        sp.RefPicList0[r].picture_id = VA_INVALID_SURFACE;
        sp.RefPicList0[r].flags = VA_PICTURE_H264_INVALID;
        sp.RefPicList1[r].picture_id = VA_INVALID_SURFACE;
        sp.RefPicList1[r].flags = VA_PICTURE_H264_INVALID;
    }
    for (int r = 0; r < s->num_refs && r < 16; r++)
        sp.RefPicList0[r] = s->ref_frames[r];

    VABufferID bufs[4] = { VA_INVALID_ID, VA_INVALID_ID, VA_INVALID_ID, VA_INVALID_ID };
    int err = -1;
    if (s->va.vaCreateBuffer(s->dpy, s->ctx, VAPictureParameterBufferType, sizeof(pic), 1, &pic, &bufs[0]) != VA_STATUS_SUCCESS ||
        s->va.vaCreateBuffer(s->dpy, s->ctx, VAIQMatrixBufferType, sizeof(iq), 1, &iq, &bufs[1]) != VA_STATUS_SUCCESS ||
        s->va.vaCreateBuffer(s->dpy, s->ctx, VASliceParameterBufferType, sizeof(sp), 1, &sp, &bufs[2]) != VA_STATUS_SUCCESS ||
        s->va.vaCreateBuffer(s->dpy, s->ctx, VASliceDataBufferType, (unsigned int)slice_len, 1, (void *)slice_nal, &bufs[3]) != VA_STATUS_SUCCESS)
        goto cleanup_bufs;

    if (s->va.vaBeginPicture(s->dpy, s->ctx, surf) != VA_STATUS_SUCCESS ||
        s->va.vaRenderPicture(s->dpy, s->ctx, bufs, 4) != VA_STATUS_SUCCESS ||
        s->va.vaEndPicture(s->dpy, s->ctx) != VA_STATUS_SUCCESS ||
        s->va.vaSyncSurface(s->dpy, surf) != VA_STATUS_SUCCESS)
        goto cleanup_bufs;

    if (sh.nal_ref_idc != 0) {
        if (s->num_refs < 16) s->num_refs++;
        for (int r = s->num_refs - 1; r > 0; r--)
            s->ref_frames[r] = s->ref_frames[r - 1];
        s->ref_frames[0] = pic.CurrPic;
        s->ref_frames[0].flags = VA_PICTURE_H264_SHORT_TERM_REFERENCE;
    }

    VAImage img;
    memset(&img, 0, sizeof(img));
    img.image_id = VA_INVALID_ID;
    int got_img = (s->va.vaDeriveImage(s->dpy, surf, &img) == VA_STATUS_SUCCESS && img.format.fourcc == VA_FOURCC_NV12);
    if (!got_img) {
        if (img.image_id != VA_INVALID_ID)
            s->va.vaDestroyImage(s->dpy, img.image_id);
        int max_f = s->va.vaMaxNumImageFormats(s->dpy);
        VAImageFormat *fmts = max_f > 0 ? malloc((size_t)max_f * sizeof(VAImageFormat)) : NULL;
        int nfmt = 0;
        if (fmts && s->va.vaQueryImageFormats(s->dpy, fmts, &nfmt) == VA_STATUS_SUCCESS) {
            for (int f = 0; f < nfmt; f++) {
                if (fmts[f].fourcc == VA_FOURCC_NV12) {
                    if (s->va.vaCreateImage(s->dpy, &fmts[f], (int)s->sps.width, (int)s->sps.height, &img) == VA_STATUS_SUCCESS &&
                        s->va.vaGetImage(s->dpy, surf, 0, 0, s->sps.width, s->sps.height, img.image_id) == VA_STATUS_SUCCESS) {
                        got_img = 1;
                    }
                    break;
                }
            }
        }
        free(fmts);
    }

    if (got_img) {
        void *mapped = NULL;
        if (s->va.vaMapBuffer(s->dpy, img.buf, &mapped) == VA_STATUS_SUCCESS && mapped) {
            const uint8_t *base = (const uint8_t *)mapped;
            if (cb)
                cb(cb_ctx, pts, s->sps.width, s->sps.height,
                   base + img.offsets[0], img.pitches[0],
                   base + img.offsets[1], img.pitches[1]);
            s->va.vaUnmapBuffer(s->dpy, img.buf);
            err = 0;
        }
        s->va.vaDestroyImage(s->dpy, img.image_id);
    }

cleanup_bufs:
    for (int b = 0; b < 4; b++) {
        if (bufs[b] != VA_INVALID_ID)
            s->va.vaDestroyBuffer(s->dpy, bufs[b]);
    }
    return err;
}

void vt_va_destroy(vt_va_session_t *s)
{
    if (!s)
        return;
    if (s->dpy) {
        if (s->ctx != VA_INVALID_ID)
            s->va.vaDestroyContext(s->dpy, s->ctx);
        if (s->num_surfaces > 0)
            s->va.vaDestroySurfaces(s->dpy, s->surfaces, s->num_surfaces);
        if (s->cfg != VA_INVALID_ID)
            s->va.vaDestroyConfig(s->dpy, s->cfg);
        s->va.vaTerminate(s->dpy);
    }
    if (s->drm_fd >= 0)
        close(s->drm_fd);
    va_unload(&s->va);
    free(s);
}
