#include <rstd/test/gtest.hpp>

import vectext;
import vectext.tests;
import rstd.test;
using namespace vectext::tests;
using namespace rstd::prelude;
using namespace rstd::literals;
using namespace vectext;
TEST(VectextLayout, CodepointsAndAffinity) {
    auto service = fixed_service();
    auto combined = service.layout({.text = "a\u0301b"_str, .width = Some(0.0)}).unwrap();
    EXPECT_EQ(combined.glyphs().len(), usize(2));
    EXPECT_TRUE(combined.caret(1).is_ok());
    EXPECT_EQ(combined.caret(2).unwrap_err(), TextError::InvalidIndex);
    const auto &line = combined.lines()[usize()];
    EXPECT_EQ(line.byte_end, 3u);
    auto up = combined.caret(line.byte_end, TextAffinity::Upstream).unwrap().bounds;
    auto down = combined.caret(line.byte_end).unwrap().bounds;
    EXPECT_TRUE(up.y < down.y);
    auto hit = combined.hit({up.x, up.y + 1}).unwrap();
    EXPECT_EQ(hit.byte_index, line.byte_end);
    EXPECT_EQ(hit.affinity, TextAffinity::Upstream);
    auto plain = service.layout({.text = "ffi"_str}).unwrap();
    EXPECT_EQ(plain.glyphs().len(), usize(1));
    for (Index i = 0; i <= 3; ++i)
        EXPECT_TRUE(plain.caret(i).is_ok());
    auto broken = service.layout({.text = "ffi"_str, .width = Some(1.0)}).unwrap();
    EXPECT_EQ(broken.lines().len(), usize(1));
    EXPECT_EQ(broken.lines()[usize()].byte_end, 3u);
}
TEST(VectextLayout, ExplicitBreaksAndTabs) {
    auto service = fixed_service();
    auto lines = service.layout({.text = "a\r\nb\rc\n"_str}).unwrap();
    EXPECT_EQ(lines.lines().len(), usize(4));
    EXPECT_EQ(lines.lines()[usize(1)].byte_start, 3u);
    EXPECT_EQ(lines.lines()[usize(3)].byte_start, 7u);
    for (Index i = 0; i <= 7; ++i)
        EXPECT_TRUE(lines.caret(i).is_ok());
    auto spaces = service.layout({.text = "        "_str}).unwrap();
    auto tabs = service.layout({.text = "a\tb"_str}).unwrap();
    EXPECT_EQ(tabs.missing_glyphs(), 0u);
    EXPECT_EQ(tabs.glyphs()[usize(2)].position.x, spaces.logical_bounds().width);
    EXPECT_FALSE(tabs.glyphs()[usize(1)].drawable);
}

TEST(VectextLayout, UnicodeMandatoryAndChineseBreaks) {
    auto service = fixed_service();
    auto mandatory = service.layout({.text = "a\u2028b\u0085c\u2029d\vE\fF"_str}).unwrap();
    const Index starts[]{0, 4, 7, 11, 13, 15};
    ASSERT_EQ(mandatory.lines().len(), usize(6));
    for (Index line{}; line < 6; ++line) {
        EXPECT_EQ(mandatory.lines()[usize(line)].byte_start, starts[line]);
        EXPECT_TRUE(mandatory.caret(starts[line]).is_ok());
    }
    EXPECT_EQ(mandatory.glyphs().len(), usize(6));
    EXPECT_EQ(mandatory.caret(6).unwrap_err(), TextError::InvalidIndex);

    auto width = service.layout({.text = "中文"_str}).unwrap().logical_bounds().width;
    TextRequest request{.text = "中文，中文"_str, .width = Some(width), .wrap = TextWrap::Word};
    auto chinese = service.layout(request).unwrap();
    ASSERT_EQ(chinese.lines().len(), usize(3));
    EXPECT_EQ(chinese.lines()[usize()].byte_end, 3u);
    EXPECT_EQ(chinese.lines()[usize(1)].byte_end, 9u);
    EXPECT_FALSE(chinese.emergency_wrap());
    request.line_breaks = TextLineBreaks::create(request.text, {}).unwrap();
    auto overridden = service.layout(request).unwrap();
    EXPECT_EQ(overridden.lines().len(), usize(1));
    EXPECT_EQ(overridden.line_breaks(), request.line_breaks);

    const auto mixed = "中AV文"_str;
    auto latin = service.layout({.text = "AV"_str}).unwrap().logical_bounds().width;
    auto ideograph = service.layout({.text = "中"_str}).unwrap().logical_bounds().width;
    auto wrapped = service
                       .layout({.text = mixed,
                                .width = Some(Scalar(rstd::cmp::max(latin, ideograph))),
                                .wrap = TextWrap::Word})
                       .unwrap();
    ASSERT_EQ(wrapped.lines().len(), usize(3));
    EXPECT_EQ(wrapped.lines()[usize(1)].byte_start, 3u);
    EXPECT_EQ(wrapped.lines()[usize(1)].byte_end, 5u);
}

TEST(VectextLayout, GraphemesStayTogetherDuringWrapAndEllipsis) {
    auto service = fixed_service();
    for (const auto text : {"a\u0301b"_str, "👩‍💻b"_str, "中\uFE0Fb"_str}) {
        const auto boundaries = TextBoundaries::create(text).unwrap();
        auto layout =
            service.layout({.text = text, .width = Some(0.0), .boundaries = &boundaries}).unwrap();
        ASSERT_EQ(layout.lines().len(), usize(2));
        EXPECT_EQ(layout.boundaries().identity(), boundaries.identity());
        EXPECT_EQ(layout.lines()[usize()].byte_end, boundaries.graphemes()[usize(1)]);
        EXPECT_EQ(layout.lines()[usize(1)].byte_start, boundaries.graphemes()[usize(1)]);
    }

    const auto text = "a\u0301b"_str;
    const Index inside = 1;
    auto breaks =
        TextLineBreaks::create(text, slice<Index>::from_raw_parts(&inside, usize(1))).unwrap();
    auto explicit_breaks =
        service
            .layout(
                {.text = text, .width = Some(0.0), .wrap = TextWrap::Word, .line_breaks = breaks})
            .unwrap();
    EXPECT_EQ(explicit_breaks.lines().len(), usize(1));
    EXPECT_EQ(explicit_breaks.line_breaks(), breaks);

    constexpr Scalar spacing = 2;
    auto width = service.layout({.text = "中…"_str, .character_spacing = spacing})
                     .unwrap()
                     .logical_bounds()
                     .width;
    auto ellipsis = service
                        .layout({.text = "中\uFE0Fb\nc"_str,
                                 .width = Some(width),
                                 .wrap = TextWrap::None,
                                 .max_lines = 1,
                                 .overflow = TextOverflow::Ellipsis,
                                 .character_spacing = spacing})
                        .unwrap();
    ASSERT_TRUE(ellipsis.hidden_range().is_some());
    EXPECT_EQ(ellipsis.hidden_range()->start, 0u);
    EXPECT_EQ(ellipsis.glyphs().len(), usize(1));
}
TEST(VectextLayout, AlignmentAndDirection) {
    auto service = fixed_service();
    auto center = service
                      .layout({.text = "abc\nx"_str,
                               .width = Some(100.0),
                               .alignment = TextAlignment::Center,
                               .line_spacing = 4})
                      .unwrap();
    EXPECT_TRUE(center.lines()[usize(1)].logical.x > center.lines()[usize()].logical.x);
    EXPECT_EQ(center.lines()[usize(1)].logical.y, center.lines()[usize()].logical.height + 4);
    auto gap =
        center.hit({center.lines()[usize()].logical.x, center.lines()[usize()].logical.height + 1})
            .unwrap();
    EXPECT_EQ(gap.byte_index, 0u);
    EXPECT_FALSE(gap.inside);
    EXPECT_EQ(
        service.layout({.text = "abc"_str, .direction = TextDirection::RightToLeft}).unwrap_err(),
        TextError::Unsupported);
    auto left =
        service.layout({.text = "abc"_str, .direction = TextDirection::LeftToRight}).unwrap();
    auto automatic = service.layout({.text = "abc"_str}).unwrap();
    EXPECT_EQ(left.logical_bounds(), automatic.logical_bounds());
    auto natural = service.layout({.text = "a"_str, .width = Some(100.0)}).unwrap();
    auto left_box =
        service.layout({.text = "a"_str, .width = Some(100.0), .alignment = TextAlignment::Left})
            .unwrap();
    EXPECT_TRUE(natural.logical_bounds().width < 100);
    EXPECT_EQ(left_box.logical_bounds().width, 100.0);
    auto end =
        service.layout({.text = "a\n"_str, .width = Some(100.0), .alignment = TextAlignment::End})
            .unwrap();
    EXPECT_EQ(end.caret(2).unwrap().bounds.x, 100.0);
}
TEST(VectextLayout, LimitedBreakRules) {
    auto service = fixed_service();
    auto word =
        service.layout({.text = "abcdefghij"_str, .width = Some(20.0), .wrap = TextWrap::Word})
            .unwrap();
    EXPECT_EQ(word.lines().len(), usize(1));
    EXPECT_TRUE(word.logical_bounds().width > 20);
    auto characters = service.layout({.text = "中文中文"_str, .width = Some(20.0)}).unwrap();
    EXPECT_EQ(characters.lines().len(), usize(4));
    auto hyphen =
        service.layout({.text = "a-bbbb"_str, .width = Some(24.0), .wrap = TextWrap::Word})
            .unwrap();
    EXPECT_EQ(hyphen.lines().len(), usize(2));
    EXPECT_EQ(hyphen.lines()[usize()].byte_end, 2u);
    auto zero = service.layout({.text = "abc"_str, .width = Some(0.0)}).unwrap();
    EXPECT_EQ(zero.lines().len(), usize(3));
}

TEST(VectextLayout, CharacterWrapUsesTheLastFittingClusterInsteadOfTheLastWordBreak) {
    auto service = fixed_service();
    const auto width =
        service.layout({.text = "a-b"_str, .wrap = TextWrap::None}).unwrap().logical_bounds().width;
    TextRequest request{.text = "a-bbb"_str, .width = Some(width + .1)};
    const Index preferred = 2;
    request.line_breaks =
        TextLineBreaks::create(request.text, slice<Index>::from_raw_parts(&preferred, usize(1)))
            .unwrap();
    auto word = service.layout(request).unwrap();
    EXPECT_EQ(word.lines()[usize()].byte_end, 2u);

    request.wrap = TextWrap::Character;
    auto characters = service.layout(request).unwrap();
    EXPECT_EQ(characters.text(), request.text);
    ASSERT_EQ(characters.lines().len(), usize(2));
    EXPECT_EQ(characters.lines()[usize()].byte_end, 3u);
    EXPECT_EQ(characters.lines()[usize(1)].byte_start, 3u);
    EXPECT_FALSE(characters.emergency_wrap());

    for (const auto text : {"a\u0301b"_str, "👩‍💻b"_str, "中\uFE0Fb"_str}) {
        const auto boundaries = TextBoundaries::create(text).unwrap();
        const auto laid_out =
            service.layout({.text = text, .width = Some(0.0), .wrap = TextWrap::Character})
                .unwrap();
        ASSERT_EQ(laid_out.lines().len(), usize(2));
        EXPECT_EQ(laid_out.lines()[usize()].byte_end, boundaries.graphemes()[usize(1)]);
        EXPECT_EQ(laid_out.lines()[usize(1)].byte_start, boundaries.graphemes()[usize(1)]);
        EXPECT_FALSE(laid_out.emergency_wrap());
    }
}

TEST(VectextLayout, LimitsAndLongParagraph) {
    TextLimits limits;
    limits.text_bytes = 8;
    auto collection = FontCollection::create({.system_fonts = false, .limits = limits}).unwrap();
    auto bytes = font_data("DejaVuSans.ttf"_str);
    collection.add_font(bytes.as_slice()).unwrap();
    SystemTextService limited(collection);
    EXPECT_EQ(limited.layout({.text = "123456789"_str}).unwrap_err(), TextError::Limit);
    auto service = fixed_service();
    String text;
    for (unsigned i = 0; i < 2000; ++i)
        text.push_str("abc "_str);
    auto layout = service.layout({.text = text.as_str(), .width = Some(24.0)}).unwrap();
    EXPECT_TRUE(layout.lines().len() > usize(1000));
    EXPECT_EQ(layout.glyphs().len(), usize(8000));
    EXPECT_TRUE(layout.caret(8000).is_ok());
    auto &g = layout.glyphs()[usize()];
    EXPECT_EQ(layout.fonts()[usize(g.font)].rasterize(0xffffffff, 1).unwrap_err(),
              TextError::InvalidIndex);
}
TEST(VectextLayout, QueryRoundTrip) {
    auto service = fixed_service();
    const ref<str> pieces[]{"a"_str, "中"_str, "ffi"_str, " "_str, "\t"_str, "\n"_str, "(x)"_str};
    unsigned random = 17;
    for (unsigned sample = 0; sample < 40; ++sample) {
        String text;
        for (unsigned i = 0; i < 20; ++i) {
            random = random * 1664525 + 1013904223;
            text.push_str(pieces[(random >> 16) % 7]);
        }
        auto result = service.layout({.text = text.as_str(), .width = Some(double(sample % 60))});
        ASSERT_TRUE(result.is_ok());
        auto layout = rstd::move(result).unwrap();
        for (auto &line : layout.lines()) {
            auto hit = layout
                           .hit({line.logical.x + line.logical.width / 2,
                                 line.logical.y + line.logical.height / 2})
                           .unwrap();
            auto caret = layout.caret(hit.byte_index, hit.affinity);
            EXPECT_TRUE(caret.is_ok());
            EXPECT_EQ(caret.unwrap().bounds.y, line.logical.y);
        }
    }
}
TEST(VectextLayout, CompatibilityOptions) {
    auto service = fixed_service();
    auto plain = service.layout({.text = "ab"_str}).unwrap();
    auto tab = service.layout({.text = "a\tb"_str, .tabs = TextTabs::Ignore}).unwrap();
    EXPECT_EQ(plain.logical_bounds(), tab.logical_bounds());
    auto centered =
        service.layout({.text = "abc\nx"_str, .alignment = TextAlignment::Center}).unwrap();
    auto &last = centered.lines()[usize(1)];
    EXPECT_EQ(last.logical.x, (centered.logical_bounds().width - last.logical.width) / 2);
    EXPECT_EQ(centered.caret(4).unwrap().bounds.x, last.logical.x);
    auto width = service.layout({.text = "a "_str}).unwrap().logical_bounds().width;
    auto trimmed =
        service
            .layout(
                {.text = "a   b"_str, .width = Some(width), .whitespace = TextWhitespace::TrimWrap})
            .unwrap();
    EXPECT_EQ(trimmed.lines().len(), usize(2));
    EXPECT_EQ(trimmed.glyphs().len(), usize(2));
    for (Index i = 0; i <= 5; ++i)
        EXPECT_TRUE(trimmed.caret(i).is_ok());
    const rstd::byte input[]{rstd::byte('A'), rstd::byte(0xff), rstd::byte(0xc2), rstd::byte('B'),
                             rstd::byte(0xe2)};
    auto bytes = slice<u8>::from_raw_parts(input, usize(5));
    EXPECT_EQ(service.layout({.bytes = Some(bytes)}).unwrap_err(), TextError::InvalidUtf8);
    auto replaced =
        service.layout({.bytes = Some(bytes), .invalid_text = InvalidText::Replace}).unwrap();
    EXPECT_TRUE(replaced.text() == "A\ufffd\ufffdB\ufffd"_str);
    EXPECT_EQ(replaced.glyphs().len(), usize(5));
}
TEST(VectextLayout, VisibleAndSyntheticOverflow) {
    auto service = fixed_service();
    auto clipped = service.layout({.text = "abc\ndef"_str, .max_lines = 1}).unwrap();
    EXPECT_EQ(clipped.lines().len(), usize(1));
    EXPECT_EQ(clipped.hidden_range()->start, 3u);
    EXPECT_EQ(clipped.caret(7).unwrap().bounds, clipped.caret(3).unwrap().bounds);
    auto dots = service
                    .layout({.text = "ab\ncd"_str,
                             .width = Some(0.0),
                             .max_lines = 1,
                             .overflow = TextOverflow::ThreeDots})
                    .unwrap();
    EXPECT_EQ(dots.glyphs().len(), usize(3));
    EXPECT_EQ(dots.hidden_range()->start, 0u);
    EXPECT_TRUE(dots.logical_bounds().width > 0);
    for (auto &glyph : dots.glyphs()) {
        EXPECT_TRUE(glyph.synthetic);
        EXPECT_EQ(glyph.byte_start, glyph.byte_end);
    }
    for (Index i = 0; i <= 5; ++i)
        EXPECT_TRUE(dots.caret(i).is_ok());
    auto hit = dots.hit({dots.logical_bounds().width, 1}).unwrap();
    EXPECT_EQ(hit.byte_index, 0u);
    EXPECT_EQ(service.layout({.text = ""_str, .max_lines = 1, .overflow = TextOverflow::ThreeDots})
                  .unwrap()
                  .glyphs()
                  .len(),
              usize());
    auto empty =
        service.layout({.text = "\na"_str, .max_lines = 1, .overflow = TextOverflow::ThreeDots})
            .unwrap();
    EXPECT_EQ(empty.glyphs().len(), usize(3));
}
