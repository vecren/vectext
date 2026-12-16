module vectext:font.raster;
import :font.state;
import :layout;
using namespace rstd::prelude;
namespace vectext {
struct Rasterizer final : FontRasterizer {
    Arc<Font> font;
    explicit Rasterizer(Arc<Font> font) : font(rstd::move(font)) {}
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
