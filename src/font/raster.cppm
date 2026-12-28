module vectext:font.raster;
import :font.state;
import :layout;
#if !__is_target_environment(android)
import :ffi.harfbuzz;
#endif
using namespace rstd::prelude;
namespace vectext {
struct Rasterizer final : FontRasterizer {
    Arc<Font> font;
    explicit Rasterizer(Arc<Font> font) : font(rstd::move(font)) {}
    auto vertical_math_variant(Index glyph, Scalar height) const -> Option<MathGlyph> override {
#if __is_target_environment(android)
        return None();
#else
        using namespace ffi::harfbuzz;
        if (!finite(height) || height <= 0)
            return None();
        Index chosen = glyph;
        {
            auto state = font->native.lock().unwrap();
            auto design = font->prepare_design(*state);
            if (!design || !hb_ot_math_has_data(hb_font_get_face(*design)))
                return None();
            hb_ot_math_glyph_variant_t variants[32];
            unsigned count = 32;
            hb_ot_math_get_glyph_variants(*design, glyph, HB_DIRECTION_TTB, 0, &count, variants);
            for (unsigned i = 0; i < count; ++i) {
                chosen = variants[i].glyph;
                if (variants[i].advance >= height * design_scale)
                    break;
            }
        }
        if (chosen == glyph)
            return None();
        auto measured = font->measure(chosen);
        if (!measured || measured->advance <= 0 || measured->ink.height <= 0)
            return None();
        return Some(MathGlyph{chosen, measured->advance, measured->ink});
#endif
    }
    auto math_metrics(bool display) const -> Option<MathMetrics> override {
#if __is_target_environment(android)
        return None();
#else
        using namespace ffi::harfbuzz;
        auto state = font->native.lock().unwrap();
        auto design = font->prepare_design(*state);
        if (!design || !hb_ot_math_has_data(hb_font_get_face(*design)))
            return None();
        auto value = [&](auto constant) {
            return Scalar(hb_ot_math_get_constant(*design, constant)) / design_scale;
        };
        auto percent = [&](auto constant) {
            return Scalar(hb_ot_math_get_constant(*design, constant)) / 100.;
        };
        return Some(MathMetrics{
            value(HB_OT_MATH_CONSTANT_AXIS_HEIGHT),
            value(HB_OT_MATH_CONSTANT_FRACTION_RULE_THICKNESS),
            value(display ? HB_OT_MATH_CONSTANT_FRACTION_NUM_DISPLAY_STYLE_GAP_MIN
                          : HB_OT_MATH_CONSTANT_FRACTION_NUMERATOR_GAP_MIN),
            value(display ? HB_OT_MATH_CONSTANT_FRACTION_DENOM_DISPLAY_STYLE_GAP_MIN
                          : HB_OT_MATH_CONSTANT_FRACTION_DENOMINATOR_GAP_MIN),
            value(display ? HB_OT_MATH_CONSTANT_FRACTION_NUMERATOR_DISPLAY_STYLE_SHIFT_UP
                          : HB_OT_MATH_CONSTANT_FRACTION_NUMERATOR_SHIFT_UP),
            value(display ? HB_OT_MATH_CONSTANT_FRACTION_DENOMINATOR_DISPLAY_STYLE_SHIFT_DOWN
                          : HB_OT_MATH_CONSTANT_FRACTION_DENOMINATOR_SHIFT_DOWN),
            percent(HB_OT_MATH_CONSTANT_SCRIPT_PERCENT_SCALE_DOWN),
            percent(HB_OT_MATH_CONSTANT_SCRIPT_SCRIPT_PERCENT_SCALE_DOWN),
            value(HB_OT_MATH_CONSTANT_SUPERSCRIPT_SHIFT_UP),
            value(HB_OT_MATH_CONSTANT_SUBSCRIPT_SHIFT_DOWN),
            value(HB_OT_MATH_CONSTANT_SUB_SUPERSCRIPT_GAP_MIN),
            value(display ? HB_OT_MATH_CONSTANT_RADICAL_DISPLAY_STYLE_VERTICAL_GAP
                          : HB_OT_MATH_CONSTANT_RADICAL_VERTICAL_GAP),
            value(HB_OT_MATH_CONSTANT_RADICAL_RULE_THICKNESS),
            value(HB_OT_MATH_CONSTANT_DISPLAY_OPERATOR_MIN_HEIGHT)});
#endif
    }
    auto family() const -> ref<str> override { return font->source->data.family.as_str(); }
    auto concurrent_rasterization() const -> bool override { return true; }
    auto supports_raster_options() const -> bool override { return Font::supports_raster_options; }
    auto native_raster_options(GlyphHinting preference, Scalar device_scale) const
        -> GlyphRasterOptions override {
        if (!supports_raster_options())
            return {};
        auto options = font->raster_defaults;
        if (preference != GlyphHinting::Default)
            options.hinting = preference;
        else if (device_scale != 1)
            options.hinting = GlyphHinting::None;
        if (options.hinting == GlyphHinting::None)
            options.autohint = false;
        return options;
    }
    auto rasterize(Index glyph, Scalar scale) const -> Result<GlyphBitmap, TextError> override {
        return font->rasterize(glyph, scale, {});
    }
    auto rasterize(Index glyph, Scalar scale, GlyphRasterOptions options) const
        -> Result<GlyphBitmap, TextError> override {
        if (options != GlyphRasterOptions{} && !supports_raster_options())
            return Err(TextError::Unsupported);
        return font->rasterize(glyph, scale, options);
    }
    auto glyph_color(Index glyph) const -> GlyphColor override { return font->glyph_color(glyph); }
    auto color_uses_foreground(Index glyph) const -> bool override {
        return font->color_uses_foreground(glyph);
    }
    auto rasterize_color(Index glyph, Scalar scale, GlyphRasterOptions options) const
        -> Result<Option<ColorGlyphBitmap>, TextError> override {
        return font->rasterize_color(glyph, scale, options);
    }
    auto rasterize_color(Index glyph, Scalar scale, GlyphRasterOptions options,
                         GlyphForeground foreground) const
        -> Result<Option<ColorGlyphBitmap>, TextError> override {
        return font->rasterize_color(glyph, scale, options, foreground);
    }
    auto outline(Index glyph) const -> Result<GlyphOutline, TextError> override {
        return font->outline(glyph);
    }
};
} // namespace vectext
