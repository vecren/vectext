module;
#include <rstd/macro.hpp>

module vectext:layout.shaping;
#if defined(__wasm32__) && __is_target_os(unknown)
import :font.web;
#else
import :font.state;
import :layout.shaping_font;
#endif
import :layout;
import :types;
import liunicode;

using namespace rstd::prelude;

namespace vectext {
struct Character {
    Index code{}, begin{}, end{}, font{}, glyph{};
    Index object{~Index{}};
    Scalar advance{}, tracking{};
    slice<FontFeature> features;
    Scalar ascent{}, descent{};
    Rect ink;
    bool newline{}, tab{}, missing{}, synthetic{}, soft_break{}, cluster_end{};
    Index source_begin{}, source_end{}, glyph_begin{}, glyph_end{};
    bool reshape_before{}, size_override{};

    auto word_joiner() const -> bool { return code == 0x2060 || code == 0xfeff; }
};

struct LayoutGlyph {
    Index glyph;
    Scalar advance;
    Point offset;
};

struct ShapedText {
    TextBuffer<Character> characters;
    TextBuffer<LayoutGlyph> glyphs;
};

inline void unite(Rect &target, Rect other) {
    if (other.width == 0 || other.height == 0)
        return;
    if (target.width == 0 || target.height == 0) {
        target = other;
        return;
    }
    const auto left = rstd::cmp::min(target.x, other.x);
    const auto top = rstd::cmp::min(target.y, other.y);
    const auto right = rstd::cmp::max(target.x + target.width, other.x + other.width);
    const auto bottom = rstd::cmp::max(target.y + target.height, other.y + other.height);
    target = {left, top, right - left, bottom - top};
}

auto latin_shaping_character(Index cp) -> bool {
    if (cp < 0x80)
        return cp >= 0x20 && cp < 0x7f;
    constexpr u16 latn[]{u16('L'), u16('a'), u16('t'), u16('n')};
    constexpr u16 zinh[]{u16('Z'), u16('i'), u16('n'), u16('h')};
    static const auto latin = liunicode::property(liunicode::PropertyGroup::Script,
                                                  slice<u16>::from_raw_parts(latn, usize(4)))
                                  .unwrap();
    static const auto inherited = liunicode::property(liunicode::PropertyGroup::Script,
                                                      slice<u16>::from_raw_parts(zinh, usize(4)))
                                      .unwrap();
    return latin.contains(cp) || inherited.contains(cp);
}

#if !(defined(__wasm32__) && __is_target_os(unknown))
auto shape_run(ShapedText &output, slice<Character> source, Index start, Index end,
               const TextRequest &request, const Font &font, bool ligatures, Index limit)
    -> Result<bool, TextError> {
    const auto features = source[usize(start)].features;
    const auto begin = source[usize(start)].begin;
    const auto length = source[usize(end - 1)].end - begin;
#if __is_target_environment(android)
    TextBuffer<AndroidShapeCharacter> characters(font.allocator.clone());
    characters.reserve(usize(end - start));
    for (Index i = start; i < end; ++i) {
        const auto &character = source[usize(i)];
        characters.push(
            {character.code, character.begin - begin, character.glyph, character.cluster_end});
    }
    auto shaped = shape_latin(font, characters.as_slice(), request, ligatures, features);
#else
    const auto input = request.text->as_bytes();
    // The endpoints are from the normalized UTF-8 scalars.
    const auto text = rstd::str_::from_utf8_unchecked(
        slice<u8>::from_raw_parts(input.as_raw_ptr() + begin, usize(length)));
    auto shaped = shape_latin(font, text, request, ligatures, features);
#endif
    if (shaped.is_err() && shaped.unwrap_err() == TextError::Unsupported)
        return Ok(false);
    const auto glyphs = rstd_try(rstd::move(shaped));
    if (glyphs.is_empty() || glyphs[usize()].cluster != 0)
        return Ok(false);
    if (output.glyphs.len() + glyphs.len() > usize(limit))
        return Err(TextError::Limit);

    TextBuffer<Character> clusters(font.allocator.clone());
    TextBuffer<LayoutGlyph> placements(font.allocator.clone());
    placements.reserve(glyphs.len());
    auto at = start;
    for (usize first{}; first < glyphs.len();) {
        const auto offset = glyphs[first].cluster;
        auto next = first + usize(1);
        while (next < glyphs.len() && glyphs[next].cluster == offset)
            ++next;
        const auto after = next < glyphs.len() ? glyphs[next].cluster : length;
        if (after <= offset || after > length || source[usize(at)].begin != begin + offset)
            return Ok(false);
        const auto &original = source[usize(at)];
        auto cluster = original;
        cluster.glyph_begin = Index((output.glyphs.len() + placements.len()).to_primitive());
        cluster.advance = 0;
        cluster.ink = {};
        cluster.reshape_before = first != usize() && glyphs[first].unsafe_to_break;
        const auto cluster_start = at;
        while (at < end && source[usize(at)].end <= begin + after)
            ++at;
        if (at == cluster_start || source[usize(at - 1)].end != begin + after ||
            !source[usize(at - 1)].cluster_end)
            return Ok(false);
        const auto &last = source[usize(at - 1)];
        cluster.end = last.end;
        cluster.source_end = last.source_end;
        cluster.cluster_end = last.cluster_end;
        cluster.soft_break = last.soft_break;
        for (auto i = first; i < next; ++i) {
            const auto &glyph = glyphs[i];
            if (!glyph.glyph || !finite(glyph.advance) || !finite(glyph.offset.x) ||
                !finite(glyph.offset.y))
                return Ok(false);
            auto ink = original.ink;
            if (glyph.glyph != original.glyph) {
                auto metrics = font.layout_metrics(glyph.glyph, request);
                if (metrics.is_err() && metrics.unwrap_err() == TextError::Unsupported)
                    return Ok(false);
                ink = rstd_try(rstd::move(metrics)).ink;
            }
            ink.x += cluster.advance + glyph.offset.x;
            ink.y += glyph.offset.y;
            unite(cluster.ink, ink);
            placements.push({glyph.glyph, glyph.advance, glyph.offset});
            cluster.advance += glyph.advance;
        }
        if (!finite(cluster.advance) || cluster.advance < 0 || !cluster.ink.valid())
            return Err(TextError::Font);
        cluster.glyph_end = Index((output.glyphs.len() + placements.len()).to_primitive());
        clusters.push(rstd::move(cluster));
        first = next;
    }
    for (const auto &glyph : placements)
        output.glyphs.push(LayoutGlyph(glyph));
    for (const auto &cluster : clusters)
        output.characters.push(Character(cluster));
    return Ok(true);
}

#endif

auto shape_characters(slice<Character> source, const TextRequest &request, slice<Arc<Font>> fonts,
                      Index limit, const TextAllocator &allocator)
    -> Result<ShapedText, TextError> {
    ShapedText output{TextBuffer<Character>(allocator.clone()),
                      TextBuffer<LayoutGlyph>(allocator.clone())};
    output.characters.reserve(source.len());
    const auto count = Index(source.len().to_primitive());
#if defined(__wasm32__) && __is_target_os(unknown)
    for (Index i = 0; i < count;) {
        auto cluster = source[usize(i++)];
        if (cluster.cluster_end || cluster.newline || cluster.tab || cluster.object != ~Index{}) {
            output.characters.push(rstd::move(cluster));
            continue;
        }
        // Measure joined emoji, combining marks and variation selectors as one grapheme.
        const auto first = i - 1;
        while (i < count && !cluster.cluster_end) {
            const auto &next = source[usize(i)];
            if (next.font != cluster.font || next.newline || next.tab || next.object != ~Index{})
                break;
            cluster.end = next.end;
            cluster.source_end = next.source_end;
            cluster.cluster_end = next.cluster_end;
            cluster.soft_break = next.soft_break;
            ++i;
        }
        if (!cluster.cluster_end) {
            for (auto j = first; j < i; ++j)
                output.characters.push(Character(source[usize(j)]));
            continue;
        }
        auto text = request.text->get(usize(cluster.begin), usize(cluster.end)).unwrap();
        auto measured = rstd_try(fonts[usize(cluster.font)]->cluster(text));
        cluster.glyph = measured.glyph;
        cluster.advance = measured.metrics.advance;
        cluster.ink = measured.metrics.ink;
        if (output.glyphs.len() >= usize(limit))
            return Err(TextError::Limit);
        cluster.glyph_begin = Index(output.glyphs.len().to_primitive());
        cluster.glyph_end = cluster.glyph_begin + 1;
        output.glyphs.push({cluster.glyph, cluster.advance, {}});
        output.characters.push(rstd::move(cluster));
    }
    for (usize i(1); i < output.characters.len(); ++i) {
        auto &left = output.characters[i - usize(1)];
        auto &right = output.characters[i];
        if (left.font != right.font || left.glyph_begin != left.glyph_end ||
            right.glyph_begin != right.glyph_end || left.advance <= 0 || right.advance <= 0 ||
            left.object != ~Index{} || right.object != ~Index{} || !left.cluster_end ||
            !right.cluster_end || !latin_shaping_character(left.code) ||
            !latin_shaping_character(right.code))
            continue;
        const auto pair = request.text->get(usize(left.begin), usize(right.end)).unwrap();
        const auto adjustment =
            rstd_try(fonts[usize(left.font)]->kerning(left.glyph, right.glyph, pair));
        left.advance += adjustment;
        right.reshape_before = adjustment != 0;
    }
#else
    auto eligible = [&](const Character &c) {
        return !c.newline && !c.tab && !c.missing && c.object == ~Index{} &&
               latin_shaping_character(c.code);
    };
    for (Index start{}; start < count;) {
        const auto &first = source[usize(start)];
        Index end = start + 1;
        if (eligible(first) && (start == 0 || source[usize(start - 1)].cluster_end)) {
            while (end < count && source[usize(end)].font == first.font &&
                   source[usize(end)].tracking == first.tracking &&
                   source[usize(end)].features == first.features && eligible(source[usize(end)]) &&
                   !(request.line_breaks.present() && source[usize(end - 1)].soft_break))
                ++end;
            while (end > start && !source[usize(end - 1)].cluster_end)
                --end;
            if ((end > start + 1 || (end > start && !first.features.is_empty())) &&
                rstd_try(shape_run(output, source, start, end, request, *fonts[usize(first.font)],
                                   first.tracking == 0, limit))) {
                start = end;
                continue;
            }
            end = rstd::cmp::max(end, start + 1);
        }
        for (; start < end; ++start)
            output.characters.push(Character(source[usize(start)]));
    }
#endif
    return Ok(rstd::move(output));
}
} // namespace vectext
