#include <rstd/test/gtest.hpp>
import vectext.math;
import lilatexto;
import rstd.test;

using namespace rstd::prelude;
using namespace rstd::literals;
using namespace vectext;

TEST(VectextMath, NativeLayout) {
    SystemTextService service;
    const auto measure = [&](TextRequest req) { return service.layout(rstd::move(req)).ok(); };
    auto shape = math::Shape::from_ref(measure).as_ref();
    for (
        auto source :
        {R"(\alpha = \frac{4.5\ln(elevation+1)+2}{100})"_str,
         R"(\exp\left(-\frac{(x-\mu)^2}{2\sigma^2}\right))"_str,
         R"(\begin{bmatrix}a & b \\ c & d\end{bmatrix})"_str, R"(\sum_{i=1}^{n} i^2)"_str,
         R"(\left(\frac{\displaystyle\sum_{i=1}^n x_i^2}{\sqrt{\displaystyle\sum_{i=1}^n y_i^2}}\right))"_str,
         R"(\begin{aligned}y &= ax+b\\z &= cy\end{aligned})"_str,
         R"(\sqrt[3]{x_i^2}+\int_0^1\hat{y})"_str, R"(\text{area}=\pi r^2)"_str}) {
        auto tree = lilatexto::parse(source);
        ASSERT_TRUE(tree.is_some());
        auto laid = math::layout(*tree, {.display = true}, shape);
        ASSERT_TRUE(laid.is_some());
        EXPECT_TRUE(laid->width > 0 && laid->ascent > 0 && laid->descent >= 0);
        EXPECT_FALSE(laid->runs.is_empty());
        for (const auto &run : laid->runs) {
            const auto ink = run.text.ink_bounds();
            EXPECT_TRUE(run.origin.y + ink.y * run.scale_y >= -.01);
            EXPECT_TRUE(run.origin.y + (ink.y + ink.height) * run.scale_y <=
                        laid->ascent + laid->descent + .01);
        }
    }
    auto frac = lilatexto::parse("\\frac{1}{2}"_str).unwrap();
    auto result = math::layout(frac, {}, shape).unwrap();
    ASSERT_EQ(result.rules.len(), usize(1));
    ASSERT_EQ(result.runs.len(), usize(2));
    auto line = result.rules[usize()];
    auto &a = result.runs[usize()];
    auto &b = result.runs[usize(1)];
    EXPECT_TRUE(a.origin.y + a.text.ink_bounds().y + a.text.ink_bounds().height < line.y);
    EXPECT_TRUE(b.origin.y + b.text.ink_bounds().y > line.y + line.height);
}

TEST(VectextMath, InvalidTreeAndMissingFont) {
    lilatexto::Expression tree;
    lilatexto::Node row{lilatexto::Kind::Row};
    row.children.push(0u);
    tree.root = tree.add(rstd::move(row));
    const auto unavailable = [](TextRequest) -> Option<TextLayout> { return None(); };
    auto shape = math::Shape::from_ref(unavailable).as_ref();
    EXPECT_FALSE(math::layout(tree, {}, shape).is_some());
    auto valid = lilatexto::parse("a+b"_str).unwrap();
    EXPECT_FALSE(math::layout(valid, {}, shape).is_some());
}

TEST(VectextMath, DisplayOperatorUsesAvailableFontVariant) {
    SystemTextService service;
    const auto measure = [&](TextRequest req) { return service.layout(rstd::move(req)).ok(); };
    auto shape = math::Shape::from_ref(measure).as_ref();
    auto tree = lilatexto::parse("\\sum"_str).unwrap();
    auto small = math::layout(tree, {}, shape).unwrap();
    auto large = math::layout(tree, {.display = true}, shape).unwrap();
    EXPECT_TRUE(large.ascent + large.descent >= small.ascent + small.descent);
    const auto &run = small.runs[usize()].text;
    const auto &glyph = run.glyphs()[usize()];
    const auto &font = run.fonts()[usize(glyph.font)];
    if (auto metrics = font.math_metrics(true)) {
        const auto target = rstd::cmp::max(16. * 1.15, metrics->operator_height);
        if (auto alternate = font.vertical_math_variant(glyph.glyph, target);
            alternate && run.ink_bounds().height < target)
            EXPECT_EQ(large.runs[usize()].text.glyphs()[usize()].glyph, alternate->glyph);
    }
}
