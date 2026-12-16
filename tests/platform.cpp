#include <rstd/test/gtest.hpp>

import vectext;
import vectext.tests;
import rstd.test;
using namespace vectext;
using namespace vectext::tests;
using namespace rstd::prelude;
using namespace rstd::literals;

TEST(VectextPlatform, OriginalRasterizerStillSupportsDefaultRequests) {
    struct LegacyRasterizer final : FontRasterizer {
        auto rasterize(Index glyph, Scalar scale) const -> Result<GlyphBitmap, TextError> override {
            if (glyph != 1)
                return Err(TextError::InvalidIndex);
            return Ok(GlyphBitmap{0, 0, {}, scale, {}});
        }
    };
    auto rasterizer = Box<LegacyRasterizer>::make();
    FontInstance font(
        String::make("Test rasterizer"_str),
        Box<FontRasterizer>::from_raw(rstd::move(rasterizer).into_raw().cast<FontRasterizer>()));
    EXPECT_TRUE(font.family()->is_empty());
    EXPECT_FALSE(font.supports_raster_options());
    EXPECT_EQ(font.rasterize(1, 2).unwrap().scale, 2.);
    EXPECT_EQ(font.rasterize(2, 1, {}).unwrap_err(), TextError::InvalidIndex);
    EXPECT_EQ(font.rasterize(1, 1, {.x_phase = 1}).unwrap_err(), TextError::Unsupported);
    EXPECT_EQ(font.rasterize(1, 1, {.x_phase = 4}).unwrap_err(), TextError::InvalidValue);
}

#if __is_target_os(linux) && !__is_target_environment(android)
TEST(VectextFreeType, FontconfigVariableWeightIsContinuous) {
    SystemTextService service(isolated_collection());
    TextRequest request{.text = "A"_str, .family = "Vectext Test Weight"_str, .size = 100};
    auto shape = [&](unsigned weight) {
        request.weight = Some(weight);
        return service.layout(request).unwrap();
    };
    auto medium = shape(500), next = shape(501), heavy = shape(900);
    EXPECT_LT(medium.logical_bounds().width, next.logical_bounds().width);
    EXPECT_LT(next.logical_bounds().width, heavy.logical_bounds().width);
    EXPECT_EQ(medium.fonts()[usize()].id(), shape(500).fonts()[usize()].id());
    EXPECT_EQ(heavy.fonts()[usize()].id(), shape(1000).fonts()[usize()].id());
}

TEST(VectextFreeType, NativeHintingUsesFontconfigAndWindowScale) {
    SystemTextService service(isolated_collection());
    TextRequest request{
        .text = "Hj\nHj"_str, .family = "DejaVu Sans"_str, .language = "en"_str, .size = 14};
    const auto layout = service.layout(request).unwrap();
    const auto glyph = layout.glyphs()[usize()];
    const auto &font = layout.fonts()[usize(glyph.font)];
    EXPECT_EQ(font.family(), "DejaVu Sans"_str);
    ASSERT_TRUE(font.supports_raster_options());
    EXPECT_EQ(layout.hinting(), GlyphHinting::Default);
    auto system = font.native_raster_options(layout.hinting(), 1);
    EXPECT_EQ(system.hinting, GlyphHinting::Medium);
    EXPECT_TRUE(system.autohint);
    EXPECT_FALSE(system.supports_x_phase());
    EXPECT_TRUE(font.rasterize(glyph.glyph, 1, system).is_ok());
    EXPECT_EQ(font.native_raster_options(layout.hinting(), 1.25), (GlyphRasterOptions{}));
    EXPECT_EQ(font.native_raster_options(layout.hinting(), 2), (GlyphRasterOptions{}));
    EXPECT_EQ(font.native_raster_options(GlyphHinting::None, 1), (GlyphRasterOptions{}));

    request.hinting = TextFormatBuilder{}.hinting(GlyphHinting::Full).build().hinting;
    const auto full = service.layout(request).unwrap();
    EXPECT_EQ(full.hinting(), GlyphHinting::Full);
    EXPECT_EQ(full.fonts()[usize(glyph.font)].id(), font.id());
    EXPECT_EQ(full.logical_bounds(), layout.logical_bounds());
    EXPECT_EQ(full.baseline(), layout.baseline());
    EXPECT_EQ(full.glyphs()[usize()].advance, glyph.advance);
    auto explicit_full = font.native_raster_options(full.hinting(), 2);
    EXPECT_EQ(explicit_full.hinting, GlyphHinting::Full);
    EXPECT_TRUE(explicit_full.autohint);
    EXPECT_FALSE(explicit_full.supports_x_phase());
    EXPECT_TRUE(font.rasterize(glyph.glyph, 2, explicit_full).is_ok());
    explicit_full.x_phase = 1;
    EXPECT_EQ(font.rasterize(glyph.glyph, 2, explicit_full).unwrap_err(), TextError::InvalidValue);
    auto explicit_light = font.native_raster_options(GlyphHinting::Light, 2);
    EXPECT_EQ(explicit_light.hinting, GlyphHinting::Light);
    EXPECT_TRUE(explicit_light.autohint);
    EXPECT_TRUE(explicit_light.supports_x_phase());

    request.language = "fr"_str;
    request.hinting = GlyphHinting::Default;
    const auto french = service.layout(request).unwrap();
    const auto &french_font = french.fonts()[usize(french.glyphs()[usize()].font)];
    EXPECT_EQ(french_font.name(), font.name());
    EXPECT_TRUE(french_font.id() != font.id());
    EXPECT_EQ(french_font.native_raster_options(french.hinting(), 1),
              (GlyphRasterOptions{.hinting = GlyphHinting::Light}));
    EXPECT_EQ(font.native_raster_options(layout.hinting(), 1), system);

    request.hinting = static_cast<GlyphHinting>(99);
    EXPECT_EQ(service.layout(request).unwrap_err(), TextError::InvalidValue);
}

TEST(VectextFreeType, LightHintingAndQuarterPixelRasterization) {
    const auto same_bitmap = [](const GlyphBitmap &a, const GlyphBitmap &b) {
        if (a.width != b.width || a.height != b.height || a.origin != b.origin ||
            a.scale != b.scale)
            return false;
        for (usize i{}; i < a.coverage.len(); ++i)
            if (a.coverage[i] != b.coverage[i])
                return false;
        return true;
    };
    auto service = fixed_service();
    TextRequest request{.text = "Hj\nHj"_str, .family = "DejaVu Sans"_str, .size = 14};
    const auto layout = service.layout(request).unwrap();
    const auto glyph = layout.glyphs()[usize()];
    const auto &font = layout.fonts()[usize(glyph.font)];
    ASSERT_TRUE(font.supports_raster_options());
    const auto initial = font.rasterize(glyph.glyph, 1).unwrap();
    const auto outline = font.outline(glyph.glyph).unwrap();
    const auto light = font.rasterize(glyph.glyph, 1, {.hinting = GlyphHinting::Light}).unwrap();
    const auto phase =
        font.rasterize(glyph.glyph, 1, {.hinting = GlyphHinting::Light, .x_phase = 3}).unwrap();
    ASSERT_FALSE(phase.coverage.is_empty());
    EXPECT_FALSE(same_bitmap(initial, light));
    EXPECT_FALSE(same_bitmap(light, phase));
    EXPECT_EQ(phase.origin.x, __builtin_floor(phase.origin.x));
    EXPECT_EQ(phase.origin.y, light.origin.y);

    const auto ink_center_x = [](const GlyphBitmap &bitmap) {
        Scalar total{}, weighted{};
        for (Index y{}; y < bitmap.height; ++y)
            for (Index x{}; x < bitmap.width; ++x) {
                const auto alpha = bitmap.coverage[usize(y) * usize(bitmap.width) + usize(x)];
                total += alpha;
                weighted += (bitmap.origin.x + x + .5) * alpha;
            }
        return weighted / total;
    };
    EXPECT_TRUE(__builtin_fabs(ink_center_x(phase) - ink_center_x(light) - .75) < .1);
    EXPECT_TRUE(same_bitmap(initial, font.rasterize(glyph.glyph, 1).unwrap()));
    const auto after = font.outline(glyph.glyph).unwrap();
    ASSERT_EQ(outline.commands.len(), after.commands.len());
    for (usize i{}; i < outline.commands.len(); ++i) {
        EXPECT_EQ(outline.commands[i].verb, after.commands[i].verb);
        EXPECT_EQ(outline.commands[i].end, after.commands[i].end);
        EXPECT_EQ(outline.commands[i].control1, after.commands[i].control1);
        EXPECT_EQ(outline.commands[i].control2, after.commands[i].control2);
    }
    const auto relayout = service.layout(request).unwrap();
    EXPECT_EQ(relayout.logical_bounds(), layout.logical_bounds());
    EXPECT_EQ(relayout.glyphs()[usize()].advance, glyph.advance);
    EXPECT_EQ(relayout.baseline(), layout.baseline());
}
#endif

#if !__is_target_os(macos) && !__is_target_os(windows)
TEST(VectextFreeType, FontHeightAdvanceRetainsNativeNegativeLeading) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto bytes = font_data("DejaVuSans.ttf"_str);
    auto source = collection.register_font(bytes.as_slice()).unwrap();
    SystemTextService service(collection);
    TextRequest request{.text = "Ag\nAg\nAg"_str, .size = 10, .source = Some(source)};
    auto original = service.layout(request).unwrap();
    EXPECT_EQ(original.lines()[usize()].ascent, 10.);
    EXPECT_EQ(original.lines()[usize()].descent, 3.);
    EXPECT_EQ(original.lines()[usize(1)].baseline - original.baseline(), 13.);
    EXPECT_EQ(original.typographic_bounds().height, 39.);
    request.line_advance = TextLineAdvance::FontHeight;
    auto compact = service.layout(request).unwrap();
    EXPECT_EQ(compact.lines()[usize(1)].baseline - compact.baseline(), 12.);
    EXPECT_EQ(compact.lines()[usize()].logical.height, 13.);
    EXPECT_EQ(compact.typographic_bounds().height, 37.);
}
#endif

TEST(VectextPlatform, CollectionFacesAndOwnedInput) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    FontSource regular, bold;
    {
        auto bytes = font_data("DejaVuFaces.ttc"_str);
        regular = collection.register_font(bytes.as_slice(), 0).unwrap();
        bold = collection.register_font(bytes.as_slice(), 1).unwrap();
        EXPECT_EQ(collection.register_font(bytes.as_slice(), 2).unwrap_err(), TextError::Font);
    }
    SystemTextService service(collection);
    auto a = service.layout({.text = "A"_str, .source = Some(regular)}).unwrap();
    auto b = service.layout({.text = "A"_str, .source = Some(bold)}).unwrap();
    EXPECT_TRUE(a.fonts()[usize()].id() != b.fonts()[usize()].id());
    EXPECT_TRUE(b.fonts()[usize()].name()->contains("Bold"_str));
    EXPECT_TRUE(b.fonts()[usize()].rasterize(b.glyphs()[usize()].glyph, 1).is_ok());
    collection.refresh().unwrap();
    EXPECT_TRUE(service.layout({.text = "B"_str, .source = Some(bold)}).is_ok());
}

TEST(VectextPlatform, SupplementaryCodepoint) {
    auto service = fixed_service();
    auto layout =
        service.layout({.text = "A\U0001d538B"_str, .family = "DejaVu Sans"_str}).unwrap();
    ASSERT_EQ(layout.glyphs().len(), usize(3));
    EXPECT_EQ(layout.missing_glyphs(), 0u);
    auto glyph = layout.glyphs()[usize(1)];
    EXPECT_EQ(glyph.byte_start, 1u);
    EXPECT_EQ(glyph.byte_end, 5u);
    EXPECT_TRUE(layout.caret(1).is_ok());
    EXPECT_EQ(layout.caret(2).unwrap_err(), TextError::InvalidIndex);
    EXPECT_TRUE(layout.caret(5).is_ok());
    auto bitmap = layout.fonts()[usize(glyph.font)].rasterize(glyph.glyph, 1).unwrap();
    EXPECT_TRUE(!bitmap.coverage.is_empty());
}

TEST(VectextPlatform, BitmapDirectionBaselineAndScale) {
    auto service = fixed_service();
    auto layout =
        service.layout({.text = "Fjg "_str, .family = "DejaVu Sans"_str, .size = 64}).unwrap();
    auto bounds = layout.logical_bounds();
    auto f = layout.glyphs()[usize()];
    auto &font = layout.fonts()[usize(f.font)];
    auto bitmap = font.rasterize(f.glyph, 1).unwrap();
    Serial top{}, bottom{};
    for (Index y = 0; y < bitmap.height / 4; ++y)
        for (Index x = 0; x < bitmap.width; ++x) {
            top += bitmap.coverage[usize(y) * usize(bitmap.width) + usize(x)];
            bottom +=
                bitmap.coverage[usize(bitmap.height - 1 - y) * usize(bitmap.width) + usize(x)];
        }
    EXPECT_TRUE(top > bottom * 2);
    EXPECT_TRUE(bitmap.origin.y < 0);
    auto j = layout.glyphs()[usize(1)];
    EXPECT_TRUE(layout.fonts()[usize(j.font)].rasterize(j.glyph, 1).unwrap().origin.x < 0);
    auto g = layout.glyphs()[usize(2)];
    auto descender = layout.fonts()[usize(g.font)].rasterize(g.glyph, 1).unwrap();
    EXPECT_TRUE(descender.origin.y + descender.height > 0);
    auto fractional = font.rasterize(f.glyph, 1.5).unwrap();
    EXPECT_TRUE(fractional.width > bitmap.width && fractional.height > bitmap.height);
    EXPECT_EQ(fractional.scale, 1.5);
    EXPECT_TRUE(__builtin_fabs(fractional.origin.y / 1.5 - bitmap.origin.y) <= 1);
    EXPECT_EQ(layout.logical_bounds(), bounds);
    EXPECT_EQ(font.rasterize(0xffffffffu, 1).unwrap_err(), TextError::InvalidIndex);
    auto space = layout.glyphs()[usize(3)];
    EXPECT_TRUE(space.advance > 0);
    EXPECT_TRUE(
        layout.fonts()[usize(space.font)].rasterize(space.glyph, 2).unwrap().coverage.is_empty());
}

TEST(VectextPlatform, ExplicitSourceCountsTowardFallbackLimit) {
    TextLimits limits;
    limits.fallback_attempts = 1;
    auto collection = FontCollection::create({.system_fonts = false, .limits = limits}).unwrap();
    auto latin = font_data("DejaVuSans.ttf"_str), cjk = font_data("NotoSansCJK-subset.ttf"_str);
    auto source = collection.register_font(latin.as_slice()).unwrap();
    collection.add_font(cjk.as_slice()).unwrap();
    SystemTextService service(collection);
    EXPECT_EQ(service.layout({.text = "中"_str, .source = Some(source)}).unwrap().missing_glyphs(),
              1u);
}

#if __is_target_os(macos)
TEST(VectextCoreText, ConfigurationAndSystemIsolation) {
    EXPECT_EQ(FontCollection::create({.config_file = "fonts.conf"_str}).unwrap_err(),
              TextError::Unsupported);
    auto isolated = FontCollection::create({.system_fonts = false}).unwrap();
    SystemTextService empty(isolated);
    EXPECT_EQ(empty.layout({.text = "A"_str}).unwrap_err(), TextError::Font);
    auto bytes = font_data("DejaVuFaces.ttc"_str);
    isolated.add_font(bytes.as_slice()).unwrap();
    EXPECT_EQ(empty.layout({.text = "中"_str, .family = "Helvetica"_str}).unwrap().missing_glyphs(),
              1u);
}

TEST(VectextCoreText, SystemCacheRefreshAndGenerics) {
    auto collection = FontCollection::create().unwrap();
    SystemTextService service(collection);
    auto old =
        service.layout({.text = "Hello 中文"_str, .family = "sans-serif"_str, .language = "zh"_str})
            .unwrap();
    EXPECT_EQ(old.missing_glyphs(), 0u);
    auto warm =
        service.layout({.text = "Hello 中文"_str, .family = "sans-serif"_str, .language = "zh"_str})
            .unwrap();
    EXPECT_EQ(old.fonts()[usize()].id(), warm.fonts()[usize()].id());
    EXPECT_EQ(collection.stats().font_bytes, 0u);
    collection.clear_cache();
    auto same =
        service.layout({.text = "Hello"_str, .family = "sans-serif"_str, .language = "zh"_str})
            .unwrap();
    EXPECT_EQ(old.fonts()[usize()].id(), same.fonts()[usize()].id());
    collection.refresh().unwrap();
    auto fresh =
        service.layout({.text = "Hello"_str, .family = "sans-serif"_str, .language = "zh"_str})
            .unwrap();
    EXPECT_TRUE(old.fonts()[usize()].id() != fresh.fonts()[usize()].id());
    EXPECT_TRUE(old.fonts()[usize()].rasterize(old.glyphs()[usize()].glyph, 1).is_ok());
    auto serif = service.layout({.text = "A"_str, .family = "serif"_str}).unwrap();
    auto mono = service.layout({.text = "iW"_str, .family = "monospace"_str}).unwrap();
    EXPECT_TRUE(serif.fonts()[usize()].name() != fresh.fonts()[usize()].name());
    EXPECT_TRUE(__builtin_fabs(mono.glyphs()[usize()].advance - mono.glyphs()[usize(1)].advance) <
                .01);
    auto bold = service.layout({.text = "A"_str, .family = "Helvetica"_str, .bold = true}).unwrap();
    EXPECT_TRUE(bold.fonts()[usize()].name()->contains("Bold"_str));
    auto italic = service.layout({.text = "A"_str, .family = "Times"_str, .italic = true}).unwrap();
    EXPECT_TRUE(italic.fonts()[usize()].name()->contains("Italic"_str));
}

TEST(VectextCoreText, SystemInstanceBudgetAndColorGlyph) {
    TextLimits limits;
    limits.font_instances = 1;
    auto collection = FontCollection::create({.limits = limits}).unwrap();
    SystemTextService service(collection);
    auto kept = service.layout({.text = "A"_str, .family = "Helvetica"_str}).unwrap();
    EXPECT_EQ(service.layout({.text = "中"_str, .family = "Helvetica"_str}).unwrap_err(),
              TextError::Limit);
    EXPECT_TRUE(service.layout({.text = "B"_str, .family = "Helvetica"_str}).is_ok());
    EXPECT_TRUE(kept.fonts()[usize()].rasterize(kept.glyphs()[usize()].glyph, 1).is_ok());
    SystemTextService color;
    auto emoji =
        color.layout({.text = "\U0001f600"_str, .family = "Apple Color Emoji"_str}).unwrap();
    ASSERT_EQ(emoji.missing_glyphs(), 0u);
    auto g = emoji.glyphs()[usize()];
    EXPECT_EQ(emoji.fonts()[usize(g.font)].rasterize(g.glyph, 1).unwrap_err(),
              TextError::Unsupported);
}
#endif

#if __is_target_os(windows)
TEST(VectextDirectWrite, ConfigurationAndSystemIsolation) {
    EXPECT_EQ(FontCollection::create({.config_file = "fonts.conf"_str}).unwrap_err(),
              TextError::Unsupported);
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    SystemTextService service(collection);
    EXPECT_EQ(service.layout({.text = "A"_str}).unwrap_err(), TextError::Font);
    auto bytes = font_data("DejaVuSans.ttf"_str);
    collection.add_font(bytes.as_slice()).unwrap();
    EXPECT_EQ(
        service.layout({.text = "中"_str, .family = "Segoe UI"_str}).unwrap().missing_glyphs(), 1u);
    EXPECT_EQ(collection.stats().font_bytes, bytes.len().to_primitive());
}

TEST(VectextDirectWrite, SystemCacheRefreshAndGenerics) {
    auto collection = FontCollection::create().unwrap();
    SystemTextService service(collection);
    auto old =
        service
            .layout({.text = "Hello 中文"_str, .family = "sans-serif"_str, .language = "zh-CN"_str})
            .unwrap();
    EXPECT_EQ(old.missing_glyphs(), 0u);
    auto warm =
        service
            .layout({.text = "Hello 中文"_str, .family = "sans-serif"_str, .language = "zh-CN"_str})
            .unwrap();
    ASSERT_EQ(old.fonts().len(), warm.fonts().len());
    for (usize i{}; i < old.fonts().len(); ++i)
        EXPECT_EQ(old.fonts()[i].id(), warm.fonts()[i].id());
    EXPECT_EQ(collection.stats().font_bytes, 0u);
    collection.clear_cache();
    auto same = service.layout({.text = "Hello"_str, .family = "sans-serif"_str}).unwrap();
    EXPECT_EQ(old.fonts()[usize()].id(), same.fonts()[usize()].id());
    collection.refresh().unwrap();
    auto fresh = service.layout({.text = "Hello"_str, .family = "sans-serif"_str}).unwrap();
    EXPECT_TRUE(old.fonts()[usize()].id() != fresh.fonts()[usize()].id());
    for (auto &glyph : old.glyphs())
        EXPECT_TRUE(old.fonts()[usize(glyph.font)].rasterize(glyph.glyph, 1).is_ok());
    auto serif = service.layout({.text = "A"_str, .family = "serif"_str}).unwrap();
    auto mono = service.layout({.text = "iW"_str, .family = "monospace"_str}).unwrap();
    EXPECT_TRUE(serif.fonts()[usize()].name() != fresh.fonts()[usize()].name());
    EXPECT_TRUE(__builtin_fabs(mono.glyphs()[usize()].advance - mono.glyphs()[usize(1)].advance) <
                .01);
    auto bold = service.layout({.text = "A"_str, .family = "Segoe UI"_str, .bold = true}).unwrap();
    auto italic =
        service.layout({.text = "A"_str, .family = "Times New Roman"_str, .italic = true}).unwrap();
    EXPECT_TRUE(bold.fonts()[usize()].name()->contains("Bold"_str));
    EXPECT_TRUE(italic.fonts()[usize()].name()->contains("Italic"_str));
    EXPECT_TRUE(
        service.layout({.text = "A"_str, .family = "Vectext nonexistent family"_str}).is_ok());
}

TEST(VectextDirectWrite, SystemFallbackBudgetAndLifetime) {
    SystemTextService scalar;
    auto supplementary =
        scalar.layout({.text = "A\U0001d538B"_str, .family = "Segoe UI"_str}).unwrap();
    ASSERT_EQ(supplementary.glyphs().len(), usize(3));
    EXPECT_EQ(supplementary.missing_glyphs(), 0u);
    EXPECT_EQ(supplementary.glyphs()[usize(1)].byte_start, 1u);
    EXPECT_EQ(supplementary.glyphs()[usize(1)].byte_end, 5u);
    EXPECT_EQ(scalar.layout({.text = "\U0010ffff"_str}).unwrap().missing_glyphs(), 1u);
    TextLimits limits;
    limits.fallback_attempts = 1;
    auto bounded = FontCollection::create({.limits = limits}).unwrap();
    SystemTextService restricted(bounded);
    EXPECT_EQ(
        restricted.layout({.text = "中"_str, .family = "Segoe UI"_str}).unwrap().missing_glyphs(),
        1u);
    limits.fallback_attempts = 2;
    limits.font_instances = 1;
    auto single = FontCollection::create({.limits = limits}).unwrap();
    SystemTextService one(single);
    auto kept = one.layout({.text = "A"_str, .family = "Segoe UI"_str}).unwrap();
    EXPECT_EQ(one.layout({.text = "中"_str, .family = "Segoe UI"_str}).unwrap_err(),
              TextError::Limit);
    EXPECT_TRUE(one.layout({.text = "B"_str, .family = "Segoe UI"_str}).is_ok());
    auto detached = [] {
        SystemTextService service;
        return service.layout({.text = "F中"_str, .family = "Segoe UI"_str}).unwrap();
    }();
    EXPECT_EQ(detached.missing_glyphs(), 0u);
    for (auto &glyph : detached.glyphs()) {
        auto bitmap = detached.fonts()[usize(glyph.font)].rasterize(glyph.glyph, 1).unwrap();
        bool gray{};
        for (auto pixel : bitmap.coverage)
            gray |= pixel > 0 && pixel < 255;
        EXPECT_TRUE(gray);
    }
}
#endif
