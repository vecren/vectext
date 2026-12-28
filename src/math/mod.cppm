export module vectext.math;
export import vectext;
export import lilatexto.expression;
import rstd;
using namespace rstd::prelude;
using namespace rstd::literals;

export namespace vectext::math {
struct Run {
    TextLayout text;
    Point origin;
    Scalar scale_y{1};
};
struct Layout {
    Scalar width{}, ascent{}, descent{};
    Vec<Run> runs;
    Vec<Rect> rules;
};
using Shape = dyn<rstd::Fn<Option<TextLayout>(TextRequest)>>;
struct Style {
    Scalar size{16};
    bool display{};
    ref<str> family{"STIX Two Math"_str};
};
auto layout(const lilatexto::Expression &expression, Style style, ref<Shape> shape)
    -> Option<Layout>;
} // namespace vectext::math
