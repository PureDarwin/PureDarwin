// vt_h264_parse.h - clean-room H.264 SPS, PPS and slice header bitstream parser for VA-API and Vulkan Video
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef VT_H264_PARSE_H
#define VT_H264_PARSE_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

typedef struct {
    const uint8_t *buf;
    size_t size;
    size_t bitpos;
} vt_br_t;

static inline uint32_t vt_br_bits(vt_br_t *br, int n)
{
    uint32_t v = 0;
    for (int i = 0; i < n; i++) {
        size_t byte = br->bitpos >> 3;
        if (byte >= br->size)
            return v << (n - i);
        int bit = 7 - (int)(br->bitpos & 7);
        v = (v << 1) | ((br->buf[byte] >> bit) & 1u);
        br->bitpos++;
    }
    return v;
}

static inline uint32_t vt_br_u1(vt_br_t *br)
{
    return vt_br_bits(br, 1);
}

static inline uint32_t vt_br_ue(vt_br_t *br)
{
    int zeros = 0;
    while (br->bitpos < br->size * 8 && vt_br_u1(br) == 0 && zeros < 31)
        zeros++;
    if (zeros == 0)
        return 0;
    return ((1u << zeros) - 1u) + vt_br_bits(br, zeros);
}

static inline int32_t vt_br_se(vt_br_t *br)
{
    uint32_t v = vt_br_ue(br);
    return (v & 1u) ? (int32_t)((v + 1u) >> 1) : -(int32_t)(v >> 1);
}

// Convert NAL unit payload (after 1-byte NAL header) into RBSP by removing 0x00 0x00 0x03 emulation bytes
static inline size_t vt_h264_nal_to_rbsp(const uint8_t *nal, size_t nal_len, uint8_t *rbsp, size_t max_rbsp)
{
    size_t out = 0;
    int zeros = 0;
    for (size_t i = 0; i < nal_len && out < max_rbsp; i++) {
        uint8_t b = nal[i];
        if (zeros == 2 && b == 0x03) {
            zeros = 0;
            continue;
        }
        rbsp[out++] = b;
        zeros = (b == 0) ? (zeros + 1) : 0;
    }
    return out;
}

static inline void vt_h264_skip_scaling_list(vt_br_t *br, int size)
{
    int last = 8, next = 8;
    for (int i = 0; i < size; i++) {
        if (next != 0) {
            int32_t delta = vt_br_se(br);
            next = (last + delta + 256) & 255;
        }
        last = (next == 0) ? last : next;
    }
}

typedef struct {
    int valid;
    uint8_t profile_idc;
    uint8_t constraint_set_flags;
    uint8_t level_idc;
    uint8_t sps_id;
    uint8_t chroma_format_idc;
    uint8_t separate_colour_plane_flag;
    uint8_t bit_depth_luma_minus8;
    uint8_t bit_depth_chroma_minus8;
    uint8_t qpprime_y_zero_transform_bypass_flag;
    uint8_t log2_max_frame_num_minus4;
    uint8_t pic_order_cnt_type;
    uint8_t log2_max_pic_order_cnt_lsb_minus4;
    uint8_t delta_pic_order_always_zero_flag;
    int32_t offset_for_non_ref_pic;
    int32_t offset_for_top_to_bottom_field;
    uint8_t num_ref_frames_in_pic_order_cnt_cycle;
    int32_t offset_for_ref_frame[256];
    uint8_t max_num_ref_frames;
    uint8_t gaps_in_frame_num_value_allowed_flag;
    uint16_t pic_width_in_mbs_minus1;
    uint16_t pic_height_in_map_units_minus1;
    uint8_t frame_mbs_only_flag;
    uint8_t mb_adaptive_frame_field_flag;
    uint8_t direct_8x8_inference_flag;
    uint8_t frame_cropping_flag;
    uint32_t crop_left, crop_right, crop_top, crop_bottom;
    uint32_t width;
    uint32_t height;
} vt_h264_sps_t;

typedef struct {
    int valid;
    uint8_t pps_id;
    uint8_t sps_id;
    uint8_t entropy_coding_mode_flag;
    uint8_t bottom_field_pic_order_in_frame_present_flag;
    uint8_t num_slice_groups_minus1;
    uint8_t num_ref_idx_l0_default_active_minus1;
    uint8_t num_ref_idx_l1_default_active_minus1;
    uint8_t weighted_pred_flag;
    uint8_t weighted_bipred_idc;
    int8_t  pic_init_qp_minus26;
    int8_t  pic_init_qs_minus26;
    int8_t  chroma_qp_index_offset;
    uint8_t deblocking_filter_control_present_flag;
    uint8_t constrained_intra_pred_flag;
    uint8_t redundant_pic_cnt_present_flag;
    uint8_t transform_8x8_mode_flag;
    int8_t  second_chroma_qp_index_offset;
} vt_h264_pps_t;

typedef struct {
    int valid;
    uint8_t nal_ref_idc;
    uint8_t nal_unit_type;
    uint32_t first_mb_in_slice;
    uint8_t slice_type;
    uint8_t pps_id;
    uint16_t frame_num;
    uint8_t field_pic_flag;
    uint8_t bottom_field_flag;
    uint16_t idr_pic_id;
    uint16_t pic_order_cnt_lsb;
    int32_t delta_pic_order_cnt_bottom;
    int32_t delta_pic_order_cnt[2];
    uint8_t direct_spatial_mv_pred_flag;
    uint8_t num_ref_idx_l0_active_minus1;
    uint8_t num_ref_idx_l1_active_minus1;
    uint8_t cabac_init_idc;
    int8_t  slice_qp_delta;
    uint8_t disable_deblocking_filter_idc;
    int8_t  slice_alpha_c0_offset_div2;
    int8_t  slice_beta_offset_div2;
    uint32_t slice_data_bit_offset;
} vt_h264_slice_hdr_t;

static inline int vt_h264_parse_sps(const uint8_t *nal, size_t len, vt_h264_sps_t *sps)
{
    memset(sps, 0, sizeof(*sps));
    if (len < 4 || (nal[0] & 0x1fu) != 7)
        return -1;
    uint8_t rbsp[512];
    size_t rlen = vt_h264_nal_to_rbsp(nal + 1, len - 1, rbsp, sizeof(rbsp));
    vt_br_t br = { rbsp, rlen, 0 };

    sps->profile_idc = (uint8_t)vt_br_bits(&br, 8);
    sps->constraint_set_flags = (uint8_t)vt_br_bits(&br, 8);
    sps->level_idc = (uint8_t)vt_br_bits(&br, 8);
    sps->sps_id = (uint8_t)vt_br_ue(&br);
    sps->chroma_format_idc = 1;

    if (sps->profile_idc == 100 || sps->profile_idc == 110 || sps->profile_idc == 122 ||
        sps->profile_idc == 244 || sps->profile_idc == 44 || sps->profile_idc == 83 ||
        sps->profile_idc == 86 || sps->profile_idc == 118 || sps->profile_idc == 128 ||
        sps->profile_idc == 138) {
        sps->chroma_format_idc = (uint8_t)vt_br_ue(&br);
        if (sps->chroma_format_idc == 3)
            sps->separate_colour_plane_flag = (uint8_t)vt_br_u1(&br);
        sps->bit_depth_luma_minus8 = (uint8_t)vt_br_ue(&br);
        sps->bit_depth_chroma_minus8 = (uint8_t)vt_br_ue(&br);
        sps->qpprime_y_zero_transform_bypass_flag = (uint8_t)vt_br_u1(&br);
        if (vt_br_u1(&br)) {
            int n = (sps->chroma_format_idc != 3) ? 8 : 12;
            for (int i = 0; i < n; i++) {
                if (vt_br_u1(&br))
                    vt_h264_skip_scaling_list(&br, i < 6 ? 16 : 64);
            }
        }
    }

    sps->log2_max_frame_num_minus4 = (uint8_t)vt_br_ue(&br);
    sps->pic_order_cnt_type = (uint8_t)vt_br_ue(&br);
    if (sps->pic_order_cnt_type == 0) {
        sps->log2_max_pic_order_cnt_lsb_minus4 = (uint8_t)vt_br_ue(&br);
    } else if (sps->pic_order_cnt_type == 1) {
        sps->delta_pic_order_always_zero_flag = (uint8_t)vt_br_u1(&br);
        sps->offset_for_non_ref_pic = vt_br_se(&br);
        sps->offset_for_top_to_bottom_field = vt_br_se(&br);
        uint32_t cnt = vt_br_ue(&br);
        if (cnt > 255) cnt = 255;
        sps->num_ref_frames_in_pic_order_cnt_cycle = (uint8_t)cnt;
        for (uint32_t i = 0; i < cnt; i++)
            sps->offset_for_ref_frame[i] = vt_br_se(&br);
    }

    sps->max_num_ref_frames = (uint8_t)vt_br_ue(&br);
    sps->gaps_in_frame_num_value_allowed_flag = (uint8_t)vt_br_u1(&br);
    sps->pic_width_in_mbs_minus1 = (uint16_t)vt_br_ue(&br);
    sps->pic_height_in_map_units_minus1 = (uint16_t)vt_br_ue(&br);
    sps->frame_mbs_only_flag = (uint8_t)vt_br_u1(&br);
    if (!sps->frame_mbs_only_flag)
        sps->mb_adaptive_frame_field_flag = (uint8_t)vt_br_u1(&br);
    sps->direct_8x8_inference_flag = (uint8_t)vt_br_u1(&br);
    sps->frame_cropping_flag = (uint8_t)vt_br_u1(&br);
    if (sps->frame_cropping_flag) {
        sps->crop_left = vt_br_ue(&br);
        sps->crop_right = vt_br_ue(&br);
        sps->crop_top = vt_br_ue(&br);
        sps->crop_bottom = vt_br_ue(&br);
    }

    uint32_t w = ((uint32_t)sps->pic_width_in_mbs_minus1 + 1u) * 16u;
    uint32_t h = ((uint32_t)sps->pic_height_in_map_units_minus1 + 1u) * 16u * (2u - sps->frame_mbs_only_flag);
    uint32_t sub_w = (sps->chroma_format_idc == 1 || sps->chroma_format_idc == 2) ? 2u : 1u;
    uint32_t sub_h = (sps->chroma_format_idc == 1) ? 2u : 1u;
    uint32_t crop_x = (sps->crop_left + sps->crop_right) * sub_w;
    uint32_t crop_y = (sps->crop_top + sps->crop_bottom) * sub_h * (2u - sps->frame_mbs_only_flag);
    sps->width = (crop_x < w) ? (w - crop_x) : w;
    sps->height = (crop_y < h) ? (h - crop_y) : h;
    sps->valid = (sps->width > 0 && sps->height > 0);
    return sps->valid ? 0 : -1;
}

static inline int vt_h264_parse_pps(const uint8_t *nal, size_t len, vt_h264_pps_t *pps)
{
    memset(pps, 0, sizeof(*pps));
    if (len < 2 || (nal[0] & 0x1fu) != 8)
        return -1;
    uint8_t rbsp[256];
    size_t rlen = vt_h264_nal_to_rbsp(nal + 1, len - 1, rbsp, sizeof(rbsp));
    vt_br_t br = { rbsp, rlen, 0 };

    pps->pps_id = (uint8_t)vt_br_ue(&br);
    pps->sps_id = (uint8_t)vt_br_ue(&br);
    pps->entropy_coding_mode_flag = (uint8_t)vt_br_u1(&br);
    pps->bottom_field_pic_order_in_frame_present_flag = (uint8_t)vt_br_u1(&br);
    pps->num_slice_groups_minus1 = (uint8_t)vt_br_ue(&br);
    pps->num_ref_idx_l0_default_active_minus1 = (uint8_t)vt_br_ue(&br);
    pps->num_ref_idx_l1_default_active_minus1 = (uint8_t)vt_br_ue(&br);
    pps->weighted_pred_flag = (uint8_t)vt_br_u1(&br);
    pps->weighted_bipred_idc = (uint8_t)vt_br_bits(&br, 2);
    pps->pic_init_qp_minus26 = (int8_t)vt_br_se(&br);
    pps->pic_init_qs_minus26 = (int8_t)vt_br_se(&br);
    pps->chroma_qp_index_offset = (int8_t)vt_br_se(&br);
    pps->deblocking_filter_control_present_flag = (uint8_t)vt_br_u1(&br);
    pps->constrained_intra_pred_flag = (uint8_t)vt_br_u1(&br);
    pps->redundant_pic_cnt_present_flag = (uint8_t)vt_br_u1(&br);
    pps->second_chroma_qp_index_offset = pps->chroma_qp_index_offset;

    // Check for High-profile trailing fields before rbsp_trailing_bits
    if (br.bitpos + 8 < rlen * 8) {
        pps->transform_8x8_mode_flag = (uint8_t)vt_br_u1(&br);
        if (vt_br_u1(&br)) {
            int n = 6 + 2 * pps->transform_8x8_mode_flag;
            for (int i = 0; i < n; i++) {
                if (vt_br_u1(&br))
                    vt_h264_skip_scaling_list(&br, i < 6 ? 16 : 64);
            }
        }
        pps->second_chroma_qp_index_offset = (int8_t)vt_br_se(&br);
    }
    pps->valid = 1;
    return 0;
}

static inline int vt_h264_parse_slice_hdr(const uint8_t *nal, size_t len,
                                          const vt_h264_sps_t *sps, const vt_h264_pps_t *pps,
                                          vt_h264_slice_hdr_t *sh)
{
    memset(sh, 0, sizeof(*sh));
    if (len < 2 || !sps->valid || !pps->valid)
        return -1;
    sh->nal_ref_idc = (nal[0] >> 5) & 3u;
    sh->nal_unit_type = nal[0] & 0x1fu;
    if (sh->nal_unit_type != 1 && sh->nal_unit_type != 5)
        return -1;

    uint8_t rbsp[256];
    size_t rlen = vt_h264_nal_to_rbsp(nal + 1, len - 1 > sizeof(rbsp) ? sizeof(rbsp) : len - 1, rbsp, sizeof(rbsp));
    vt_br_t br = { rbsp, rlen, 0 };

    sh->first_mb_in_slice = vt_br_ue(&br);
    sh->slice_type = (uint8_t)(vt_br_ue(&br) % 5u);
    sh->pps_id = (uint8_t)vt_br_ue(&br);
    if (sps->separate_colour_plane_flag)
        vt_br_bits(&br, 2);
    sh->frame_num = (uint16_t)vt_br_bits(&br, sps->log2_max_frame_num_minus4 + 4);
    if (!sps->frame_mbs_only_flag) {
        sh->field_pic_flag = (uint8_t)vt_br_u1(&br);
        if (sh->field_pic_flag)
            sh->bottom_field_flag = (uint8_t)vt_br_u1(&br);
    }
    if (sh->nal_unit_type == 5)
        sh->idr_pic_id = (uint16_t)vt_br_ue(&br);
    if (sps->pic_order_cnt_type == 0) {
        sh->pic_order_cnt_lsb = (uint16_t)vt_br_bits(&br, sps->log2_max_pic_order_cnt_lsb_minus4 + 4);
        if (pps->bottom_field_pic_order_in_frame_present_flag && !sh->field_pic_flag)
            sh->delta_pic_order_cnt_bottom = vt_br_se(&br);
    } else if (sps->pic_order_cnt_type == 1 && !sps->delta_pic_order_always_zero_flag) {
        sh->delta_pic_order_cnt[0] = vt_br_se(&br);
        if (pps->bottom_field_pic_order_in_frame_present_flag && !sh->field_pic_flag)
            sh->delta_pic_order_cnt[1] = vt_br_se(&br);
    }
    if (pps->redundant_pic_cnt_present_flag)
        vt_br_ue(&br);
    if (sh->slice_type == 1) /* B */
        sh->direct_spatial_mv_pred_flag = (uint8_t)vt_br_u1(&br);

    sh->num_ref_idx_l0_active_minus1 = pps->num_ref_idx_l0_default_active_minus1;
    sh->num_ref_idx_l1_active_minus1 = pps->num_ref_idx_l1_default_active_minus1;
    if (sh->slice_type == 0 || sh->slice_type == 3 || sh->slice_type == 1) {
        if (vt_br_u1(&br)) {
            sh->num_ref_idx_l0_active_minus1 = (uint8_t)vt_br_ue(&br);
            if (sh->slice_type == 1)
                sh->num_ref_idx_l1_active_minus1 = (uint8_t)vt_br_ue(&br);
        }
    }
    // ref_pic_list_modification
    if (sh->slice_type != 2 && sh->slice_type != 4) {
        if (vt_br_u1(&br)) {
            uint32_t op;
            do {
                op = vt_br_ue(&br);
                if (op == 0 || op == 1 || op == 2)
                    vt_br_ue(&br);
            } while (op != 3 && br.bitpos < rlen * 8);
        }
    }
    if (sh->slice_type == 1) {
        if (vt_br_u1(&br)) {
            uint32_t op;
            do {
                op = vt_br_ue(&br);
                if (op == 0 || op == 1 || op == 2)
                    vt_br_ue(&br);
            } while (op != 3 && br.bitpos < rlen * 8);
        }
    }
    // dec_ref_pic_marking
    if (sh->nal_ref_idc != 0) {
        if (sh->nal_unit_type == 5) {
            vt_br_u1(&br); /* no_output_of_prior_pics_flag */
            vt_br_u1(&br); /* long_term_reference_flag */
        } else if (vt_br_u1(&br)) {
            uint32_t mmco;
            do {
                mmco = vt_br_ue(&br);
                if (mmco == 1 || mmco == 3) vt_br_ue(&br);
                if (mmco == 2) vt_br_ue(&br);
                if (mmco == 3 || mmco == 6) vt_br_ue(&br);
                if (mmco == 4) vt_br_ue(&br);
            } while (mmco != 0 && br.bitpos < rlen * 8);
        }
    }
    if (pps->entropy_coding_mode_flag && sh->slice_type != 2 && sh->slice_type != 4)
        sh->cabac_init_idc = (uint8_t)vt_br_ue(&br);
    sh->slice_qp_delta = (int8_t)vt_br_se(&br);
    if (pps->deblocking_filter_control_present_flag) {
        sh->disable_deblocking_filter_idc = (uint8_t)vt_br_ue(&br);
        if (sh->disable_deblocking_filter_idc != 1) {
            sh->slice_alpha_c0_offset_div2 = (int8_t)vt_br_se(&br);
            sh->slice_beta_offset_div2 = (int8_t)vt_br_se(&br);
        }
    }
    // Bit offset in the original NAL unit (including 1-byte NAL header = 8 bits)
    sh->slice_data_bit_offset = 8u + (uint32_t)br.bitpos;
    sh->valid = 1;
    return 0;
}

#endif /* VT_H264_PARSE_H */
