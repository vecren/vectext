#include <rstd/test/gtest.hpp>

import vectext;
import vectext.tests;
import rstd.test;
using namespace vectext::tests;
using namespace rstd::prelude;
using namespace rstd::literals;
using namespace vectext;
TEST(VectextFonts, FontHeightAdvancePreservesNegativeLeadingAndFullBounds) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto bytes = font_data("DejaVuSans.ttf"_str);
    auto primary =
        collection.register_font(bytes.as_slice(), 0, Some(FontMetrics{.8, .25, 1})).unwrap();
    SystemTextService service(collection);
    TextRequest request{.text = "Ag\nAg\nAg"_str, .size = 40, .source = Some(primary)};
    auto original = service.layout(request).unwrap();
    EXPECT_EQ(original.lines()[usize()].logical.height, 42.);
    EXPECT_EQ(original.lines()[usize(1)].baseline - original.lines()[usize()].baseline, 42.);
    EXPECT_EQ(original.typographic_bounds().height, 126.);

    request.line_advance = TextLineAdvance::FontHeight;
    auto compact = service.layout(request).unwrap();
    EXPECT_EQ(compact.lines()[usize()].logical.height, 42.);
    EXPECT_EQ(compact.lines()[usize(1)].baseline - compact.lines()[usize()].baseline, 40.);
    EXPECT_EQ(compact.lines()[usize(2)].baseline - compact.lines()[usize(1)].baseline, 40.);
    EXPECT_EQ(compact.typographic_bounds().height, 122.);
    EXPECT_EQ(compact.logical_bounds().height, 122.);
    EXPECT_EQ(compact.lines()[usize(2)].baseline + compact.lines()[usize(2)].descent, 122.);
    EXPECT_EQ(compact.caret(6).unwrap().bounds.y, 80.);
    EXPECT_EQ(compact.caret(6).unwrap().bounds.height, 42.);
    EXPECT_EQ(compact.hit({0, 90}).unwrap().byte_index, 6u);
    auto boxes = compact.range_boxes({3, 5}).unwrap();
    ASSERT_EQ(boxes.len(), usize(1));
    EXPECT_EQ(boxes[usize()].bounds.y, 40.);
    EXPECT_EQ(boxes[usize()].bounds.height, 42.);

    request.line_spacing = 3;
    auto spaced = service.layout(request).unwrap();
    EXPECT_EQ(spaced.lines()[usize(1)].baseline - spaced.lines()[usize()].baseline, 43.);
    EXPECT_EQ(spaced.typographic_bounds().height, 128.);
    request.text = "Ag"_str;
    auto single = service.layout(request).unwrap();
    EXPECT_EQ(single.typographic_bounds().height, 42.);
    EXPECT_EQ(single.baseline(), original.baseline());
    request.line_advance = TextLineAdvance(99);
    EXPECT_EQ(service.layout(request).unwrap_err(), TextError::InvalidValue);
}

TEST(VectextFonts, FontHeightAdvanceStillExpandsForInlineObjects) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto bytes = font_data("DejaVuSans.ttf"_str);
    auto primary =
        collection.register_font(bytes.as_slice(), 0, Some(FontMetrics{.8, .25, 1})).unwrap();
    SystemTextService service(collection);
    TextRequest request{.text = "A\uFFFC\nA"_str,
                        .size = 40,
                        .source = Some(primary),
                        .line_metrics = TextLineMetrics::PrimaryFont,
                        .line_advance = TextLineAdvance::FontHeight};
    for (auto ascent : {20., 35., 80.}) {
        TextInlineObject object{{1, 4}, 10, ascent, 0, {0, -ascent, 10, ascent}};
        request.inline_objects =
            TextInlineObjects::create(request.text,
                                      slice<TextInlineObject>::from_raw_parts(&object, usize(1)))
                .unwrap();
        auto layout = service.layout(request).unwrap();
        const auto expected = ascent <= 32 ? 40 : ascent + 10;
        EXPECT_EQ(layout.lines()[usize(1)].logical.y, expected);
        EXPECT_EQ(layout.lines()[usize()].ascent, rstd::cmp::max(32., ascent));
        EXPECT_EQ(layout.lines()[usize()].descent, 10.);
    }
}

TEST(VectextFonts, FontHeightAdvanceKeepsOverlappingLineBoundsAndQueries) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto latin = font_data("DejaVuSans.ttf"_str), cjk = font_data("NotoSansCJK-subset.ttf"_str);
    auto primary =
        collection.register_font(latin.as_slice(), 0, Some(FontMetrics{.8, .25, 1})).unwrap();
    collection.register_font(cjk.as_slice(), 0, Some(FontMetrics{2, 1, .1})).unwrap();
    SystemTextService service(collection);
    auto layout = service
                      .layout({.text = "中\nA"_str,
                               .size = 20,
                               .source = Some(primary),
                               .line_advance = TextLineAdvance::FontHeight})
                      .unwrap();
    EXPECT_EQ(layout.lines()[usize()].logical.height, 60.);
    EXPECT_EQ(layout.lines()[usize(1)].logical.y, 20.);
    EXPECT_EQ(layout.logical_bounds().height, 60.);
    EXPECT_EQ(layout.typographic_bounds().height, 60.);
    EXPECT_EQ(layout.hit({0, 50}).unwrap().byte_index, 0u);
}

TEST(VectextFonts, PrimaryLineMetricsKeepFallbackGlyphsWithoutExpandingLines) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto latin = font_data("DejaVuSans.ttf"_str);
    auto cjk = font_data("NotoSansCJK-subset.ttf"_str);
    auto primary =
        collection.register_font(latin.as_slice(), 0, Some(FontMetrics{.8, .2, 1})).unwrap();
    collection.register_font(cjk.as_slice(), 0, Some(FontMetrics{2, 1, 3})).unwrap();
    SystemTextService service(collection);
    TextRequest request{.text = "A中\nA"_str, .size = 20, .source = Some(primary)};
    auto expanded = service.layout(request).unwrap();
    EXPECT_EQ(expanded.lines()[usize()].logical.height, 60.);
    request.line_metrics = TextLineMetrics::PrimaryFont;
    request.line_advance = TextLineAdvance::FontHeight;
    auto fixed = service.layout(request).unwrap();
    EXPECT_EQ(fixed.lines()[usize()].logical.height, 20.);
    EXPECT_EQ(fixed.lines()[usize(1)].baseline - fixed.lines()[usize()].baseline, 20.);
    EXPECT_EQ(fixed.typographic_bounds().height, 40.);
    ASSERT_EQ(fixed.glyphs().len(), expanded.glyphs().len());
    EXPECT_EQ(fixed.missing_glyphs(), 0u);
    for (usize index{}; index < fixed.glyphs().len(); ++index) {
        const auto &a = fixed.glyphs()[index], &b = expanded.glyphs()[index];
        EXPECT_EQ(a.glyph, b.glyph);
        EXPECT_EQ(a.advance, b.advance);
        EXPECT_EQ(fixed.fonts()[usize(a.font)].id(), expanded.fonts()[usize(b.font)].id());
    }
    request.line_spacing = 3;
    auto spaced = service.layout(request).unwrap();
    EXPECT_EQ(spaced.lines()[usize(1)].baseline - spaced.lines()[usize()].baseline, 23.);
    request.line_metrics = TextLineMetrics(99);
    EXPECT_EQ(service.layout(request).unwrap_err(), TextError::InvalidValue);
}

TEST(VectextFonts, PrimaryLineMetricsStillIncludeInlineObjectExtents) {
    auto service = fixed_service();
    TextRequest request{
        .text = "A\uFFFC\nA"_str, .size = 20, .line_metrics = TextLineMetrics::PrimaryFont};
    TextInlineObject object{{1, 4}, 10, 80, 20, {0, -80, 10, 100}};
    request.inline_objects =
        TextInlineObjects::create(request.text,
                                  slice<TextInlineObject>::from_raw_parts(&object, usize(1)))
            .unwrap();
    const auto layout = service.layout(request).unwrap();
    EXPECT_EQ(layout.lines()[usize()].ascent, 80.);
    EXPECT_EQ(layout.lines()[usize()].descent, 20.);
    EXPECT_GE(layout.lines()[usize()].logical.height, 100.);
}

TEST(VectextFonts, WeightValidationAndInheritance) {
    auto service = fixed_service();
    for (unsigned weight : {0u, 1001u}) {
        TextRequest request{.text = "x"_str, .weight = Some(weight)};
        EXPECT_EQ(service.layout(request).unwrap_err(), TextError::InvalidValue);
        TextFontSpan span{.range = {0, 1}, .weight = Some(weight)};
        EXPECT_EQ(TextFontSpans::create(request.text,
                                        slice<TextFontSpan>::from_raw_parts(&span, usize(1)))
                      .unwrap_err(),
                  TextError::InvalidValue);
    }
    TextFontSpan input[]{{.range = {0, 1}, .italic = Some(true)},
                         {.range = {1, 2}, .bold = Some(true)},
                         {.range = {2, 3}, .bold = Some(false)},
                         {.range = {3, 4}, .bold = Some(true), .weight = Some(325u)}};
    auto spans =
        TextFontSpans::create("abcd"_str, slice<TextFontSpan>::from_raw_parts(input, usize(4)))
            .unwrap();
    TextFontStyle base{.weight = Some(550u)};
    EXPECT_TRUE(spans.style(0, base).italic);
    EXPECT_EQ(spans.style(0, base).resolved_weight(), 550u);
    EXPECT_EQ(spans.style(1, base).resolved_weight(), 700u);
    EXPECT_EQ(spans.style(2, base).resolved_weight(), 400u);
    EXPECT_EQ(spans.style(3, base).resolved_weight(), 325u);
}

TEST(VectextFonts, StaticWeightMatchingAndFallback) {
    auto collection = fixed_collection();
    auto bytes = font_data("NotoSansCJK-subset.ttf"_str);
    auto cjk = collection.register_font(bytes.as_slice()).unwrap();
    SystemTextService service(collection);
    TextRequest request{.text = "A"_str, .family = "DejaVu Sans"_str};
    for (bool fallback : {false, true}) {
        if (fallback)
            request.source = Some(cjk);
        auto face = [&](unsigned weight) {
            request.weight = Some(weight);
            auto layout = service.layout(request).unwrap();
            EXPECT_EQ(layout.missing_glyphs(), 0u);
            return layout.fonts()[usize(layout.glyphs()[usize()].font)].id();
        };
        auto regular = face(400);
        auto bold = face(700);
        EXPECT_NE(regular, bold);
        EXPECT_EQ(face(500), regular);
        EXPECT_EQ(face(600), bold);
        EXPECT_EQ(face(400), regular);
    }
}

TEST(VectextFonts, WeightAxisAndExplicitVariations) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto bytes = font_data("Weight.ttf"_str);
    auto source = collection.register_font(bytes.as_slice()).unwrap();
    SystemTextService service(collection);
    TextRequest request{.text = "A"_str, .size = 100, .source = Some(source)};
    auto shape = [&](unsigned weight) {
        request.weight = Some(weight);
        return service.layout(request).unwrap();
    };
    auto natural = service.layout(request).unwrap();
    auto normal = shape(400), medium = shape(525), strong = shape(700);
    EXPECT_EQ(natural.fonts()[usize()].id(), shape(450).fonts()[usize()].id());
    EXPECT_NE(natural.fonts()[usize()].id(), normal.fonts()[usize()].id());
    EXPECT_LT(normal.logical_bounds().width, medium.logical_bounds().width);
    EXPECT_LT(medium.logical_bounds().width, strong.logical_bounds().width);
    auto raster_width = [](const TextLayout &layout) {
        return layout.fonts()[usize()].rasterize(layout.glyphs()[usize()].glyph, 1).unwrap().width;
    };
    EXPECT_LT(raster_width(normal), raster_width(medium));
    EXPECT_LT(raster_width(medium), raster_width(strong));
    EXPECT_EQ(shape(1).fonts()[usize()].id(), shape(100).fonts()[usize()].id());
    EXPECT_EQ(shape(1000).fonts()[usize()].id(), shape(900).fonts()[usize()].id());
    request.weight = {};
    request.bold = true;
    EXPECT_EQ(service.layout(request).unwrap().fonts()[usize()].id(), strong.fonts()[usize()].id());
    EXPECT_EQ(shape(525).fonts()[usize()].id(), medium.fonts()[usize()].id());

    FontVariation axes[]{{font_axis_tag('w', 'd', 't', 'h'), 125},
                         {font_axis_tag('w', 'g', 'h', 't'), 525}};
    request.variations = slice<FontVariation>::from_raw_parts(axes, usize(1));
    auto wide = shape(525);
    EXPECT_GT(wide.logical_bounds().width, medium.logical_bounds().width);
    request.variations = slice<FontVariation>::from_raw_parts(axes, usize(2));
    EXPECT_EQ(shape(800).fonts()[usize()].id(), wide.fonts()[usize()].id());
    axes[1].value = 901;
    EXPECT_EQ(service.layout(request).unwrap_err(), TextError::InvalidValue);
    axes[1] = axes[0];
    EXPECT_EQ(service.layout(request).unwrap_err(), TextError::InvalidValue);
}

TEST(VectextFonts, MatchAxesAcrossSpansAndFallback) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto bytes = font_data("Weight.ttf"_str);
    collection.add_font(bytes.as_slice()).unwrap();
    auto cjk = font_data("NotoSansCJK-subset.ttf"_str);
    auto source = collection.register_font(cjk.as_slice()).unwrap();
    SystemTextService service(collection);
    const auto width = font_axis_tag('w', 'd', 't', 'h');
    FontVariation axes[]{{width, 125}, {font_axis_tag('R', 'O', 'N', 'D'), 0}};
    FontVariation wide[]{{width, 9999}};
    TextRequest request{.text = "AAAA"_str,
                        .family = "Vectext Test Weight"_str,
                        .size = 100,
                        .variations = slice<FontVariation>::from_array(axes),
                        .variation_mode = FontVariationMode::MatchAxes};
    TextFontSpan spans[]{
        {.range = {1, 2}, .variations = Some(slice<FontVariation>{})},
        {.range = {2, 3}, .variations = Some(slice<FontVariation>::from_array(wide))}};
    request.font_spans =
        TextFontSpans::create(request.text, slice<TextFontSpan>::from_array(spans)).unwrap();
    wide[0].value = 0;
    for (bool fallback : {false, true}) {
        if (fallback)
            request.source = Some(source);
        auto layout = service.layout(request).unwrap();
        auto glyphs = layout.glyphs();
        ASSERT_EQ(glyphs.len(), usize(4));
        EXPECT_GT(glyphs[usize()].advance, glyphs[usize(1)].advance);
        EXPECT_GE(glyphs[usize(2)].advance, glyphs[usize()].advance);
        EXPECT_EQ(glyphs[usize()].font, glyphs[usize(3)].font);
    }
}

TEST(VectextFonts, WeightVariantsInOneRunAndFallback) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto bytes = font_data("Weight.ttf"_str);
    collection.add_font(bytes.as_slice()).unwrap();
    auto cjk = font_data("NotoSansCJK-subset.ttf"_str);
    auto source = collection.register_font(cjk.as_slice()).unwrap();
    SystemTextService service(collection);
    TextFontSpan spans[]{{.range = {1, 2}, .weight = Some(400u)},
                         {.range = {2, 3}, .weight = Some(500u)},
                         {.range = {3, 4}, .weight = Some(600u)},
                         {.range = {4, 5}, .weight = Some(500u)}};
    TextRequest request{.text = "AAAAA"_str, .family = "Vectext Test Weight"_str, .size = 100};
    request.font_spans =
        TextFontSpans::create(request.text, slice<TextFontSpan>::from_raw_parts(spans, usize(4)))
            .unwrap();
    for (bool fallback : {false, true}) {
        if (fallback)
            request.source = Some(source);
        auto layout = service.layout(request).unwrap();
        EXPECT_EQ(layout.missing_glyphs(), 0u);
        auto glyphs = layout.glyphs();
        ASSERT_EQ(glyphs.len(), usize(5));
        EXPECT_LT(glyphs[usize(1)].advance, glyphs[usize(2)].advance);
        EXPECT_LT(glyphs[usize(2)].advance, glyphs[usize(3)].advance);
        EXPECT_EQ(glyphs[usize(2)].font, glyphs[usize(4)].font);
        EXPECT_EQ(glyphs[usize(2)].advance, glyphs[usize(4)].advance);
    }
}

TEST(VectextFonts, SyntheticWeightCanKeepFallbackAdvancesAndTabStops) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto latin = font_data("DejaVuSans.ttf"_str);
    auto cjk = font_data("NotoSansCJK-subset.ttf"_str);
    auto source = collection.register_font(latin.as_slice()).unwrap();
    collection.add_font(cjk.as_slice()).unwrap();
    SystemTextService service(collection);
    TextRequest request{.text = "A\t中文"_str, .size = 24, .source = Some(source)};
    auto normal = service.layout(request).unwrap();
    request.weight = Some(600u);
    auto expanded = service.layout(request).unwrap();
    request.preserve_advance_on_embolden = true;
    auto preserved = service.layout(request).unwrap();
    EXPECT_EQ(preserved.missing_glyphs(), 0u);
    EXPECT_EQ(normal.logical_bounds().width, preserved.logical_bounds().width);
    EXPECT_LT(preserved.logical_bounds().width, expanded.logical_bounds().width);
}

TEST(VectextFonts, FontSpanOwnershipAndValidation) {
    auto text = String::make("A中文B"_str);
    TextFontSpan input[]{{{1, 4}, Some(true), {}}, {{4, 7}, Some(true), {}}};
    auto spans =
        TextFontSpans::create(text.as_str(), slice<TextFontSpan>::from_raw_parts(input, usize(2)))
            .unwrap();
    text = String();
    input[0].bold = Some(false);
    EXPECT_TRUE(spans.matches("A中文B"_str));
    EXPECT_EQ(spans.spans().len(), usize(1));
    EXPECT_EQ(spans.spans()[usize()].range.end, 7u);
    EXPECT_TRUE((spans.style(1, {false, true}) == TextFontStyle{true, true}));
    EXPECT_TRUE((spans.style(7, {false, true}) == TextFontStyle{false, true}));
    auto copy = spans;
    EXPECT_TRUE(copy == spans);
    TextFontSpan bad[]{{{2, 4}, Some(true), {}},
                       {{1, 9}, Some(true), {}},
                       {{1, 1}, Some(true), {}},
                       {{1, 4}, {}, {}}};
    for (auto span : bad)
        EXPECT_EQ(TextFontSpans::create("A中文B"_str,
                                        slice<TextFontSpan>::from_raw_parts(&span, usize(1)))
                      .unwrap_err(),
                  TextError::InvalidValue);
    TextFontSpan overlap[]{{{1, 7}, Some(true), {}}, {{4, 7}, Some(false), {}}};
    EXPECT_EQ(
        TextFontSpans::create("A中文B"_str, slice<TextFontSpan>::from_raw_parts(overlap, usize(2)))
            .unwrap_err(),
        TextError::InvalidValue);
    TextFontSpan regular{{0, 1}, Some(false), {}};
    auto normal =
        TextFontSpans::create("A"_str, slice<TextFontSpan>::from_raw_parts(&regular, usize(1)))
            .unwrap();
    EXPECT_FALSE(normal.style(0, {true, false}).bold);
}
TEST(VectextFonts, OutlineKeepsClosedContoursAtTheLayoutSize) {
    auto service = fixed_service();
    auto layout =
        service.layout({.text = "a "_str, .family = "DejaVu Sans"_str, .size = 24}).unwrap();
    const auto &glyph = layout.glyphs()[usize(0)], &space = layout.glyphs()[usize(1)];
    const auto &font = layout.fonts()[usize(glyph.font)];
    const auto path = font.outline(glyph.glyph).unwrap();
    unsigned contours{}, curves{};
    bool open{};
    for (const auto &command : path.commands) {
        if (command.verb == GlyphOutlineVerb::Move) {
            EXPECT_FALSE(open);
            open = true;
            EXPECT_TRUE(command.end.y <= 1 && command.end.y >= -24);
        } else {
            EXPECT_TRUE(open);
            if (command.verb == GlyphOutlineVerb::Close) {
                open = false;
                ++contours;
            }
            if (command.verb == GlyphOutlineVerb::Quadratic ||
                command.verb == GlyphOutlineVerb::Cubic)
                ++curves;
        }
    }
    ASSERT_EQ(contours, 2u);
    EXPECT_FALSE(open);
    EXPECT_TRUE(curves > 0);
    EXPECT_TRUE(
        layout.fonts()[usize(space.font)].outline(space.glyph).unwrap().commands.is_empty());
    EXPECT_EQ(font.outline(~Index{}).unwrap_err(), TextError::InvalidIndex);

    (void)font.rasterize(glyph.glyph, 2).unwrap();
    const auto again = font.outline(glyph.glyph).unwrap();
    ASSERT_EQ(path.commands.len(), again.commands.len());
    for (usize i{}; i < path.commands.len(); ++i) {
        const auto &before = path.commands[i], &after = again.commands[i];
        EXPECT_EQ(before.verb, after.verb);
        EXPECT_EQ(before.end, after.end);
        EXPECT_EQ(before.control1, after.control1);
        EXPECT_EQ(before.control2, after.control2);
    }
}
TEST(VectextFonts, FontSpansSelectNativeFacesAndRestore) {
    auto service = fixed_service();
    TextRequest request{.text = "ABCABCABC"_str, .family = "DejaVu Sans"_str, .size = 24};
    auto normal = service.layout(request).unwrap();
    request.bold = true;
    auto bold = service.layout(request).unwrap();
    request.bold = false;
    TextFontSpan span{{3, 6}, Some(true), {}};
    request.font_spans =
        TextFontSpans::create(request.text, slice<TextFontSpan>::from_raw_parts(&span, usize(1)))
            .unwrap();
    auto mixed = service.layout(request).unwrap();
    EXPECT_TRUE(mixed.font_spans() == request.font_spans);
    for (usize i{}; i < usize(9); ++i) {
        auto &glyph = mixed.glyphs()[i];
        auto &expected = (i >= usize(3) && i < usize(6) ? bold : normal).glyphs()[i];
        EXPECT_EQ(
            mixed.fonts()[usize(glyph.font)].id(),
            (i >= usize(3) && i < usize(6) ? bold : normal).fonts()[usize(expected.font)].id());
        EXPECT_EQ(glyph.advance, expected.advance);
        EXPECT_TRUE(mixed.caret(glyph.byte_start).is_ok());
    }
    EXPECT_EQ(mixed.runs().len(), usize(3));
    EXPECT_TRUE(normal.fonts()[usize()].id() != bold.fonts()[usize()].id());
    EXPECT_EQ(mixed.caret(6).unwrap().bounds.x, mixed.glyphs()[usize(6)].position.x);
    request.text = "mismatch"_str;
    EXPECT_EQ(service.layout(request).unwrap_err(), TextError::InvalidValue);
}
TEST(VectextFonts, FontSpansFixedSourceSynthesisAndCache) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto bytes = font_data("DejaVuSans.ttf"_str);
    auto source = collection.register_font(bytes.as_slice()).unwrap();
    SystemTextService service(collection);
    TextRequest request{.text = "WWW"_str, .size = 24, .source = Some(source)};
    auto normal = service.layout(request).unwrap();
    request.bold = true;
    auto bold = service.layout(request).unwrap();
    auto &a = normal.fonts()[usize()], &b = bold.fonts()[usize()];
    request.weight = Some(500u);
    EXPECT_EQ(service.layout(request).unwrap().fonts()[usize()].id(), a.id());
    request.weight = Some(599u);
    EXPECT_EQ(service.layout(request).unwrap().fonts()[usize()].id(), a.id());
    request.weight = Some(600u);
    EXPECT_EQ(service.layout(request).unwrap().fonts()[usize()].id(), b.id());
    request.preserve_advance_on_embolden = true;
    auto preserved = service.layout(request).unwrap();
    EXPECT_EQ(preserved.fonts()[usize()].id(), b.id());
    EXPECT_EQ(preserved.glyphs()[usize()].advance, normal.glyphs()[usize()].advance);
    request.preserve_advance_on_embolden = false;
    EXPECT_EQ(service.layout(request).unwrap().glyphs()[usize()].advance,
              bold.glyphs()[usize()].advance);
    request.weight = Some(700u);
    EXPECT_EQ(service.layout(request).unwrap().fonts()[usize()].id(), b.id());
    request.weight = {};
    EXPECT_TRUE(a.id() != b.id());
    EXPECT_EQ(a.name(), b.name());
    EXPECT_TRUE(bold.glyphs()[usize()].advance > normal.glyphs()[usize()].advance);
    Scalar scales[]{1, 2};
    for (auto scale : scales) {
        auto plain = a.rasterize(normal.glyphs()[usize()].glyph, scale).unwrap(),
             strong = b.rasterize(bold.glyphs()[usize()].glyph, scale).unwrap();
        EXPECT_TRUE(strong.width > plain.width && strong.height > plain.height);
        unsigned long total{}, original{};
        for (auto value : strong.coverage)
            total += value;
        for (auto value : plain.coverage)
            original += value;
        EXPECT_TRUE(total > original);
        EXPECT_EQ(plain.origin, strong.origin);
    }
    collection.clear_cache();
    auto again = service.layout(request).unwrap();
    EXPECT_EQ(again.fonts()[usize()].id(), b.id());
    EXPECT_TRUE(a.rasterize(normal.glyphs()[usize()].glyph, 1).is_ok());
    request.bold = false;
    TextFontSpan span{{1, 2}, Some(true), {}};
    request.font_spans =
        TextFontSpans::create(request.text, slice<TextFontSpan>::from_raw_parts(&span, usize(1)))
            .unwrap();
    auto mixed = service.layout(request).unwrap();
    EXPECT_EQ(mixed.fonts()[usize(mixed.glyphs()[usize(1)].font)].id(), b.id());
    EXPECT_EQ(mixed.fonts()[usize(mixed.glyphs()[usize(2)].font)].id(), a.id());
    auto bold_bytes = font_data("DejaVuSans-Bold.ttf"_str);
    request.source = Some(collection.register_font(bold_bytes.as_slice()).unwrap());
    request.font_spans = {};
    auto native = service.layout(request).unwrap();
    request.bold = true;
    auto native_again = service.layout(request).unwrap();
    EXPECT_EQ(native.fonts()[usize()].id(), native_again.fonts()[usize()].id());
}
TEST(VectextFonts, FontSpansReflowInlineObjectsAndNormalizedBytes) {
    auto service = fixed_service();
    TextRequest request{.text = "iiiiiiii"_str, .family = "DejaVu Sans"_str, .size = 24};
    auto normal = service.layout(request).unwrap();
    request.width = Some(normal.logical_bounds().width + .01);
    TextFontSpan span{{2, 6}, Some(true), {}};
    request.font_spans =
        TextFontSpans::create(request.text, slice<TextFontSpan>::from_raw_parts(&span, usize(1)))
            .unwrap();
    auto wrapped = service.layout(request).unwrap();
    EXPECT_TRUE(wrapped.lines().len() > usize(1));
    for (Index i{}; i <= 8; ++i)
        EXPECT_TRUE(wrapped.caret(i).is_ok());
    request.max_lines = 1;
    request.overflow = TextOverflow::ThreeDots;
    auto clipped = service.layout(request).unwrap();
    EXPECT_TRUE(clipped.hidden_range().is_some());
    EXPECT_TRUE(clipped.font_spans() == request.font_spans);
    request = {.text = "W\uFFFC中W"_str, .family = "DejaVu Sans"_str, .size = 24};
    span.range = {0, 8};
    request.font_spans =
        TextFontSpans::create(request.text, slice<TextFontSpan>::from_raw_parts(&span, usize(1)))
            .unwrap();
    TextInlineObject object{{1, 4}, 1, 1, 0, {0, -1, 1, 1}, TextInlineUnit::Em};
    request.inline_objects =
        TextInlineObjects::create(request.text,
                                  slice<TextInlineObject>::from_raw_parts(&object, usize(1)))
            .unwrap();
    auto inline_layout = service.layout(request).unwrap();
    EXPECT_EQ(inline_layout.inline_boxes().len(), usize(1));
    EXPECT_EQ(inline_layout.inline_boxes()[usize()].logical.width, 24.);
    EXPECT_EQ(inline_layout.glyphs().len(), usize(3));
    EXPECT_EQ(inline_layout.missing_glyphs(), 0u);
    request = {.text = ""_str, .family = "DejaVu Sans"_str};
    Vec<u8> bytes;
    bytes.push(u8('A'));
    bytes.push(u8(0xff));
    bytes.push(u8('B'));
    request.bytes = Some(bytes.as_slice());
    request.invalid_text = InvalidText::Replace;
    span.range = {1, 4};
    request.font_spans =
        TextFontSpans::create("A\uFFFDB"_str, slice<TextFontSpan>::from_raw_parts(&span, usize(1)))
            .unwrap();
    auto normalized = service.layout(request).unwrap();
    EXPECT_EQ(normalized.text(), "A\uFFFDB"_str);
    EXPECT_TRUE(normalized.font_spans() == request.font_spans);
}
TEST(VectextFonts, UnicodeEllipsisPreservesSourceAndClusters) {
    auto service = fixed_service();
    TextRequest request{.text = "éééééééééééééééééééé"_str,
                        .family = "DejaVu Sans"_str,
                        .size = 24,
                        .width = Some(Scalar(100)),
                        .max_lines = 1,
                        .overflow = TextOverflow::Ellipsis};
    auto layout = service.layout(request).unwrap();
    ASSERT_TRUE(layout.hidden_range().is_some());
    auto hidden = *layout.hidden_range();
    EXPECT_EQ(layout.text(), request.text);
    EXPECT_TRUE(request.text->is_char_boundary(usize(hidden.start)));
    EXPECT_EQ(hidden.end, request.text->len().to_primitive());
    EXPECT_EQ(layout.lines().len(), usize(1));
    EXPECT_EQ(layout.missing_glyphs(), 0u);
    EXPECT_LE(layout.logical_bounds().width, 100.);
    auto mark =
        service.layout({.text = "\u2026"_str, .family = "DejaVu Sans"_str, .size = 24}).unwrap();
    ASSERT_EQ(mark.glyphs().len(), usize(1));
    auto last = layout.glyphs()[layout.glyphs().len() - usize(1)];
    EXPECT_EQ(last.glyph, mark.glyphs()[usize()].glyph);
    EXPECT_EQ(last.byte_start, hidden.start);
    EXPECT_EQ(last.byte_end, hidden.start);
    request.overflow = TextOverflow::ThreeDots;
    auto dots = service.layout(request).unwrap();
    auto dot = service.layout({.text = "."_str, .family = "DejaVu Sans"_str, .size = 24}).unwrap();
    ASSERT_TRUE(dots.glyphs().len() >= usize(3));
    for (usize i = dots.glyphs().len() - usize(3); i < dots.glyphs().len(); ++i)
        EXPECT_EQ(dots.glyphs()[i].glyph, dot.glyphs()[usize()].glyph);
    request.text = "first\nsecond\nthird"_str;
    request.max_lines = 2;
    request.overflow = TextOverflow::Ellipsis;
    auto lines = service.layout(request).unwrap();
    EXPECT_EQ(lines.lines().len(), usize(2));
    EXPECT_EQ(lines.text(), request.text);
    EXPECT_TRUE(lines.hidden_range().is_some());
    EXPECT_FALSE((TextFormat{.overflow = TextOverflow(99)}).valid());
}
TEST(VectextFonts, AutoSizeFitsBothBoundsAndKeepsCompleteText) {
    auto service = fixed_service();
    TextRequest request{.text = "Costume Illustration"_str,
                        .family = "DejaVu Sans"_str,
                        .size = 22,
                        .width = Some(Scalar(80)),
                        .height = Some(Scalar(40)),
                        .auto_size = Some(TextAutoSize{12, 24, .25})};
    auto layout = service.layout(request).unwrap();
    ASSERT_TRUE(layout.font_size().is_some());
    auto size = *layout.font_size();
    EXPECT_GE(size, 12.);
    EXPECT_LT(size, 24.);
    EXPECT_EQ(layout.text(), request.text);
    EXPECT_EQ(layout.missing_glyphs(), 0u);
    EXPECT_FALSE(layout.hidden_range().is_some());
    EXPECT_LE(layout.logical_bounds().height, 40.);
    for (const auto &line : layout.lines())
        EXPECT_LE(line.logical.width, 80.);
    auto next = request;
    next.auto_size = None();
    next.size = size + .25;
    auto larger = service.layout(next).unwrap();
    bool overflow = larger.logical_bounds().height > 40;
    for (const auto &line : larger.lines())
        overflow |= line.logical.width > 80;
    EXPECT_TRUE(overflow);
    request.width = Some(Scalar(500));
    request.height = Some(Scalar(100));
    auto roomy = service.layout(request).unwrap();
    EXPECT_EQ(roomy.font_size(), Some(Scalar(24)));
    request.width = Some(Scalar(0));
    request.height = Some(Scalar(0));
    auto minimum = service.layout(request).unwrap();
    EXPECT_EQ(minimum.font_size(), Some(Scalar(12)));
    EXPECT_EQ(minimum.text(), request.text);
    EXPECT_FALSE(minimum.hidden_range().is_some());
    request.height = Some(Scalar(-1));
    EXPECT_EQ(service.layout(request).unwrap_err(), TextError::InvalidValue);
    request.height = None();
    request.auto_size = Some(TextAutoSize{24, 12});
    EXPECT_EQ(service.layout(request).unwrap_err(), TextError::InvalidValue);
}
TEST(VectextFonts, AutoSizeReusesNormalizedTextAndPreservesFontSpans) {
    auto service = fixed_service();
    Vec<u8> bytes;
    bytes.push(u8(0xff));
    for (unsigned i{}; i < 20; ++i)
        bytes.push(u8('A'));
    auto text = "\uFFFDAAAAAAAAAAAAAAAAAAAA"_str;
    TextRequest request{.text = ""_str,
                        .family = "DejaVu Sans"_str,
                        .size = 20,
                        .width = Some(Scalar(90)),
                        .invalid_text = InvalidText::Replace,
                        .height = Some(Scalar(50)),
                        .auto_size = Some(TextAutoSize{10, 24})};
    request.bytes = Some(bytes.as_slice());
    TextFontSpan span{{3, 13}, Some(true), {}};
    request.font_spans =
        TextFontSpans::create(text, slice<TextFontSpan>::from_raw_parts(&span, usize(1))).unwrap();
    auto layout = service.layout(request).unwrap();
    EXPECT_EQ(layout.text(), text);
    EXPECT_EQ(layout.font_spans(), request.font_spans);
    EXPECT_LE(layout.logical_bounds().height, 50.);
    for (Index i{}; i <= text->len().to_primitive(); ++i)
        if (text->is_char_boundary(usize(i)))
            EXPECT_TRUE(layout.caret(i).is_ok());
    request.auto_size = None();
    request.size = layout.font_size().unwrap();
    auto same = service.layout(request).unwrap();
    EXPECT_EQ(layout.logical_bounds(), same.logical_bounds());
    ASSERT_EQ(layout.glyphs().len(), same.glyphs().len());
    for (usize i{}; i < layout.glyphs().len(); ++i) {
        const auto &first = layout.glyphs()[i], &second = same.glyphs()[i];
        EXPECT_EQ(first.glyph, second.glyph);
        EXPECT_EQ(first.byte_start, second.byte_start);
        EXPECT_EQ(first.byte_end, second.byte_end);
        EXPECT_EQ(first.position, second.position);
    }
}
TEST(VectextFonts, LineBreaksOwnTextAndValidateIndices) {
    auto text = String::make("é A"_str);
    Index positions[]{2, 3};
    auto breaks =
        TextLineBreaks::create(text.as_str(), slice<Index>::from_raw_parts(positions, usize(2)))
            .unwrap();
    text = String();
    positions[0] = 1;
    EXPECT_TRUE(breaks.present());
    EXPECT_TRUE(breaks.matches("é A"_str));
    EXPECT_FALSE(breaks.matches("é B"_str));
    EXPECT_EQ(breaks.positions()[usize()], 2u);
    Index equal[]{2, 3};
    auto copy =
        TextLineBreaks::create("é A"_str, slice<Index>::from_raw_parts(equal, usize(2))).unwrap();
    EXPECT_EQ(copy, breaks);
    auto empty = TextLineBreaks::create("Wallpaper"_str, {}).unwrap();
    EXPECT_TRUE(empty.present());
    EXPECT_TRUE(empty.positions().is_empty());
    EXPECT_TRUE(empty != TextLineBreaks{});
    EXPECT_FALSE(empty.matches("Other"_str));
    const Index invalid[]{0, 1, 5};
    for (auto position : invalid)
        EXPECT_EQ(
            TextLineBreaks::create("é A"_str, slice<Index>::from_raw_parts(&position, usize(1)))
                .unwrap_err(),
            TextError::InvalidValue);
    Index duplicate[]{2, 2}, backward[]{3, 2};
    const slice<Index> invalid_lists[]{slice<Index>::from_raw_parts(duplicate, usize(2)),
                                       slice<Index>::from_raw_parts(backward, usize(2))};
    for (auto values : invalid_lists)
        EXPECT_TRUE(TextLineBreaks::create("é A"_str, values).is_err());
    auto service = fixed_service();
    EXPECT_EQ(service.layout({.text = "Other"_str, .line_breaks = breaks}).unwrap_err(),
              TextError::InvalidValue);
}
TEST(VectextFonts, PreferredBreaksShrinkWordsBeforeCharacterFallback) {
    auto service = fixed_service();
    TextRequest request{.text = "Wallpaper"_str,
                        .family = "DejaVu Sans"_str,
                        .size = 24,
                        .width = Some(Scalar(80)),
                        .height = Some(Scalar(100)),
                        .auto_size = Some(TextAutoSize{12, 24, .25})};
    auto legacy = service.layout(request).unwrap();
    EXPECT_TRUE(legacy.emergency_wrap());
    request.line_breaks = TextLineBreaks::create(request.text, {}).unwrap();
    auto selected = service.layout(request).unwrap();
    EXPECT_FALSE(selected.emergency_wrap());
    EXPECT_EQ(selected.line_breaks(), request.line_breaks);
    EXPECT_EQ(selected.text(), request.text);
    EXPECT_EQ(selected.lines().len(), usize(1));
    EXPECT_EQ(selected.glyphs().len(), usize(9));
    EXPECT_EQ(selected.missing_glyphs(), 0u);
    EXPECT_LE(selected.logical_bounds().width, 80.);
    EXPECT_LT(*selected.font_size(), *legacy.font_size());
    EXPECT_GT(*selected.font_size(), 12.);
    auto next = request;
    next.auto_size = None();
    next.size = *selected.font_size() + .25;
    auto larger = service.layout(next).unwrap();
    EXPECT_TRUE(larger.emergency_wrap() || larger.logical_bounds().width > 80);
    request.width = Some(Scalar(1));
    request.height = Some(Scalar(1000));
    auto fallback = service.layout(request).unwrap();
    EXPECT_EQ(fallback.font_size(), Some(Scalar(12)));
    EXPECT_TRUE(fallback.emergency_wrap());
    EXPECT_EQ(fallback.text(), request.text);
    EXPECT_EQ(fallback.glyphs().len(), usize(9));
    EXPECT_FALSE(fallback.hidden_range().is_some());
}
TEST(VectextFonts, PreferredBreaksReuseNormalizedTextAndFontSpans) {
    auto service = fixed_service();
    Vec<u8> bytes;
    bytes.push(u8(0xff));
    for (unsigned i{}; i < 5; ++i)
        bytes.push(u8('A'));
    bytes.push(u8(' '));
    for (unsigned i{}; i < 5; ++i)
        bytes.push(u8('B'));
    auto text = "\uFFFDAAAAA BBBBB"_str;
    Index position = 8;
    TextFontSpan span{{3, 8}, Some(true), {}};
    TextRequest request{.text = ""_str,
                        .family = "DejaVu Sans"_str,
                        .size = 24,
                        .width = Some(Scalar(95)),
                        .whitespace = TextWhitespace::TrimWrap,
                        .bytes = Some(bytes.as_slice()),
                        .invalid_text = InvalidText::Replace,
                        .height = Some(Scalar(100)),
                        .auto_size = Some(TextAutoSize{8, 24})};
    request.line_breaks =
        TextLineBreaks::create(text, slice<Index>::from_raw_parts(&position, usize(1))).unwrap();
    request.font_spans =
        TextFontSpans::create(text, slice<TextFontSpan>::from_raw_parts(&span, usize(1))).unwrap();
    auto selected = service.layout(request).unwrap();
    EXPECT_EQ(selected.text(), text);
    EXPECT_EQ(selected.line_breaks(), request.line_breaks);
    EXPECT_EQ(selected.font_spans(), request.font_spans);
    EXPECT_FALSE(selected.emergency_wrap());
    EXPECT_FALSE(selected.hidden_range().is_some());
    EXPECT_EQ(selected.lines().len(), usize(2));
    EXPECT_EQ(selected.lines()[usize()].byte_end, 9u);
    EXPECT_EQ(selected.missing_glyphs(), 0u);
    for (const auto &glyph : selected.glyphs()) {
        EXPECT_TRUE(text->is_char_boundary(usize(glyph.byte_start)));
        EXPECT_TRUE(text->is_char_boundary(usize(glyph.byte_end)));
    }
    request.auto_size = None();
    request.size = *selected.font_size();
    auto same = service.layout(request).unwrap();
    EXPECT_EQ(same.logical_bounds(), selected.logical_bounds());
    EXPECT_EQ(same.font_spans(), selected.font_spans());
    EXPECT_EQ(same.line_breaks(), selected.line_breaks());
    ASSERT_EQ(same.glyphs().len(), selected.glyphs().len());
    for (usize i{}; i < same.glyphs().len(); ++i) {
        EXPECT_EQ(same.glyphs()[i].glyph, selected.glyphs()[i].glyph);
        EXPECT_EQ(same.glyphs()[i].position, selected.glyphs()[i].position);
    }
}
TEST(VectextFonts, MemoryIdentityAndRefresh) {
    auto collection = fixed_collection();
    auto before = collection.revision();
    SystemTextService a(collection), b(collection);
    auto old = a.layout({.text = "Hello"_str, .family = "DejaVu Sans"_str}).unwrap();
    auto again = b.layout({.text = "World"_str, .family = "DejaVu Sans"_str}).unwrap();
    EXPECT_EQ(old.fonts()[usize()].id(), again.fonts()[usize()].id());
    collection.clear_cache();
    auto warm = b.layout({.text = "World"_str, .family = "DejaVu Sans"_str}).unwrap();
    EXPECT_EQ(old.fonts()[usize()].id(), warm.fonts()[usize()].id());
    collection.refresh().unwrap();
    EXPECT_TRUE(collection.revision() > before);
    auto fresh = a.layout({.text = "Hello"_str, .family = "DejaVu Sans"_str}).unwrap();
    EXPECT_TRUE(fresh.fonts()[usize()].id() != old.fonts()[usize()].id());
    EXPECT_EQ(old.revision(), before);
    EXPECT_TRUE(old.caret(5).is_ok());
    auto &g = old.glyphs()[usize()];
    EXPECT_TRUE(old.fonts()[usize(g.font)].rasterize(g.glyph, 1).is_ok());
}
TEST(VectextFonts, ErrorsAndStyles) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    unsigned char corrupt[]{1, 2, 3, 4};
    EXPECT_EQ(
        collection.add_font(slice<unsigned char>::from_raw_parts(corrupt, usize(4))).unwrap_err(),
        TextError::Font);
    auto bytes = font_data("DejaVuSans.ttf"_str);
    EXPECT_EQ(collection.add_font(bytes.as_slice(), 1).unwrap_err(), TextError::Font);
    collection.add_font(bytes.as_slice()).unwrap();
    auto bold = font_data("DejaVuSans-Bold.ttf"_str);
    collection.add_font(bold.as_slice()).unwrap();
    SystemTextService service(collection);
    auto regular = service.layout({.text = "A"_str, .family = "DejaVu Sans"_str}).unwrap();
    auto heavy =
        service.layout({.text = "A"_str, .family = "DejaVu Sans"_str, .bold = true}).unwrap();
    EXPECT_TRUE(regular.fonts()[usize()].id() != heavy.fonts()[usize()].id());
    EXPECT_TRUE(heavy.fonts()[usize()].name()->contains("Bold"_str));
    EXPECT_EQ(service.layout({.text = "a\0b"_str}).unwrap_err(), TextError::InvalidUtf8);
    EXPECT_EQ(service.layout({.size = -1}).unwrap_err(), TextError::InvalidValue);
    EXPECT_EQ(service.layout({.size = 0.001}).unwrap_err(), TextError::InvalidValue);
    EXPECT_EQ(service.layout({.direction = static_cast<TextDirection>(99)}).unwrap_err(),
              TextError::InvalidValue);
    EXPECT_EQ(service.layout({.width = Some(-1.0)}).unwrap_err(), TextError::InvalidValue);
    EXPECT_EQ(service.layout({.line_spacing = -1}).unwrap_err(), TextError::InvalidValue);
}
TEST(VectextFonts, SystemSmoke) {
    SystemTextService service;
    auto value = service.layout({.text = "Hello 中文"_str});
    ASSERT_TRUE(value.is_ok());
    EXPECT_TRUE(value.unwrap().logical_bounds().width > 0);
}
#if !__is_target_os(macos) && !__is_target_os(windows)
TEST(VectextFonts, IsolatedFontconfig) {
    auto collection = isolated_collection();
    SystemTextService service(collection);
    auto layout = service.layout({.text = "ABC 中文"_str, .family = "DejaVu Sans"_str}).unwrap();
    EXPECT_EQ(layout.missing_glyphs(), 0u);
    EXPECT_EQ(layout.fonts().len(), usize(2));
    EXPECT_TRUE(collection.stats().font_bytes > 0);
}
#endif
#if __is_target_os(linux) && !__is_target_environment(android)
TEST(VectextFonts, FontconfigMatchesSeeNewApplicationFonts) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto latin = font_data("DejaVuSans.ttf"_str);
    collection.add_font(latin.as_slice()).unwrap();
    SystemTextService service(collection);
    const TextRequest request{.text = "A\u4e2d"_str, .family = "DejaVu Sans"_str};
    auto before = service.layout(request).unwrap();
    EXPECT_EQ(before.missing_glyphs(), 1u);

    auto cjk = font_data("NotoSansCJK-subset.ttf"_str);
    collection.add_font(cjk.as_slice()).unwrap();
    auto after = service.layout(request).unwrap();
    EXPECT_EQ(after.missing_glyphs(), 0u);
    EXPECT_EQ(after.fonts().len(), usize(2));
}

TEST(VectextFonts, FontconfigFallbackBudgetSkipsFontsWithoutCoverage) {
    TextLimits limits;
    limits.fallback_attempts = 2;
    auto collection = FontCollection::create({.system_fonts = false, .limits = limits}).unwrap();
    const ref<str> names[]{"DejaVuSans.ttf"_str, "DejaVuSans-Bold.ttf"_str,
                           "NotoSansCJK-subset.ttf"_str};
    for (auto name : names) {
        const auto bytes = font_data(name);
        collection.add_font(bytes.as_slice()).unwrap();
    }
    SystemTextService service(collection);
    auto layout = service.layout({.text = "A\u4e2d"_str, .family = "DejaVu Sans"_str}).unwrap();
    EXPECT_EQ(layout.missing_glyphs(), 0u);
    ASSERT_EQ(layout.glyphs().len(), usize(2));
    const auto &cjk = layout.glyphs()[usize(1)];
    EXPECT_TRUE(layout.fonts()[usize(cjk.font)].name()->contains("Noto Sans CJK"_str));
    EXPECT_TRUE(layout.fonts()[usize(cjk.font)].rasterize(cjk.glyph, 1).is_ok());
}
#endif
TEST(VectextFonts, Budgets) {
    TextLimits limits;
    limits.font_instances = 1;
    auto collection = FontCollection::create({.system_fonts = false, .limits = limits}).unwrap();
    auto bytes = font_data("DejaVuSans.ttf"_str);
    collection.add_font(bytes.as_slice()).unwrap();
    SystemTextService service(collection);
    auto retained = service.layout({.text = "A"_str}).unwrap();
    EXPECT_EQ(service.layout({.text = "B"_str, .size = 20}).unwrap_err(), TextError::Limit);
    collection.clear_cache();
    EXPECT_EQ(service.layout({.text = "B"_str, .size = 20}).unwrap_err(), TextError::Limit);
    EXPECT_TRUE(service.layout({.text = "B"_str}).is_ok());
    EXPECT_EQ(
        retained.fonts()[usize()].rasterize(retained.glyphs()[usize()].glyph, 0.0).unwrap_err(),
        TextError::InvalidValue);
    limits.font_bytes = 100;
    auto small = FontCollection::create({.system_fonts = false, .limits = limits}).unwrap();
    EXPECT_EQ(small.add_font(bytes.as_slice()).unwrap_err(), TextError::Limit);
    EXPECT_EQ(small.stats().font_bytes, 0u);
}
TEST(VectextFonts, RasterBudgetAndMetrics) {
    TextLimits limits;
    limits.bitmap_extent = 32;
    limits.bitmap_bytes = 1024;
    auto collection = FontCollection::create({.system_fonts = false, .limits = limits}).unwrap();
    auto bytes = font_data("DejaVuSans.ttf"_str);
    collection.add_font(bytes.as_slice()).unwrap();
    SystemTextService service(collection);
    auto layout = service.layout({.text = "j "_str, .family = "DejaVu Sans"_str}).unwrap();
    auto bounds = layout.logical_bounds();
    auto &g = layout.glyphs()[usize()];
    auto &font = layout.fonts()[usize(g.font)];
    EXPECT_TRUE(font.rasterize(g.glyph, 1).unwrap().origin.x < 0);
    EXPECT_EQ(font.rasterize(g.glyph, 3).unwrap_err(), TextError::Limit);
    EXPECT_EQ(layout.logical_bounds(), bounds);
    auto space = layout.glyphs()[usize(1)];
    auto empty = font.rasterize(space.glyph, 1).unwrap();
    EXPECT_TRUE(empty.coverage.is_empty());
    EXPECT_TRUE(space.advance > 0);
}
TEST(VectextFonts, ColorOnlyGlyphRasterContract) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto bytes = font_data("ColorLayers.ttf"_str);
    auto source = collection.register_font(bytes.as_slice()).unwrap();
    SystemTextService service(collection);
    TextRequest request{.text = "A"_str, .source = Some(source)};
    auto layout = service.layout(request).unwrap();
    const auto &glyph = layout.glyphs()[usize()];
#if !__is_target_os(macos) && !__is_target_os(windows) && !__is_target_environment(android)
    EXPECT_EQ(layout.missing_glyphs(), 0u);
    EXPECT_FALSE(glyph.missing);
    auto &font = layout.fonts()[usize(glyph.font)];
    EXPECT_EQ(font.glyph_color(glyph.glyph), GlyphColor::Color);
    EXPECT_TRUE(!font.rasterize(glyph.glyph, 1).unwrap().coverage.is_empty());
    auto outline_bytes = font_data("DejaVuSans.ttf"_str);
    auto outline = collection.register_font(outline_bytes.as_slice()).unwrap();
    request.source = Some(outline);
    auto expected = service.layout(request).unwrap();
    EXPECT_EQ(expected.fonts()[usize()].glyph_color(expected.glyphs()[usize()].glyph),
              GlyphColor::Monochrome);
#else
    EXPECT_EQ(layout.fonts()[usize(glyph.font)].rasterize(glyph.glyph, 1).unwrap_err(),
              TextError::Unsupported);
#endif
}
#if !__is_target_os(macos) && !__is_target_os(windows)
TEST(VectextFonts, FileSourcesRefreshAndBudgetLifetime) {
    auto collection = isolated_collection();
    SystemTextService service(collection);
    {
        auto old = service.layout({.text = "A"_str, .family = "DejaVu Sans"_str}).unwrap();
        auto bytes = collection.stats().font_bytes;
        EXPECT_TRUE(bytes > 0);
        collection.clear_cache();
        EXPECT_EQ(collection.stats().font_bytes, bytes);
        auto same = service.layout({.text = "B"_str, .family = "DejaVu Sans"_str}).unwrap();
        EXPECT_EQ(same.fonts()[usize()].id(), old.fonts()[usize()].id());
        collection.refresh().unwrap();
        auto fresh = service.layout({.text = "C"_str, .family = "DejaVu Sans"_str}).unwrap();
        EXPECT_TRUE(fresh.fonts()[usize()].id() != old.fonts()[usize()].id());
        EXPECT_EQ(collection.stats().font_bytes, bytes * 2);
        EXPECT_TRUE(old.fonts()[usize()].rasterize(old.glyphs()[usize()].glyph, 1).is_ok());
    }
    collection.clear_cache();
    EXPECT_EQ(collection.stats().font_bytes, 0u);
    EXPECT_EQ(collection.stats().instances, 0u);
}
#endif
TEST(VectextFonts, GlyphBudgetAndFallbackLimit) {
    TextLimits limits;
    limits.glyphs = 1;
    limits.fallback_attempts = 1;
    auto collection = FontCollection::create({.system_fonts = false, .limits = limits}).unwrap();
    auto latin = font_data("DejaVuSans.ttf"_str), cjk = font_data("NotoSansCJK-subset.ttf"_str);
    collection.add_font(latin.as_slice()).unwrap();
    collection.add_font(cjk.as_slice()).unwrap();
    SystemTextService service(collection);
    EXPECT_EQ(service.layout({.text = "ab"_str}).unwrap_err(), TextError::Limit);
    EXPECT_TRUE(service.layout({.text = "\nA\n"_str}).is_ok());
    auto missing = service.layout({.text = "中"_str, .family = "DejaVu Sans"_str}).unwrap();
    EXPECT_EQ(missing.missing_glyphs(), 1u);
}
TEST(VectextFonts, ExplicitSourceSurvivesRefresh) {
    auto collection = fixed_collection();
    auto bytes = font_data("DejaVuSans-Bold.ttf"_str);
    auto source = collection.register_font(bytes.as_slice()).unwrap();
    SystemTextService service(collection);
    auto selected = service.layout({.text = "A中"_str, .source = Some(source)}).unwrap();
    EXPECT_TRUE(selected.fonts()[usize()].name()->contains("Bold"_str));
    EXPECT_EQ(selected.missing_glyphs(), 0u);
    collection.refresh().unwrap();
    EXPECT_TRUE(service.layout({.text = "A"_str, .source = Some(source)}).is_ok());
    auto other = fixed_service();
    EXPECT_EQ(other.layout({.text = "A"_str, .source = Some(source)}).unwrap_err(),
              TextError::InvalidValue);
}
TEST(VectextFonts, RegisteredMetricsBelongToSourceAndPreserveGlyphs) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto bytes = font_data("DejaVuSans.ttf"_str);
    auto ordinary = collection.register_font(bytes.as_slice()).unwrap();
    auto explicit_source =
        collection.register_font(bytes.as_slice(), 0, Some(FontMetrics{.8, .2, 1.1})).unwrap();
    SystemTextService service(collection);
    TextRequest request{.text = "A\nB"_str, .size = 20, .source = Some(ordinary)};
    auto native = service.layout(request).unwrap();
    request.source = Some(explicit_source);
    auto selected = service.layout(request).unwrap();
    ASSERT_EQ(selected.lines().len(), usize(2));
    EXPECT_EQ(selected.lines()[usize()].baseline, 16.);
    EXPECT_EQ(selected.lines()[usize()].logical.height, 22.);
    EXPECT_EQ(selected.logical_bounds().height, 44.);
    for (usize i{}; i < native.glyphs().len(); ++i) {
        EXPECT_EQ(native.glyphs()[i].glyph, selected.glyphs()[i].glyph);
        EXPECT_EQ(native.glyphs()[i].advance, selected.glyphs()[i].advance);
    }
    auto again = service.layout(request).unwrap();
    EXPECT_EQ(again.fonts()[usize()].id(), selected.fonts()[usize()].id());
    collection.clear_cache();
    collection.refresh().unwrap();
    auto fresh = service.layout(request).unwrap();
    EXPECT_EQ(fresh.logical_bounds(), selected.logical_bounds());
    EXPECT_EQ(fresh.baseline(), selected.baseline());
    EXPECT_TRUE(selected.fonts()[usize()].rasterize(selected.glyphs()[usize()].glyph, 1).is_ok());
    request.size = 10;
    auto smaller = service.layout(request).unwrap();
    EXPECT_EQ(smaller.logical_bounds().height, 22.);
    EXPECT_EQ(smaller.baseline(), 8.);
    request.source = Some(ordinary);
    request.size = 20;
    auto unchanged = service.layout(request).unwrap();
    EXPECT_EQ(unchanged.logical_bounds(), native.logical_bounds());
    EXPECT_EQ(unchanged.baseline(), native.baseline());
    auto revision = collection.revision(), count = collection.stats().font_bytes;
    const FontMetrics invalid[]{
        {-1, 0, 1}, {0, 0, 1}, {1, 0, 0}, {1, 0, __builtin_nan("")}, {65, 0, 65}};
    for (auto metrics : invalid)
        EXPECT_EQ(collection.register_font(bytes.as_slice(), 0, Some(metrics)).unwrap_err(),
                  TextError::InvalidValue);
    EXPECT_EQ(collection.revision(), revision);
    EXPECT_EQ(collection.stats().font_bytes, count);
}

TEST(VectextGlyphLine, ExplicitGlyphAndUtf8ClustersShareFontAndCaretPositions) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto bytes = font_data("DejaVuSans.ttf"_str);
    auto source = collection.register_font(bytes.as_slice()).unwrap();
    SystemTextService service(collection);
    auto reference = service.layout({.text = "A"_str, .size = 24, .source = Some(source)}).unwrap();
    auto id = reference.glyphs()[usize()].glyph;
    GlyphInput glyphs[]{{.byte_end = 2, .glyph = Some(Index(id)), .advance = Some(14.)},
                        {.byte_end = 4, .codepoint = 0xe9, .advance = Some(12.), .spacing = 1}};
    GlyphLineRequest line{.text = "ffé"_str,
                          .glyphs = slice<GlyphInput>::from_array(glyphs),
                          .size = 24,
                          .source = Some(source)};
    auto layout = service.glyph_line(line).unwrap();
    EXPECT_EQ(layout.text(), "ffé"_str);
    EXPECT_EQ(layout.glyphs().len(), usize(2));
    EXPECT_EQ(layout.glyphs()[usize()].glyph, id);
    EXPECT_EQ(layout.glyphs()[usize(1)].position.x, 14.);
    EXPECT_EQ(layout.logical_bounds().width, 27.);
    EXPECT_EQ(layout.caret(2).unwrap().bounds.x, 14.);
    EXPECT_EQ(layout.hit({26., 3.}).unwrap().byte_index, 4u);
    EXPECT_TRUE(layout.caret(1).is_err());
    EXPECT_TRUE(layout.fonts()[usize()].rasterize(id, 1.).is_ok());
    line.source = None();
    EXPECT_TRUE(service.glyph_line(line).is_err());
    line.source = Some(source);
    glyphs[0].byte_end = 3;
    EXPECT_TRUE(service.glyph_line(line).is_err());
    glyphs[0].byte_end = 2;
    glyphs[1].spacing = -20;
    EXPECT_TRUE(service.glyph_line(line).is_err());
}
#if __is_target_os(linux) && !__is_target_environment(android)
TEST(VectextGlyphLine, SourceWithoutUnicodeMapCanDrawExplicitGlyphs) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto bytes = font_data("DejaVuSans.ttf"_str);
    const auto n = (unsigned(bytes[usize(4)]) << 8) | bytes[usize(5)];
    auto *tables = bytes.as_mut_slice().as_raw_ptr() + 12;
    ASSERT_TRUE(bytes.len() >= usize(12 + n * 16));
    for (unsigned i = 0; i < n; ++i) {
        auto *tag = tables + i * 16;
        if (!__builtin_memcmp(tag, "cmap", 4) || !__builtin_memcmp(tag, "post", 4))
            tag[0] = 'x';
    }
    EXPECT_TRUE(collection.register_font(bytes.as_slice()).is_err());
    auto source =
        collection.register_font(bytes.as_slice(), 0, {}, FontAccess::GlyphIndices).unwrap();
    SystemTextService service(collection);
    GlyphInput glyphs[]{{.byte_end = 1, .glyph = Some(Index(36)), .advance = Some(12.)}};
    auto layout = service
                      .glyph_line({.text = "A"_str,
                                   .glyphs = slice<GlyphInput>::from_array(glyphs),
                                   .source = Some(source)})
                      .unwrap();
    EXPECT_EQ(layout.missing_glyphs(), 0u);
    EXPECT_TRUE(layout.fonts()[usize()].rasterize(36, 1.).is_ok());
}
#endif
