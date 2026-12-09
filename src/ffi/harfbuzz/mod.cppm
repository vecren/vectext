module;
#include <hb.h>
#include <hb-ot.h>

module vectext:ffi.harfbuzz;
import vectext.ffi.owner;

namespace vectext::ffi::harfbuzz {
using ::HB_BUFFER_CLUSTER_LEVEL_MONOTONE_GRAPHEMES;
using ::HB_DIRECTION_LTR;
using ::HB_GLYPH_FLAG_UNSAFE_TO_BREAK;
using ::HB_MEMORY_MODE_DUPLICATE;
using ::HB_SCRIPT_LATIN;
using ::hb_blob_create;
using ::hb_blob_destroy;
using ::hb_blob_t;
using ::hb_bool_t;
using ::hb_buffer_add_utf8;
using ::hb_buffer_allocation_successful;
using ::hb_buffer_create;
using ::hb_buffer_destroy;
using ::hb_buffer_get_glyph_infos;
using ::hb_buffer_get_glyph_positions;
using ::hb_buffer_set_cluster_level;
using ::hb_buffer_set_direction;
using ::hb_buffer_set_language;
using ::hb_buffer_set_script;
using ::hb_buffer_t;
using ::hb_codepoint_t;
using ::hb_face_create_for_tables;
using ::hb_face_destroy;
using ::hb_face_get_glyph_count;
using ::hb_face_get_upem;
using ::hb_face_t;
using ::hb_feature_t;
using ::hb_font_create;
using ::hb_font_create_sub_font;
using ::hb_font_destroy;
using ::hb_font_funcs_create;
using ::hb_font_funcs_destroy;
using ::hb_font_funcs_make_immutable;
using ::hb_font_funcs_set_glyph_h_advance_func;
using ::hb_font_funcs_t;
using ::hb_font_set_funcs;
using ::hb_font_set_scale;
using ::hb_font_set_variations;
using ::hb_font_t;
using ::hb_glyph_info_get_glyph_flags;
using ::hb_font_get_glyph_extents;
using ::hb_glyph_extents_t;
using ::hb_language_from_string;
using ::hb_ot_font_set_funcs;
using ::hb_position_t;
using ::hb_shape_full;
using ::hb_tag_t;
using ::hb_variation_t;

using Face = Owner<hb_face_t, hb_face_destroy>;
using Font = Owner<hb_font_t, hb_font_destroy>;
using FontFunctions = Owner<hb_font_funcs_t, hb_font_funcs_destroy>;
using Buffer = Owner<hb_buffer_t, hb_buffer_destroy>;
inline constexpr int design_scale = 1024;
} // namespace vectext::ffi::harfbuzz
