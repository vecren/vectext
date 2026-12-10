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
    EXPECT_TRUE(phased->origin != color->origin ||
                phased->rgba.as_slice() != color->rgba.as_slice());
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
    auto color =
        service.layout({.text = "A"_str, .size = 24, .source = Some(color_source)}).unwrap();
    auto mono = service.layout({.text = "A"_str, .size = 24, .source = Some(mono_source)}).unwrap();
    EXPECT_EQ(
        color.fonts()[usize(0)].rasterize_color(color.glyphs()[usize(0)].glyph, 1).unwrap_err(),
        TextError::Limit);
    const auto &font = mono.fonts()[usize(0)];
    const auto glyph = mono.glyphs()[usize(0)].glyph;
    EXPECT_EQ(font.glyph_color(glyph), GlyphColor::Monochrome);
    EXPECT_TRUE(font.rasterize_color(glyph, 1).unwrap().is_none());
    EXPECT_TRUE(!font.rasterize(glyph, 1).unwrap().coverage.is_empty());
}

TEST(VectextColorGlyph, ColrPaintUsesForegroundAndKeepsAdvance) {
    const auto bytes = tests::font_data("ColorPaint.ttf"_str);
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto source = collection.register_font(bytes.as_slice()).unwrap();
    SystemTextService service(collection);
    auto layout = service.layout({.text = "A"_str, .size = 24, .source = Some(source)}).unwrap();
    ASSERT_TRUE(!layout.glyphs().is_empty());
    const auto &glyph = layout.glyphs()[usize(0)];
    const auto &font = layout.fonts()[usize(glyph.font)];
    if (font.glyph_color(glyph.glyph) != GlyphColor::Color)
        GTEST_SKIP() << "HarfBuzz Raster is unavailable";
    EXPECT_EQ(layout.missing_glyphs(), 0u);
    EXPECT_TRUE(glyph.drawable);
    EXPECT_TRUE(layout.ink_bounds().height > 16);
    EXPECT_TRUE(glyph.advance > 14 && glyph.advance < 15);
    EXPECT_TRUE(font.color_uses_foreground(glyph.glyph));

    const auto blue = font.rasterize_color(glyph.glyph, 1, {}, {0, 0, 255}).unwrap();
    const auto green = font.rasterize_color(glyph.glyph, 1, {}, {0, 255, 0}).unwrap();
    ASSERT_TRUE(blue.is_some() && green.is_some());
    ASSERT_TRUE(blue->width > 2 && blue->height > 2);
    EXPECT_EQ(blue->origin, green->origin);
    EXPECT_EQ(blue->width, green->width);
    EXPECT_EQ(blue->height, green->height);
    EXPECT_TRUE(blue->origin.y < 0);
    bool palette_pixel{}, foreground_pixel{};
    for (usize i{}; i < blue->rgba.len(); i += usize(4)) {
        EXPECT_EQ(blue->rgba[i + usize(3)], green->rgba[i + usize(3)]);
        palette_pixel |= blue->rgba[i] == 255 && green->rgba[i] == 255;
        foreground_pixel |= blue->rgba[i + usize(2)] == 255 && green->rgba[i + usize(1)] == 255 &&
                            green->rgba[i + usize(2)] == 0;
    }
    EXPECT_TRUE(palette_pixel && foreground_pixel);
    bool upper_blue{}, lower_blue{};
    for (Index x{}; x < blue->width; ++x) {
        const auto upper = usize((blue->width + x) * 4 + 2);
        const auto lower = usize(((blue->height - 2) * blue->width + x) * 4 + 2);
        upper_blue |= blue->rgba[upper] == 255;
        lower_blue |= blue->rgba[lower] != 0;
    }
    EXPECT_TRUE(upper_blue);
    EXPECT_FALSE(lower_blue);

    const auto coverage = font.rasterize(glyph.glyph, 1).unwrap();
    EXPECT_EQ(coverage.origin, blue->origin);
    EXPECT_EQ(coverage.width, blue->width);
    EXPECT_EQ(coverage.height, blue->height);
    for (usize i{}; i < coverage.coverage.len(); ++i)
        EXPECT_EQ(coverage.coverage[i], blue->rgba[i * usize(4) + usize(3)]);

    const auto phased = font.rasterize_color(glyph.glyph, 1, {.x_phase = 3}, {0, 0, 255}).unwrap();
    ASSERT_TRUE(phased.is_some());
    EXPECT_TRUE(phased->origin != blue->origin || phased->rgba.as_slice() != blue->rgba.as_slice());
    const auto larger = font.rasterize_color(glyph.glyph, 2).unwrap();
    ASSERT_TRUE(larger.is_some());
    EXPECT_TRUE(larger->width > blue->width && larger->height > blue->height);

    TextLimits limits;
    limits.bitmap_bytes = 500;
    auto limited = FontCollection::create({.system_fonts = false, .limits = limits}).unwrap();
    auto limited_source = limited.register_font(bytes.as_slice()).unwrap();
    SystemTextService limited_service(limited);
    auto bounded =
        limited_service.layout({.text = "A"_str, .size = 24, .source = Some(limited_source)})
            .unwrap();
    const auto &bounded_glyph = bounded.glyphs()[usize(0)];
    EXPECT_EQ(bounded.fonts()[usize(bounded_glyph.font)]
                  .rasterize_color(bounded_glyph.glyph, 1)
                  .unwrap_err(),
              TextError::Limit);
}
#endif
