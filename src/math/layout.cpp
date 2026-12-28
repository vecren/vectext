module vectext.math;
import rstd;
using namespace rstd::prelude;
using namespace rstd::literals;
using rstd::cmp::max;
using rstd::cmp::min;

namespace vectext::math {
using lilatexto::ColumnAlignment;
using lilatexto::Expression;
using lilatexto::Kind;
using lilatexto::max_bytes;
using lilatexto::max_depth;
using lilatexto::max_nodes;
using lilatexto::Node;
using lilatexto::Variant;
namespace {
struct Format {
    Scalar em;
    bool display;
    unsigned level{};
};

// All intermediate positions are baseline relative. Only the final result uses a top-left origin.
void place(Layout &box, Layout child, Scalar x, Scalar y) {
    box.width = max(box.width, x + child.width);
    box.ascent = max(box.ascent, child.ascent - y);
    box.descent = max(box.descent, child.descent + y);
    for (auto &run : child.runs) {
        run.origin.x += x;
        run.origin.y += y;
        box.runs.push(rstd::move(run));
    }
    for (auto rule : child.rules) {
        rule.x += x;
        rule.y += y;
        box.rules.push(Rect(rule));
    }
}

auto glyphs(ref<str> text, Variant variant) -> String {
    if (variant != Variant::DoubleStruck && variant != Variant::Italic)
        return String::make(text);
    String result;
    for (const auto b : text->as_bytes()) {
        const auto c = b.to_primitive();
        if (c >= 128)
            return String::make(text);
        unsigned value = c;
        if (variant == Variant::Italic) {
            if (c >= 'A' && c <= 'Z')
                value = 0x1d434 + c - 'A';
            if (c >= 'a' && c <= 'z')
                value = c == 'h' ? 0x210e : 0x1d44e + c - 'a';
        } else {
            if (c >= 'A' && c <= 'Z')
                value = 0x1d538 + c - 'A';
            if (c >= 'a' && c <= 'z')
                value = 0x1d552 + c - 'a';
            if (c >= '0' && c <= '9')
                value = 0x1d7d8 + c - '0';
            switch (c) {
            case 'C':
                value = 0x2102;
                break;
            case 'H':
                value = 0x210d;
                break;
            case 'N':
                value = 0x2115;
                break;
            case 'P':
                value = 0x2119;
                break;
            case 'Q':
                value = 0x211a;
                break;
            case 'R':
                value = 0x211d;
                break;
            case 'Z':
                value = 0x2124;
                break;
            }
        }
        result.push(static_cast<char32_t>(value));
    }
    return result;
}

enum class Class { Ordinary, Binary, Relation, Open, Close, Punctuation, Function, Space };
auto category(const Node &n) -> Class {
    if (n.kind == Kind::Space)
        return Class::Space;
    auto t = n.value.as_str();
    if (n.kind == Kind::Function)
        return Class::Function;
    if (n.kind != Kind::Operator)
        return Class::Ordinary;
    if (n.large)
        return Class::Function;
    if (t == "("_str || t == "["_str || t == "{"_str || t == "⟨"_str)
        return Class::Open;
    if (t == ")"_str || t == "]"_str || t == "}"_str || t == "⟩"_str)
        return Class::Close;
    if (t == ","_str || t == ";"_str)
        return Class::Punctuation;
    if (t == "+"_str || t == "−"_str || t == "-"_str || t == "×"_str || t == "÷"_str ||
        t == "±"_str || t == "⋅"_str || t == "∪"_str || t == "∩"_str || t == "∗"_str ||
        t == "⊗"_str || t == "⊕"_str || t == "∧"_str || t == "∨"_str)
        return Class::Binary;
    if (t == "="_str || t == "<"_str || t == ">"_str || t == "≤"_str || t == "≥"_str ||
        t == "≠"_str || t == "≈"_str || t == "∈"_str || t == "∉"_str || t == "≡"_str ||
        t == "→"_str || t == "⇒"_str || t == "⇔"_str || t == "⊆"_str || t == "∝"_str)
        return Class::Relation;
    return Class::Ordinary;
}

auto gap(Class a, Class b) -> Scalar {
    if (a == Class::Open || b == Class::Close || b == Class::Punctuation || a == Class::Space ||
        b == Class::Space)
        return 0;
    if (a == Class::Relation || b == Class::Relation)
        return 5. / 18;
    if (a == Class::Binary || b == Class::Binary)
        return 4. / 18;
    if (a == Class::Punctuation || a == Class::Function || b == Class::Function)
        return 3. / 18;
    return 0;
}

struct OperatorQueries final : TextQueries {
    Rect rect;
    Index end;
    OperatorQueries(Rect rect, Index end) : rect(rect), end(end) {}
    auto hit(Point p) const -> Result<TextHit, TextError> override {
        return Ok(TextHit{p.x < rect.width / 2 ? 0u : end,
                          p.x >= 0 && p.x <= rect.width && p.y >= 0 && p.y <= rect.height});
    }
    auto caret(Index byte) const -> Result<TextCaret, TextError> override {
        if (byte && byte != end)
            return Err(TextError::InvalidIndex);
        return Ok(TextCaret{{byte ? rect.width : 0., 0, 0, rect.height}});
    }
};

auto variant(const TextLayout &initial, Scalar height) -> Option<TextLayout> {
    if (initial.glyphs().len() != usize(1) || initial.ink_bounds().height >= height)
        return None();
    const auto &g = initial.glyphs()[usize()];
    const auto &font = initial.fonts()[usize(g.font)];
    auto alternate = font.vertical_math_variant(g.glyph, height);
    if (!alternate)
        return None();
    auto ink = alternate->ink;
    const auto up = max(0., -ink.y);
    const auto down = max(0., ink.y + ink.height);
    ink.y += up;
    const Rect bounds{0, 0, alternate->advance, up + down};
    const auto bytes = Index(initial.text()->len().to_primitive());
    auto queries = Box<OperatorQueries>::make(bounds, bytes);
    TextLayoutData data{.text = String::make(initial.text()),
                        .logical = bounds,
                        .ink = ink,
                        .baseline = up,
                        .queries = Box<TextQueries>::from_raw(
                            rstd::move(queries).into_raw().template cast<TextQueries>())};
    data.fonts.push(FontInstance(font));
    data.glyphs.push({0, alternate->glyph, 0, bytes, 0, {0, up}, alternate->advance});
    data.lines.push({0, bytes, 0, 1, bounds, ink, up, up, down});
    data.runs.push({0, 0, bytes, 0, 1, 0});
    return TextLayout::create(rstd::move(data)).ok();
}

struct Engine {
    const Expression &expr;
    Style base;
    ref<Shape> shape;
    Option<MathMetrics> normal, display;
    Index visits{}, bytes{};
    bool failed{};

    auto math(Format f) const -> MathMetrics {
        const auto e = f.em;
        const auto g = (f.display ? .19 : .095) * e;
        auto &font = f.display ? display : normal;
        if (!font)
            return {.25 * e, .055 * e, g,       g,      .42 * e, .34 * e,  .72,
                    .55,     .42 * e,  .25 * e, .2 * e, .11 * e, .055 * e, 1.35 * e};
        auto m = *font;
        auto scale = e / base.size;
        m.axis *= scale;
        m.rule = max(.035 * e, m.rule * scale);
        m.numerator_gap *= scale;
        m.denominator_gap *= scale;
        m.numerator_shift *= scale;
        m.denominator_shift *= scale;
        m.superscript_shift *= scale;
        m.subscript_shift *= scale;
        m.script_gap *= scale;
        m.radical_gap *= scale;
        m.radical_rule = max(.035 * e, m.radical_rule * scale);
        m.operator_height *= scale;
        return m;
    }
    auto script(Format f) const -> Format {
        auto m = math(f);
        const auto ratio =
            f.level ? min(.85, max(.45, m.scriptscript_scale)) : min(.9, max(.55, m.script_scale));
        return {base.size * ratio, false, f.level + 1};
    }
    auto measure(ref<str> value, Scalar em, bool bold = false, bool italic = false) const
        -> Option<TextLayout> {
        auto callback = shape;
        return (*callback)(TextRequest{.text = value,
                                       .family = base.family,
                                       .size = em,
                                       .direction = TextDirection::LeftToRight,
                                       .bold = bold,
                                       .italic = italic});
    }
    auto invalid() -> Layout {
        failed = true;
        return {};
    }
    auto token(const Node &n, Format f, Scalar target = 0) -> Layout {
        Layout out;
        if (n.value.is_empty())
            return out;
        if (n.value.len() > usize(max_bytes - bytes))
            return invalid();
        bytes += Index(n.value.len().to_primitive());
        auto text = glyphs(n.value.as_str(), n.variant);
        auto shaped = measure(text.as_str(), f.em, n.variant == Variant::Bold);
        if (!shaped || shaped->missing_glyphs()) {
            if (text.as_str() == n.value.as_str())
                return invalid();
            shaped = measure(n.value.as_str(), f.em, false, n.variant == Variant::Italic);
        }
        if (!shaped || shaped->missing_glyphs() || shaped->lines().len() != usize(1))
            return invalid();
        if (target > 0)
            if (auto alternate = variant(*shaped, target))
                shaped = rstd::move(alternate);
        const auto ink = shaped->ink_bounds();
        const auto start = min(0., ink.x);
        out.width = max(shaped->logical_bounds().width, ink.x + ink.width) - start;
        auto top = shaped->baseline() - ink.y;
        auto bottom = ink.height - top;
        auto y = -shaped->baseline();
        Scalar scale = 1;
        if (target > 0 && ink.height > 0) {
            scale = max(1., target / ink.height);
            top = ink.height * scale / 2 + math(f).axis;
            bottom = ink.height * scale - top;
            y = -top - ink.y * scale;
        }
        out.ascent = max(0., top);
        out.descent = max(0., bottom);
        out.runs.push({rstd::move(shaped).unwrap(), {-start, y}, scale});
        return out;
    }
    auto row(const Node &n, Format f, Index depth) -> Layout {
        Layout out;
        Vec<Layout> children;
        Scalar high{}, low{};
        for (auto id : n.children) {
            const auto &child = expr.nodes[usize(id)];
            if (child.stretchy && child.kind == Kind::Operator)
                children.push(Layout{});
            else {
                auto item = box(id, f, depth + 1);
                if (failed)
                    return {};
                high = max(high, item.ascent);
                low = max(low, item.descent);
                children.push(rstd::move(item));
            }
        }
        auto axis = math(f).axis;
        auto target = max(.9 * f.em, 2 * max(high - axis, low + axis));
        auto prev = Class::Open;
        for (usize i{}; i < children.len(); ++i) {
            auto &child = expr.nodes[usize(n.children[i])];
            if (child.stretchy && child.kind == Kind::Operator)
                children[i] = token(child, f, target);
            auto c = category(child);
            if (c == Class::Binary && (prev == Class::Open || prev == Class::Relation ||
                                       prev == Class::Binary || prev == Class::Punctuation))
                c = Class::Ordinary;
            auto offset = out.width + (f.level ? 0 : gap(prev, c) * f.em);
            if (child.kind == Kind::Space) {
                out.width = max(0., offset + children[i].width);
                continue;
            }
            place(out, rstd::move(children[i]), offset, 0);
            prev = c;
        }
        return out;
    }
    auto fraction(const Node &n, Format f, Index depth) -> Layout {
        auto m = math(f);
        Format smaller = f.display ? Format{f.em, false, f.level} : script(f);
        auto num = box(n.children[usize(0)], smaller, depth + 1);
        auto den = box(n.children[usize(1)], smaller, depth + 1);
        const auto side = .1 * f.em;
        const auto width = max(num.width, den.width) + 2 * side;
        auto up = max(m.numerator_shift, m.axis + m.rule / 2 + m.numerator_gap + num.descent);
        auto down = max(m.denominator_shift, den.ascent + m.denominator_gap + m.rule / 2 - m.axis);
        const auto nx = (width - num.width) / 2, dx = (width - den.width) / 2;
        Layout out{width};
        place(out, rstd::move(num), nx, -up);
        place(out, rstd::move(den), dx, down);
        out.rules.push({0, -m.axis - m.rule / 2, width, m.rule});
        return out;
    }
    auto radical(const Node &n, Format f, Index depth) -> Layout {
        auto body =
            n.kind == Kind::Root ? box(n.children[usize(0)], f, depth + 1) : row(n, f, depth);
        auto m = math(f);
        const auto top = body.ascent + m.radical_gap + m.radical_rule;
        auto sign = token({Kind::Operator, "√"_Str}, f, top + body.descent);
        const auto y = sign.ascent - top;
        Layout out;
        if (n.kind == Kind::Root) {
            auto degree = box(n.children[usize(1)], script(script(f)), depth + 1);
            auto offset = -top * .52 - degree.descent;
            place(out, rstd::move(degree), 0, offset);
        }
        const auto x = max(0., out.width - sign.width * .32);
        const auto start = x + sign.width;
        out.rules.push({start - .07 * f.em, -top, body.width + .12 * f.em, m.radical_rule});
        place(out, rstd::move(sign), x, y);
        place(out, rstd::move(body), start, 0);
        out.width += .05 * f.em;
        return out;
    }
    auto scripts(const Node &n, Format f, Index depth) -> Layout {
        const auto &base_node = expr.nodes[usize(n.children[usize(0)])];
        const bool below = n.kind != Kind::Sup && n.kind != Kind::Over;
        const bool above = n.kind != Kind::Sub && n.kind != Kind::Under;
        const bool stacked = n.kind == Kind::Under || n.kind == Kind::Over ||
                             n.kind == Kind::UnderOver || (base_node.movable_limits && f.display);
        auto body = box(n.children[usize(0)], f, depth + 1);
        Layout sub, sup;
        if (below)
            sub = box(n.children[usize(1)], script(f), depth + 1);
        if (above)
            sup = box(n.children[usize(below ? 2 : 1)], script(f), depth + 1);
        auto m = math(f);
        Layout out;
        if (stacked) {
            const auto w = max(body.width, max(sup.width, sub.width));
            const auto offset = n.kind == Kind::Over ? .04 * f.em : .13 * f.em;
            auto up = body.ascent + offset + sup.descent;
            auto down = body.descent + offset + sub.ascent;
            const auto bx = (w - body.width) / 2, sx = (w - sup.width) / 2,
                       tx = (w - sub.width) / 2;
            place(out, rstd::move(body), bx, 0);
            if (above)
                place(out, rstd::move(sup), sx, -up);
            if (below)
                place(out, rstd::move(sub), tx, down);
        } else {
            auto up = max(m.superscript_shift, body.ascent - .34 * f.em);
            auto down = max(m.subscript_shift, body.descent + .12 * f.em);
            if (above && below) {
                const auto extra = max(0., m.script_gap - (up + down - sub.ascent - sup.descent));
                up += extra / 2;
                down += extra / 2;
            }
            const auto x = body.width + .035 * f.em;
            place(out, rstd::move(body), 0, 0);
            if (above)
                place(out, rstd::move(sup), x, -up);
            if (below)
                place(out, rstd::move(sub), x, down);
            out.width += .035 * f.em;
        }
        return out;
    }

    auto table(const Node &n, Format f, Index depth) -> Layout {
        Vec<Scalar> widths;
        struct Line {
            Vec<Layout> cells;
            Scalar above{}, below{};
        };
        Vec<Line> lines;
        const bool align = n.alignment == ColumnAlignment::Alternating;
        const bool left = n.alignment == ColumnAlignment::Left;
        Scalar height{};
        const auto padding = .35 * f.em;
        for (auto id : n.children) {
            const auto &r = expr.nodes[usize(id)];
            if (r.kind != Kind::TableRow || r.children.is_empty() ||
                r.children.len() > usize(max_nodes))
                return invalid();
            Line line;
            usize col{};
            for (auto cell : r.children) {
                if (cell >= id || expr.nodes[usize(cell)].kind != Kind::Cell)
                    return invalid();
                auto part = box(cell, {f.em, align && f.display, f.level}, depth + 2);
                if (failed)
                    return {};
                if (col == widths.len())
                    widths.push(0.);
                widths[col] = max(widths[col], part.width);
                line.above = max(line.above, part.ascent);
                line.below = max(line.below, part.descent);
                line.cells.push(rstd::move(part));
                ++col;
            }
            height += max(.95 * f.em, line.above + line.below) + padding;
            lines.push(rstd::move(line));
        }
        if (lines.is_empty())
            return invalid();
        height -= padding;
        auto top = -height / 2 - math(f).axis;
        Layout out{0, -top, max(0., height + top)};
        for (auto &line : lines) {
            const auto h = max(.95 * f.em, line.above + line.below);
            auto y = top + (h + line.above - line.below) / 2;
            Scalar x{};
            usize col{};
            for (auto &cell : line.cells) {
                const bool odd = col % usize(2) != usize();
                auto extra = widths[col] - cell.width;
                const auto inset = align ? (odd ? 0. : extra) : left ? 0. : extra / 2;
                place(out, rstd::move(cell), x + inset, y);
                x += widths[col] + ((align && !odd) ? .18 : .95) * f.em;
                ++col;
            }
            top += h + padding;
        }
        return out;
    }

    auto box(Index id, Format f, Index depth) -> Layout {
        if (failed || ++visits > max_nodes || depth > max_depth || usize(id) >= expr.nodes.len())
            return invalid();
        const auto &n = expr.nodes[usize(id)];
        if (n.display)
            f.display = *n.display;
        if (n.children.len() > usize(max_nodes))
            return invalid();
        for (const auto child : n.children)
            if (child >= id)
                return invalid();
        auto count = n.children.len().to_primitive();
        switch (n.kind) {
        case Kind::Identifier:
        case Kind::Number:
        case Kind::Text:
        case Kind::Function:
        case Kind::Operator:
            return token(n, f,
                         n.large && f.display ? max(f.em * 1.15, math(f).operator_height) : 0.);
        case Kind::Row:
        case Kind::Cell:
            return row(n, f, depth);
        case Kind::Space:
            if (!finite(n.space_em))
                return invalid();
            return {f.em * n.space_em};
        case Kind::Fraction:
            return count == 2 ? fraction(n, f, depth) : invalid();
        case Kind::Sqrt:
        case Kind::Root:
            return (n.kind == Kind::Root ? count == 2 : count > 0) ? radical(n, f, depth)
                                                                   : invalid();
        case Kind::Sub:
        case Kind::Sup:
        case Kind::Under:
        case Kind::Over:
            return count == 2 ? scripts(n, f, depth) : invalid();
        case Kind::SubSup:
        case Kind::UnderOver:
            return count == 3 ? scripts(n, f, depth) : invalid();
        case Kind::Table:
            return table(n, f, depth);
        case Kind::TableRow:
            return invalid();
        }
        return invalid();
    }
};
} // namespace

auto layout(const Expression &expression, Style style, ref<Shape> shape) -> Option<Layout> {
    if (expression.nodes.len() > usize(max_nodes) || !finite(style.size) || style.size <= 0 ||
        style.size > 1024)
        return None();
    Engine engine{expression, style, shape};
    if (auto sample = engine.measure("="_str, style.size); sample && !sample->fonts().is_empty()) {
        auto &font = sample->fonts()[usize(0)];
        engine.normal = font.math_metrics(false);
        engine.display = font.math_metrics(true);
    }
    auto out = engine.box(expression.root, {style.size, style.display}, 0);
    if (engine.failed || !finite(out.width) || !finite(out.ascent) || !finite(out.descent) ||
        out.width <= 0 || out.width > 1048576 || out.ascent + out.descent <= 0 ||
        out.ascent + out.descent > 65536)
        return None();
    for (auto &run : out.runs)
        run.origin.y += out.ascent;
    for (auto &line : out.rules)
        line.y += out.ascent;
    return Some(rstd::move(out));
}
} // namespace vectext::math
