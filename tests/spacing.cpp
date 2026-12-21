#include <rstd/test/gtest.hpp>
import vectext;
import vectext.tests;
import rstd.test;
using namespace vectext;
using namespace vectext::tests;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace {
auto near(Scalar a, Scalar b) -> bool { return __builtin_fabs(a - b) < 1e-9; }

TEST(CharacterSpacing, WebIncludesTrailingSpacingAndBoundsNegativeAdvances) {
    auto service = fixed_service();
    TextRequest request{.text = "AAA"_str, .wrap = TextWrap::None, .character_spacing = 2};
    auto ordinary = service.layout(request).unwrap();
    request.spacing.policy = TextSpacingPolicy::Web;
    auto web = service.layout(request).unwrap();
    EXPECT_TRUE(near(web.logical_bounds().width, ordinary.logical_bounds().width + 2));
    request.character_spacing = -100;
    auto tight = service.layout(request).unwrap();
    EXPECT_EQ(tight.logical_bounds().width, Scalar(0));
    EXPECT_EQ(tight.caret(3).unwrap().bounds.x, Scalar(0));
}

TEST(CharacterSpacing, AdvancesQueriesAndDefaultAreConsistent) {
    auto service = fixed_service();
    TextRequest request{.text = "AAA"_str, .wrap = TextWrap::None};
    auto original = service.layout(request).unwrap();
    request.character_spacing = 0;
    auto zero = service.layout(request).unwrap();
    EXPECT_EQ(zero.logical_bounds(), original.logical_bounds());
    EXPECT_EQ(zero.ink_bounds(), original.ink_bounds());
    for (Index i{}; i < 3; ++i) {
        EXPECT_EQ(zero.glyphs()[usize(i)].position, original.glyphs()[usize(i)].position);
        EXPECT_EQ(zero.glyphs()[usize(i)].advance, original.glyphs()[usize(i)].advance);
    }
    const Scalar gaps[]{4, -1};
    for (auto gap : gaps) {
        request.character_spacing = gap;
        auto spaced = service.layout(request).unwrap();
        EXPECT_EQ(spaced.character_spacing(), gap);
        EXPECT_TRUE(near(spaced.logical_bounds().width, original.logical_bounds().width + 2 * gap));
        for (Index i{}; i < 3; ++i) {
            auto &glyph = spaced.glyphs()[usize(i)];
            EXPECT_TRUE(near(glyph.position.x, original.glyphs()[usize(i)].position.x + i * gap));
            EXPECT_TRUE(
                near(glyph.advance, original.glyphs()[usize(i)].advance + (i < 2 ? gap : 0)));
            EXPECT_TRUE(near(spaced.caret(i).unwrap().bounds.x, glyph.position.x));
            EXPECT_EQ(spaced.hit({glyph.position.x, 1}).unwrap().byte_index, i);
        }
        EXPECT_TRUE(near(spaced.caret(3).unwrap().bounds.x, spaced.logical_bounds().width));
        auto boxes = spaced.range_boxes({0, 3}).unwrap();
        ASSERT_EQ(boxes.len(), usize(1));
        EXPECT_TRUE(near(boxes[usize()].bounds.width, spaced.logical_bounds().width));
    }
    EXPECT_EQ(original.character_spacing(), Scalar(0));
}

TEST(CharacterSpacing, WrapAlignmentAndNewlinesExcludeTrailingSpacing) {
    auto service = fixed_service();
    auto glyph_width = service.layout({.text = "H"_str}).unwrap().logical_bounds().width;
    TextRequest request{
        .text = "HHH"_str, .width = Some(glyph_width * 2 + 4), .character_spacing = 4};
    auto wrapped = service.layout(request).unwrap();
    ASSERT_EQ(wrapped.lines().len(), usize(2));
    EXPECT_EQ(wrapped.lines()[usize()].byte_end, Index(2));
    EXPECT_TRUE(near(wrapped.lines()[usize()].logical.width, glyph_width * 2 + 4));
    EXPECT_TRUE(near(wrapped.lines()[usize(1)].logical.width, glyph_width));
    request.width = Some(glyph_width);
    auto singles = service.layout(request).unwrap();
    ASSERT_EQ(singles.lines().len(), usize(3));
    for (const auto &line : singles.lines())
        EXPECT_TRUE(near(line.logical.width, glyph_width));
    request.text = "HH\nH\n"_str;
    request.width = Some(Scalar(100));
    request.alignment = TextAlignment::Center;
    auto aligned = service.layout(request).unwrap();
    ASSERT_EQ(aligned.lines().len(), usize(3));
    EXPECT_TRUE(near(aligned.lines()[usize()].logical.x, (100 - 2 * glyph_width - 4) / 2));
    EXPECT_TRUE(near(aligned.lines()[usize(1)].logical.x, (100 - glyph_width) / 2));
    EXPECT_EQ(aligned.lines()[usize(2)].logical.width, Scalar(0));
}

TEST(CharacterSpacing, TabsKeepStopsAndDoNotAddTheirOwnSpacing) {
    auto service = fixed_service();
    TextRequest request{.text = "A\tB"_str, .wrap = TextWrap::None};
    auto base = service.layout(request).unwrap();
    request.character_spacing = 2;
    auto stops = service.layout(request).unwrap();
    EXPECT_EQ(stops.glyphs()[usize(2)].position.x, base.glyphs()[usize(2)].position.x);
    EXPECT_EQ(stops.logical_bounds().width, base.logical_bounds().width);
    EXPECT_TRUE(near(stops.glyphs()[usize(1)].advance, base.glyphs()[usize(1)].advance - 2));
    request.tabs = TextTabs::Ignore;
    auto ignored = service.layout(request).unwrap();
    EXPECT_EQ(ignored.glyphs()[usize(1)].advance, Scalar(0));
    EXPECT_TRUE(near(ignored.glyphs()[usize(2)].position.x, base.glyphs()[usize()].advance + 2));
}

TEST(FixedTabStops, MoveGlyphsAndCaretsWithoutChangingText) {
    auto service = fixed_service();
    TextRequest request{.text = "A\tB\tC\n\tD"_str, .wrap = TextWrap::None};
    const auto base = service.layout(request).unwrap();
    const auto space = service.layout({.text = " "_str}).unwrap().logical_bounds().width;
    EXPECT_EQ(base.tab_stop_distance(), None<Scalar>());
    EXPECT_TRUE(near(base.caret(2).unwrap().bounds.x, space * 8));

    request.tab_stop_distance = Some(80.0);
    const auto fixed = service.layout(request).unwrap();
    ASSERT_EQ(fixed.lines().len(), usize(2));
    EXPECT_EQ(fixed.text(), request.text);
    EXPECT_EQ(fixed.tab_stop_distance(), Some(80.0));
    EXPECT_EQ(fixed.caret(2).unwrap().bounds.x, 80.0);
    EXPECT_EQ(fixed.caret(4).unwrap().bounds.x, 160.0);
    EXPECT_EQ(fixed.caret(7).unwrap().bounds.x, 80.0);
    EXPECT_EQ(fixed.glyphs()[usize(2)].position.x, 80.0);
    EXPECT_EQ(fixed.glyphs()[usize(4)].position.x, 160.0);
    EXPECT_EQ(fixed.glyphs()[usize(6)].position.x, 80.0);
    EXPECT_FALSE(fixed.glyphs()[usize(1)].drawable);
    EXPECT_EQ(fixed.hit({80, 1}).unwrap().byte_index, 2u);

    request.tabs = TextTabs::Ignore;
    const auto ignored_with_distance = service.layout(request).unwrap();
    request.tab_stop_distance = None();
    const auto ignored = service.layout(request).unwrap();
    EXPECT_EQ(ignored_with_distance.logical_bounds(), ignored.logical_bounds());
    EXPECT_EQ(ignored_with_distance.caret(2).unwrap().bounds, ignored.caret(2).unwrap().bounds);
    EXPECT_EQ(ignored_with_distance.glyphs()[usize(1)].advance, 0.0);
}

TEST(FixedTabStops, ParticipateInSoftWrappingAndValidateDistance) {
    auto service = fixed_service();
    TextRequest request{.text = "A\tBBBB"_str, .width = Some(100.0)};
    ASSERT_EQ(service.layout(request).unwrap().lines().len(), usize(1));
    request.tab_stop_distance = Some(80.0);
    const auto wrapped = service.layout(request).unwrap();
    ASSERT_EQ(wrapped.lines().len(), usize(2));
    EXPECT_EQ(wrapped.text(), request.text);
    EXPECT_EQ(wrapped.lines()[usize(0)].byte_end, 2u);
    EXPECT_EQ(wrapped.lines()[usize(0)].logical.width, 80.0);
    EXPECT_EQ(wrapped.lines()[usize(1)].byte_start, 2u);
    EXPECT_EQ(wrapped.caret(2, TextAffinity::Upstream).unwrap().bounds.x, 80.0);
    EXPECT_EQ(wrapped.caret(2, TextAffinity::Downstream).unwrap().bounds.x, 0.0);

    const Scalar invalid[]{-1, 0, .001, 1048577, __builtin_inf(), __builtin_nan("")};
    for (auto distance : invalid) {
        request.tab_stop_distance = Some(distance);
        EXPECT_EQ(service.layout(request).unwrap_err(), TextError::InvalidValue);
    }
}

TEST(CharacterSpacing, InlineObjectsAndScalarBoundariesShareTheSameAdvances) {
    auto service = fixed_service();
    auto text = "A\uFFFCé"_str;
    TextInlineObject object{{1, 4}, 10, 8, 2, {0, -8, 10, 10}};
    auto objects =
        TextInlineObjects::create(text, slice<TextInlineObject>::from_raw_parts(&object, usize(1)))
            .unwrap();
    TextRequest request{.text = text, .wrap = TextWrap::None, .inline_objects = objects};
    auto base = service.layout(request).unwrap();
    request.character_spacing = 3;
    auto spaced = service.layout(request).unwrap();
    EXPECT_TRUE(near(spaced.logical_bounds().width, base.logical_bounds().width + 6));
    EXPECT_TRUE(
        near(spaced.inline_boxes()[usize()].logical.x, base.inline_boxes()[usize()].logical.x + 3));
    EXPECT_EQ(spaced.inline_boxes()[usize()].logical.width, Scalar(13));
    EXPECT_TRUE(near(spaced.glyphs()[usize(1)].position.x, base.glyphs()[usize(1)].position.x + 6));
    EXPECT_TRUE(near(spaced.caret(4).unwrap().bounds.x, spaced.glyphs()[usize(1)].position.x));
    EXPECT_EQ(spaced.caret(5).unwrap_err(), TextError::InvalidIndex);
    auto boxes = spaced.range_boxes({0, 6}).unwrap();
    ASSERT_EQ(boxes.len(), usize(1));
    EXPECT_TRUE(near(boxes[usize()].bounds.width, spaced.logical_bounds().width));
    auto combining = service.layout({.text = "e\u0301A"_str, .character_spacing = 2}).unwrap();
    ASSERT_EQ(combining.glyphs().len(), usize(2));
    EXPECT_EQ(combining.glyphs()[usize()].byte_end, 3u);
    EXPECT_EQ(combining.caret(2).unwrap_err(), TextError::InvalidIndex);
    EXPECT_TRUE(combining.caret(3).is_ok());
}

TEST(CharacterSpacing, EllipsisFitsIncludingInternalSpacingAndNoTrailingGap) {
    auto service = fixed_service();
    auto digit = service.layout({.text = "0"_str}).unwrap().logical_bounds().width;
    auto dot = service.layout({.text = "."_str}).unwrap().logical_bounds().width;
    Scalar gap = 2, width = 2 * digit + 3 * dot + 4 * gap;
    auto layout = service
                      .layout({.text = "00000000000000000000"_str,
                               .width = Some(width),
                               .max_lines = 1,
                               .overflow = TextOverflow::ThreeDots,
                               .character_spacing = gap})
                      .unwrap();
    EXPECT_EQ(layout.hidden_range(), Some(TextRange{2, 20}));
    ASSERT_EQ(layout.glyphs().len(), usize(5));
    EXPECT_TRUE(near(layout.logical_bounds().width, width));
    EXPECT_EQ(layout.glyphs()[usize(4)].advance, dot);
    EXPECT_EQ(layout.glyphs()[usize(3)].advance, dot + gap);
    EXPECT_TRUE(layout.glyphs()[usize(4)].synthetic);
    auto boxes = layout.range_boxes({0, 20}).unwrap();
    ASSERT_EQ(boxes.len(), usize(1));
    EXPECT_TRUE(near(boxes[usize()].bounds.width, 2 * (digit + gap)));
}

TEST(CharacterSpacing, InvalidValuesAndNonmonotoneAdvancesAreRejected) {
    auto service = fixed_service();
    const Scalar invalid[]{__builtin_nan(""), __builtin_inf(), -__builtin_inf()};
    for (auto value : invalid) {
        EXPECT_EQ(service.layout({.text = "AA"_str, .character_spacing = value}).unwrap_err(),
                  TextError::InvalidValue);
        TextFormat format;
        format.character_spacing = value;
        EXPECT_FALSE(format.valid());
    }
    EXPECT_EQ(service.layout({.text = "AA"_str, .character_spacing = 1048577}).unwrap_err(),
              TextError::Limit);
    EXPECT_EQ(service.layout({.text = "AA"_str, .character_spacing = -100}).unwrap_err(),
              TextError::Unsupported);
    EXPECT_TRUE(service.layout({.text = "A"_str, .character_spacing = -100}).is_ok());
    auto empty = service.layout({.text = ""_str, .character_spacing = 5}).unwrap();
    EXPECT_EQ(empty.logical_bounds().width, Scalar(0));
    EXPECT_TRUE(empty.caret(0).is_ok());
}

TEST(LineHeight, AlignmentDistributesLeadingAroundTheNaturalLine) {
    auto service = fixed_service();
    TextRequest request{.text = "A"_str};
    auto natural = service.layout(request).unwrap();
    const auto &natural_line = natural.lines()[usize()];
    constexpr Scalar leading = 10;
    request.line_height = Some(natural_line.logical.height + leading);
    const TextLineHeightAlignment alignments[]{TextLineHeightAlignment::Top,
                                               TextLineHeightAlignment::Center,
                                               TextLineHeightAlignment::Bottom};
    const Scalar offsets[]{0, leading / 2, leading};
    for (Index i{}; i < 3; ++i) {
        request.line_height_alignment = alignments[i];
        auto layout = service.layout(request).unwrap();
        const auto &line = layout.lines()[usize()];
        EXPECT_EQ(layout.line_height(), request.line_height);
        EXPECT_EQ(layout.line_height_alignment(), alignments[i]);
        EXPECT_EQ(line.logical.height, *request.line_height);
        EXPECT_EQ(layout.logical_bounds(), line.logical);
        EXPECT_EQ(line.baseline, natural_line.baseline + offsets[i]);
        EXPECT_EQ(line.ascent, natural_line.ascent);
        EXPECT_EQ(line.descent, natural_line.descent);
        EXPECT_EQ(layout.glyphs()[usize()].position.y, line.baseline);
        EXPECT_TRUE(
            near(layout.typographic_bounds().y, natural.typographic_bounds().y + offsets[i]));
        EXPECT_TRUE(near(layout.ink_bounds().y, natural.ink_bounds().y + offsets[i]));
        EXPECT_EQ(layout.caret(0).unwrap().bounds.height, line.logical.height);
        auto boxes = layout.range_boxes({0, 1}).unwrap();
        ASSERT_EQ(boxes.len(), usize(1));
        EXPECT_EQ(boxes[usize()].baseline, line.baseline);
        EXPECT_EQ(boxes[usize()].bounds, line.logical);
        EXPECT_TRUE(layout.hit({0, line.logical.height - 1}).unwrap().inside);
    }
}

TEST(LineHeight, HardAndSoftBreaksKeepEveryLineBox) {
    auto service = fixed_service();
    auto natural = service.layout({.text = "A"_str}).unwrap();
    const auto height = natural.logical_bounds().height + 10;
    constexpr Scalar gap = 3;
    TextRequest request{.text = "AAA\n\nA"_str,
                        .width = Some(natural.logical_bounds().width * 1.5),
                        .line_spacing = gap,
                        .line_height = Some(Scalar(height))};
    auto layout = service.layout(request).unwrap();
    ASSERT_EQ(layout.lines().len(), usize(5));
    EXPECT_EQ(layout.lines()[usize(3)].logical.width, Scalar(0));
    for (Index i{}; i < 5; ++i) {
        const auto &line = layout.lines()[usize(i)];
        EXPECT_EQ(line.logical.y, i * (height + gap));
        EXPECT_EQ(line.logical.height, height);
        EXPECT_EQ(line.baseline, line.logical.y + natural.baseline() + 5);
        const auto caret = layout.caret(line.byte_start).unwrap();
        EXPECT_EQ(caret.bounds.y, line.logical.y);
        EXPECT_EQ(caret.bounds.height, height);
    }
    EXPECT_EQ(layout.logical_bounds().height, 5 * height + 4 * gap);

    request.text = ""_str;
    auto empty = service.layout(request).unwrap();
    ASSERT_EQ(empty.lines().len(), usize(1));
    EXPECT_EQ(empty.logical_bounds().height, height);
    EXPECT_EQ(empty.caret(0).unwrap().bounds.height, height);
}

TEST(LineHeight, TallInlineObjectExpandsItsLineAndKeepsItsBaseline) {
    auto service = fixed_service();
    auto font = service.layout({.text = "A"_str}).unwrap();
    const auto native_height = font.logical_bounds().height;
    const auto object_ascent = native_height + 20;
    const TextInlineObject object{
        {1, 4}, 10, object_ascent, 2, {0, -object_ascent, 10, object_ascent + 2}};
    TextRequest request{.text = "A\uFFFCA\nA"_str};
    request.inline_objects =
        TextInlineObjects::create(request.text,
                                  slice<TextInlineObject>::from_raw_parts(&object, usize(1)))
            .unwrap();
    auto natural = service.layout(request).unwrap();
    request.line_height = Some(native_height + 10);
    auto layout = service.layout(request).unwrap();
    ASSERT_EQ(layout.lines().len(), usize(2));
    ASSERT_EQ(layout.inline_boxes().len(), usize(1));
    const auto &first = layout.lines()[usize()];
    EXPECT_EQ(first.logical, natural.lines()[usize()].logical);
    EXPECT_EQ(first.baseline, natural.baseline());
    EXPECT_EQ(layout.inline_boxes()[usize()].ink, natural.inline_boxes()[usize()].ink);
    EXPECT_EQ(layout.lines()[usize(1)].logical.height, *request.line_height);
    EXPECT_EQ(layout.lines()[usize(1)].baseline, first.logical.height + font.baseline() + 5);

    request.line_height = Some(first.logical.height + 10);
    auto expanded = service.layout(request).unwrap();
    EXPECT_EQ(expanded.inline_boxes()[usize()].logical.height, *request.line_height);
    EXPECT_EQ(expanded.inline_boxes()[usize()].ink.y, layout.inline_boxes()[usize()].ink.y + 5);
}

TEST(LineHeight, ExplicitLineBoxControlsAdvanceAndAutoSize) {
    auto collection = FontCollection::create({.system_fonts = false}).unwrap();
    auto bytes = font_data("DejaVuSans.ttf"_str);
    auto source =
        collection.register_font(bytes.as_slice(), 0, Some(FontMetrics{.75, .25, .75})).unwrap();
    auto service = SystemTextService(collection);
    TextRequest request{.text = "A\nA"_str,
                        .size = 16,
                        .source = Some(source),
                        .line_advance = TextLineAdvance::FontHeight};
    auto native = service.layout(request).unwrap();
    EXPECT_TRUE(native.line_height().is_none());
    EXPECT_EQ(native.lines()[usize()].logical.height, 16.);
    EXPECT_EQ(native.lines()[usize(1)].logical.y, 12.);
    request.line_height = Some(Scalar(12));
    auto minimum = service.layout(request).unwrap();
    EXPECT_EQ(minimum.lines()[usize()].logical.height, 16.);
    EXPECT_EQ(minimum.lines()[usize(1)].logical.y, 16.);
    EXPECT_EQ(minimum.baseline(), native.baseline());

    request.height = Some(Scalar(42));
    request.auto_size = Some(TextAutoSize{12, 24, 1});
    request.line_height = Some(Scalar(21));
    auto fitted = service.layout(request).unwrap();
    EXPECT_EQ(fitted.font_size(), Some(Scalar(21)));
    EXPECT_EQ(fitted.logical_bounds().height, 42.);
    request.height = Some(Scalar(41));
    auto too_short = service.layout(request).unwrap();
    EXPECT_EQ(too_short.font_size(), Some(Scalar(12)));
    EXPECT_EQ(too_short.logical_bounds().height, 42.);
}

TEST(LineHeight, BuilderAndValidation) {
    auto service = fixed_service();
    TextFormatBuilder builder;
    auto centered = builder.line_height(20).build();
    EXPECT_EQ(centered.line_height, Some(Scalar(20)));
    EXPECT_EQ(centered.line_height_alignment, TextLineHeightAlignment::Center);
    auto bottom = TextFormatBuilder{}
                      .line_height(Some(Scalar(24)))
                      .line_height_alignment(TextLineHeightAlignment::Bottom)
                      .build();
    EXPECT_EQ(bottom.line_height, Some(Scalar(24)));
    EXPECT_EQ(bottom.line_height_alignment, TextLineHeightAlignment::Bottom);
    EXPECT_TRUE(builder.line_height(None<Scalar>()).build().line_height.is_none());

    const Scalar invalid[]{-1, __builtin_inf(), __builtin_nan("")};
    for (auto height : invalid) {
        EXPECT_FALSE(TextFormatBuilder{}.line_height(height).build().valid());
        EXPECT_EQ(service.layout({.line_height = Some(Scalar(height))}).unwrap_err(),
                  TextError::InvalidValue);
    }
    EXPECT_EQ(service.layout({.line_height = Some(Scalar(1048577))}).unwrap_err(),
              TextError::Limit);
    EXPECT_EQ(service.layout({.line_height_alignment = TextLineHeightAlignment(99)}).unwrap_err(),
              TextError::InvalidValue);
}
} // namespace
