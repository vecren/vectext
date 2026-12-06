#include <rstd/test/gtest.hpp>

import vectext;
import vectext.tests;
import rstd.test;
using namespace rstd::prelude;
using namespace rstd::literals;
using namespace vectext;

#if !__is_target_os(macos) && !__is_target_os(windows) && !__is_target_environment(android)
TEST(VectextColorGlyph, ColorOnlyLayersKeepLayoutAndCoverage) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto bytes = tests::font_data("ColorLayers.ttf"_str);
    auto source = collection.register_font(bytes.as_slice()).unwrap();
    SystemTextService service(collection);
    auto layout = service.layout({.text = "A A"_str, .size = 24, .source = Some(source)}).unwrap();
    ASSERT_EQ(layout.missing_glyphs(), 0u);
    const auto &glyph = layout.glyphs()[usize(0)];
    const auto &space = layout.glyphs()[usize(1)];
    const auto &font = layout.fonts()[usize(glyph.font)];
    EXPECT_TRUE(glyph.drawable);
    EXPECT_TRUE(layout.ink_bounds().height > 0);
    EXPECT_EQ(font.glyph_color(glyph.glyph), GlyphColor::Color);
    EXPECT_EQ(font.glyph_color(space.glyph), GlyphColor::Monochrome);
    EXPECT_TRUE(font.rasterize_color(space.glyph, 1).unwrap().is_none());

    auto color = font.rasterize_color(glyph.glyph, 1).unwrap();
    ASSERT_TRUE(color.is_some());
    ASSERT_TRUE(color->width > 0 && color->height > 0);
    EXPECT_TRUE(color->origin.y < 0);
    auto coverage = font.rasterize(glyph.glyph, 1).unwrap();
    EXPECT_EQ(coverage.width, color->width);
    EXPECT_EQ(coverage.height, color->height);
    EXPECT_EQ(coverage.origin, color->origin);
    bool opaque{};
    for (usize i{}; i < coverage.coverage.len(); ++i) {
        const auto base = i * usize(4);
        const auto alpha = color->rgba[base + usize(3)];
        EXPECT_EQ(coverage.coverage[i], alpha);
        EXPECT_EQ(color->rgba[base], alpha);
        EXPECT_EQ(color->rgba[base + usize(1)], 0);
        EXPECT_EQ(color->rgba[base + usize(2)], 0);
        opaque |= alpha == 255;
    }
    EXPECT_TRUE(opaque);
    EXPECT_EQ(font.rasterize_color(glyph.glyph, 0).unwrap_err(), TextError::InvalidValue);

    auto phased = font.rasterize_color(glyph.glyph, 1, {.x_phase = 3}).unwrap();
    ASSERT_TRUE(phased.is_some());
    EXPECT_TRUE(phased->origin != color->origin || phased->rgba.as_slice() != color->rgba.as_slice());
    auto again = font.rasterize_color(glyph.glyph, 1).unwrap();
    ASSERT_TRUE(again.is_some());
    EXPECT_EQ(again->origin, color->origin);
    EXPECT_TRUE(again->rgba.as_slice() == color->rgba.as_slice());
}

TEST(VectextColorGlyph, RgbaBudgetAndMonochromeBypass) {
    TextLimits limits;
    limits.bitmap_bytes = 500;
    auto collection = FontCollection::create({.system_fonts = false, .limits = limits}).unwrap();
    auto color_bytes = tests::font_data("ColorLayers.ttf"_str);
    auto mono_bytes = tests::font_data("DejaVuSans.ttf"_str);
    auto color_source = collection.register_font(color_bytes.as_slice()).unwrap();
    auto mono_source = collection.register_font(mono_bytes.as_slice()).unwrap();
    SystemTextService service(collection);
    auto color = service.layout({.text = "A"_str, .size = 24, .source = Some(color_source)}).unwrap();
    auto mono = service.layout({.text = "A"_str, .size = 24, .source = Some(mono_source)}).unwrap();
    EXPECT_EQ(color.fonts()[usize(0)].rasterize_color(color.glyphs()[usize(0)].glyph, 1).unwrap_err(), TextError::Limit);
    const auto &font = mono.fonts()[usize(0)];
    const auto glyph = mono.glyphs()[usize(0)].glyph;
    EXPECT_EQ(font.glyph_color(glyph), GlyphColor::Monochrome);
    EXPECT_TRUE(font.rasterize_color(glyph, 1).unwrap().is_none());
    EXPECT_TRUE(!font.rasterize(glyph, 1).unwrap().coverage.is_empty());
}
#endif
