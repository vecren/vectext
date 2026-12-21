module;
#include <limits.h>
#include <rstd/macro.hpp>

module vectext:layout.shaping_font;
#if !__is_target_environment(android)
import :ffi.harfbuzz;
#endif
import :font.state;
import :layout;
import :types;

using namespace rstd::prelude;

namespace vectext {
struct ShapedGlyph {
    Index glyph{}, cluster{};
    Scalar advance{};
    Point offset;
    bool unsafe_to_break{};
};

#if __is_target_environment(android)
struct AndroidShapeCharacter {
    Index code, byte, nominal_glyph;
    bool grapheme_end;
};

auto shape_latin(const Font &font, slice<AndroidShapeCharacter> characters,
                 const TextRequest &request, bool ligatures, slice<FontFeature> features)
    -> Result<TextBuffer<ShapedGlyph>, TextError>;
#else
namespace hb = ffi::harfbuzz;

auto nominal_shape_advance(hb::hb_font_t *, void *data, hb::hb_codepoint_t glyph, void *)
    -> hb::hb_position_t {
    auto &state = *static_cast<Font::NativeState *>(data);
    auto metrics = state.face.measure(glyph);
    if (metrics.is_err()) {
        if (!state.shaping_error)
            state.shaping_error = Some(metrics.unwrap_err());
        return 0;
    }
    auto advance = metrics->advance;
    if (advance > 0)
        advance += state.bold_advance;
    const auto scaled = __builtin_round(advance * hb::design_scale);
    if (!finite(scaled) || scaled < INT_MIN || scaled > INT_MAX) {
        if (!state.shaping_error)
            state.shaping_error = Some(TextError::Limit);
        return 0;
    }
    return static_cast<hb::hb_position_t>(scaled);
}

auto prepare_shaper(const Font &font, Font::NativeState &state) -> Result<hb::Font, TextError> {
    auto design = rstd_try(font.prepare_design(state));
    hb::Font shaper(hb::hb_font_create_sub_font(design));
    hb::FontFunctions functions(hb::hb_font_funcs_create());
    // The same nominal advances still drive narrow layout and synthetic bold.
    hb::hb_font_funcs_set_glyph_h_advance_func(functions.get(), nominal_shape_advance, nullptr,
                                               nullptr);
    hb::hb_font_funcs_make_immutable(functions.get());
    hb::hb_font_set_funcs(shaper.get(), functions.get(), &state, nullptr);
    if (state.shaping_error)
        return Err(*state.shaping_error);
    return Ok(rstd::move(shaper));
}

auto shape_latin(const Font &font, ref<str> text, const TextRequest &request, bool ligatures,
                 slice<FontFeature> features) -> Result<TextBuffer<ShapedGlyph>, TextError> {
    const auto language = request.language;
    TextBuffer<ShapedGlyph> result(font.allocator.clone());
    if (text->is_empty())
        return Ok(rstd::move(result));
    const auto length = text->len();
    if (length > usize(font.limits.text_bytes) || length > usize(INT_MAX) ||
        language->len() > usize(INT_MAX))
        return Err(TextError::Limit);
    auto state = font.native.lock().unwrap();
    state->shaping_error = None();
    state->bold_advance = font.bold_advance(request);
    if (!state->shaper)
        state->shaper = rstd_try(prepare_shaper(font, *state));

    hb::Buffer buffer(hb::hb_buffer_create());
    hb::hb_buffer_set_direction(buffer.get(), hb::HB_DIRECTION_LTR);
    hb::hb_buffer_set_script(buffer.get(), hb::HB_SCRIPT_LATIN);
    hb::hb_buffer_set_language(
        buffer.get(), hb::hb_language_from_string(
                          reinterpret_cast<const char *>(language->as_bytes().as_raw_ptr()),
                          static_cast<int>(language->len().to_primitive())));
    hb::hb_buffer_set_cluster_level(buffer.get(), hb::HB_BUFFER_CLUSTER_LEVEL_MONOTONE_GRAPHEMES);
    hb::hb_buffer_add_utf8(
        buffer.get(), reinterpret_cast<const char *>(text->as_bytes().as_raw_ptr()),
        static_cast<int>(length.to_primitive()), 0, static_cast<int>(length.to_primitive()));
    if (!hb::hb_buffer_allocation_successful(buffer.get()))
        return Err(TextError::Limit);

    rstd::vec::SmallVec<hb::hb_feature_t, 4> settings;
    if (!ligatures) {
        settings.push({font_axis_tag('l', 'i', 'g', 'a'), 0, 0, ~0u});
        settings.push({font_axis_tag('c', 'l', 'i', 'g'), 0, 0, ~0u});
    }
    for (const auto &feature : features)
        settings.push({feature.tag, feature.value, 0, ~0u});
    const char *const shapers[]{"ot", nullptr};
    if (!hb::hb_shape_full(state->shaper.get(), buffer.get(), settings.as_slice().as_raw_ptr(),
                           unsigned(settings.len().to_primitive()), shapers))
        return Err(state->shaping_error.unwrap_or(TextError::Font));
    if (!hb::hb_buffer_allocation_successful(buffer.get()))
        return Err(TextError::Limit);
    if (state->shaping_error)
        return Err(*state->shaping_error);

    unsigned count{};
    const auto *infos = hb::hb_buffer_get_glyph_infos(buffer.get(), &count);
    const auto *positions = hb::hb_buffer_get_glyph_positions(buffer.get(), nullptr);
    if (count > font.limits.glyphs)
        return Err(TextError::Limit);
    if (count && (!infos || !positions))
        return Err(TextError::Font);
    result.reserve(usize(count));
    const Scalar unit = font.size > 0 ? 1.0 / hb::design_scale : 0;
    for (unsigned i{}; i < count; ++i) {
        const auto cluster = infos[i].cluster;
        if (usize(cluster) >= length || !text->is_char_boundary(usize(cluster)) ||
            (i && cluster < infos[i - 1].cluster))
            return Err(TextError::Font);
        const auto &position = positions[i];
        auto flags = hb::hb_glyph_info_get_glyph_flags(&infos[i]);
        result.push({infos[i].codepoint,
                     cluster,
                     position.x_advance * unit,
                     {position.x_offset * unit, -Scalar(position.y_offset) * unit},
                     bool(flags & hb::HB_GLYPH_FLAG_UNSAFE_TO_BREAK)});
    }
    return Ok(rstd::move(result));
}
#endif
} // namespace vectext
