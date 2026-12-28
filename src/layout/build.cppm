module;
#include <rstd/macro.hpp>

module vectext:layout.build;
#if defined(__wasm32__) && __is_target_os(unknown)
import :font.web;
#else
import :font.state;
import :font.collection;
#endif
import :layout.queries;
import :layout.shaping;
import :layout;
import :font;
import :types;
import liunicode;

using namespace rstd::prelude;
namespace vectext {
struct BuiltLayout {
    TextLayoutData data;
    TextBuffer<Arc<Font>> fonts;
};
inline auto exceeds_width(Scalar width, Scalar limit) -> bool {
    // Layout can lose a few bits when an exact-fit width is recovered after adding padding.
    return width > limit && width - limit > __DBL_EPSILON__ * 8 * rstd::cmp::max(Scalar(1), width);
}
inline auto alignment_offset(TextAlignment alignment, Scalar extra) -> Scalar {
    if (alignment == TextAlignment::Right || alignment == TextAlignment::End)
        return extra;
    return alignment == TextAlignment::Center ? extra / 2 : 0;
}
auto validate_text(slice<u8> bytes) -> Result<empty, TextError> {
    if (rstd::str_::from_utf8(bytes).is_err())
        return Err(TextError::InvalidUtf8);
    for (auto byte : bytes)
        if (byte == u8())
            return Err(TextError::InvalidUtf8);
    return Ok(empty{});
}
auto validate(TextRequest request, TextLimits limits) -> Result<empty, TextError> {
    if (request.text->len() > usize(limits.text_bytes))
        return Err(TextError::Limit);
    rstd_try(detail::validate_name(request.family, usize(4096)));
    for (const auto &fallback : request.fallback_families)
        rstd_try(detail::validate_name(fallback.as_str(), usize(4096)));
    rstd_try(detail::validate_name(request.language, usize(128)));
    TextFormat format{request.family,    request.language,  request.size,
                      request.direction, request.wrap,      request.bold,
                      request.italic,    request.alignment, request.line_spacing};
    format.character_spacing = request.character_spacing;
    format.spacing = request.spacing;
    format.line_metrics = request.line_metrics;
    format.line_advance = request.line_advance;
    format.line_height = request.line_height;
    format.line_height_alignment = request.line_height_alignment;
    format.hinting = request.hinting;
    format.tab_stop_distance = request.tab_stop_distance;
    format.weight = request.weight;
    if (request.overflow < TextOverflow::Clip ||
        request.overflow > TextOverflow::EllipsisIfSuffixExceedsWidth ||
        (request.overflow_alignment && !valid_alignment(*request.overflow_alignment)) ||
        request.tabs < TextTabs::Stops || request.tabs > TextTabs::Ignore ||
        request.whitespace < TextWhitespace::Preserve ||
        request.whitespace > TextWhitespace::TrimWrap ||
        request.line_break_policy < TextLineBreakPolicy::Unicode ||
        request.line_break_policy > TextLineBreakPolicy::Web ||
        request.invalid_text < InvalidText::Reject || request.invalid_text > InvalidText::Replace)
        return Err(TextError::InvalidValue);
    if ((request.size != 0 && request.size < 1.0 / 64) || !format.valid() ||
        (request.auto_size.is_some() && !request.auto_size->valid()) ||
        (request.height.is_some() && (!finite(*request.height) || *request.height < 0)) ||
        (request.width.is_some() && (!finite(*request.width) || *request.width < 0)))
        return Err(TextError::InvalidValue);
    if (request.size > 16384 || request.line_spacing > 1048576 ||
        __builtin_fabs(request.character_spacing) > 1048576 ||
        (request.line_height.is_some() && *request.line_height > 1048576) ||
        (request.height.is_some() && *request.height > 1048576) ||
        (request.width.is_some() && *request.width > 1048576))
        return Err(TextError::Limit);
    if (!finite(request.first_line_indent) || (!request.width && !request.line_bands.is_empty()))
        return Err(TextError::InvalidValue);
    if (__builtin_fabs(request.first_line_indent) > 1048576)
        return Err(TextError::Limit);
    Scalar bottom{};
    for (const auto &band : request.line_bands) {
        if (!finite(band.left) || !finite(band.right) || !finite(band.bottom) || band.left < 0 ||
            band.right < 0 || band.bottom <= bottom)
            return Err(TextError::InvalidValue);
        bottom = band.bottom;
    }
    auto text_valid = validate_text(request.text->as_bytes());
    if (text_valid.is_err())
        return text_valid;
    if (request.direction == TextDirection::RightToLeft)
        return Err(TextError::Unsupported);
    if (!request.inline_objects.matches(request.text) ||
        !request.font_spans.matches(request.text) || !request.line_breaks.matches(request.text))
        return Err(TextError::InvalidValue);
    return Ok(empty{});
}
struct PreparedText {
    String text;
    TextBuffer<Character> characters;
    TextBoundaries boundaries;
};

// Browser compatibility rules for printable ASCII pairs, including hyphens in identifiers.
constexpr auto web_ascii_break(Index prior, Index left, Index right) -> bool {
    const auto digit = [](Index c) { return c >= '0' && c <= '9'; };
    const auto alphanumeric = [&](Index c) {
        return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    };
    if (left == '-' || left == '?') {
        if (left == '-' && digit(right))
            return alphanumeric(prior);
        if ((left == '-' && right == '$') || (left == '?' && (right == '"' || right == '\'')))
            return false;
        return right != '!' && right != ')' && right != ',' && right != '.' && right != '/' &&
               right != ':' && right != ';' && right != '?' && right != ']' && right != '}';
    }
    if (right != '(' && right != '<' && right != '[' && right != '{')
        return false;
    return !alphanumeric(left) && left != '$' && left != '\'' && left != '(' && left != '/' &&
           left != '<' && left != '@' && left != '[' && left != '^' && left != '_' && left != '`' &&
           left != '{' && left != 0x7f;
}

auto prepare_text(TextRequest request, TextLimits limits, const TextAllocator &allocator)
    -> Result<PreparedText, TextError> {
    auto input = request.bytes.is_some() ? *request.bytes : request.text->as_bytes();
    if (input.len() > usize(limits.text_bytes))
        return Err(TextError::Limit);
    TextBuffer<Character> chars(allocator.clone());
    String normalized;
    for (usize offset{}; offset < input.len();) {
        auto b = input[offset].to_primitive();
        Index cp = b;
        usize count(1);
        if (b >= 0xc2 && b <= 0xdf) {
            cp = b & 31;
            count = usize(2);
        } else if (b >= 0xe0 && b <= 0xef) {
            cp = b & 15;
            count = usize(3);
        } else if (b >= 0xf0 && b <= 0xf4) {
            cp = b & 7;
            count = usize(4);
        }
        bool valid = b > 0 && (b < 0x80 || count > usize(1));
        auto consumed = count;
        if (offset + count > input.len()) {
            valid = false;
            consumed = input.len() - offset;
        } else
            for (usize i(1); i < count; ++i) {
                auto next = input[offset + i].to_primitive();
                if ((next & 0xc0) != 0x80) {
                    valid = false;
                    consumed = usize(1);
                    break;
                }
                cp = (cp << 6) | (next & 63);
            }
        if ((count == usize(2) && cp < 0x80) || (count == usize(3) && cp < 0x800) ||
            (count == usize(4) && cp < 0x10000) || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
            valid = false;
        if (!valid) {
            if (request.invalid_text == InvalidText::Reject)
                return Err(TextError::InvalidUtf8);
            cp = 0xfffd;
        }
        auto begin = static_cast<Index>(normalized.len().to_primitive());
        normalized.push(static_cast<char32_t>(cp));
        auto end = static_cast<Index>(normalized.len().to_primitive());
        if (cp == '\n' && !chars.is_empty() && chars[chars.len() - usize(1)].code == '\r')
            chars[chars.len() - usize(1)].end = end;
        else
            chars.push(Character{.code = cp,
                                 .begin = begin,
                                 .end = end,
                                 .newline = liunicode::is_hard_line_break(cp),
                                 .tab = cp == '\t'});
        offset += consumed;
    }
    request.text = normalized.as_str();
    auto valid = validate(request, limits);
    if (valid.is_err())
        return Err(valid.unwrap_err());
    if (request.boundaries &&
        (!request.boundaries->present() || request.boundaries->text() != request.text))
        return Err(TextError::InvalidValue);
    TextBoundaries boundaries;
    if (request.boundaries) {
        boundaries = *request.boundaries;
    } else {
        auto result = TextBoundaries::create(request.text, allocator.clone());
        if (result.is_err())
            return Err(result.unwrap_err());
        boundaries = rstd::move(result).unwrap();
    }
    auto graphemes = boundaries.graphemes();
    usize grapheme(1);
    for (auto &character : chars) {
        if (grapheme < graphemes.len() && character.end == graphemes[grapheme]) {
            character.cluster_end = true;
            ++grapheme;
        }
    }
    if (request.width &&
        (request.wrap == TextWrap::Word || request.wrap == TextWrap::WordOrCharacter)) {
        if (request.line_breaks.present()) {
            auto positions = request.line_breaks.positions();
            usize position{};
            for (auto &character : chars) {
                while (position < positions.len() && positions[position] < character.end)
                    ++position;
                character.soft_break = character.cluster_end && position < positions.len() &&
                                       positions[position] == character.end;
            }
        } else {
            TextBuffer<unsigned> points(allocator.clone());
            points.reserve(chars.len());
            // Inline box edges have advances but must not introduce object break opportunities.
            TextBuffer<Index> ends(allocator.clone());
            auto objects = request.inline_objects.objects();
            bool attached{};
            for (const auto &object : objects)
                attached |= object.edge != TextInlineEdge::None;
            if (attached)
                ends.reserve(chars.len());
            usize object{};
            for (usize i{}; i < chars.len(); ++i) {
                const auto &character = chars[i];
                if (attached) {
                    if (object < objects.len() && objects[object].range.start == character.begin) {
                        const auto edge = objects[object++].edge;
                        if (edge == TextInlineEdge::End && !ends.is_empty())
                            ends[ends.len() - usize(1)] = Index(i.to_primitive());
                        if (edge != TextInlineEdge::None)
                            continue;
                    }
                    ends.push(Index(i.to_primitive()));
                }
                points.push(unsigned(character.code));
            }
            auto boundary = [&](usize i) -> Character & {
                return chars[attached ? usize(ends[i]) : i];
            };
            auto breaks = liunicode::line_breaks(points.as_slice());
            if (breaks.is_err())
                return Err(TextError::InvalidValue);
            for (auto position : breaks.unwrap()) {
                auto &character = boundary(position - usize(1));
                character.soft_break = character.cluster_end;
            }
            if (request.line_break_policy == TextLineBreakPolicy::Web) {
                for (usize i{1}; i < points.len(); ++i) {
                    const auto left = points[i - usize(1)], right = points[i];
                    if (left < '!' || left > 0x7f || right < '!' || right > 0x7f)
                        continue;
                    const auto prior = i > usize(1) ? points[i - usize(2)] : 0;
                    auto &character = boundary(i - usize(1));
                    character.soft_break =
                        character.cluster_end && web_ascii_break(prior, left, right);
                }
            }
        }
    }
    return Ok(PreparedText{rstd::move(normalized), rstd::move(chars), rstd::move(boundaries)});
}
auto new_layout(const TextAllocator &allocator, TextBoundaries boundaries, Queries *&query)
    -> BuiltLayout {
    auto queries = Box<Queries>::make(allocator);
    query = queries.as_mut_ptr().as_raw_ptr();
    return BuiltLayout{
        TextLayoutData{.fonts = TextBuffer<FontInstance>(allocator.clone()),
                       .glyphs = TextBuffer<TextGlyph>(allocator.clone()),
                       .lines = TextBuffer<TextLine>(allocator.clone()),
                       .queries = Box<TextQueries>::from_raw(
                           rstd::move(queries).into_raw().template cast<TextQueries>()),
                       .runs = TextBuffer<TextRun>(allocator.clone()),
                       .boundaries = rstd::move(boundaries),
                       .inline_boxes = TextBuffer<TextInlineBox>(allocator.clone())},
        TextBuffer<Arc<Font>>(allocator.clone())};
}
#if !defined(__wasm32__) || !__is_target_os(unknown)
auto build_glyph_line(Collection &collection, GlyphLineRequest line)
    -> Result<BuiltLayout, TextError> {
    TextRequest request{.text = line.text,
                        .family = line.family,
                        .size = line.size,
                        .bold = line.bold,
                        .italic = line.italic,
                        .source = line.source};
    rstd_try(validate(request, collection.limits));
    if (line.glyphs.len() > usize(collection.limits.glyphs))
        return Err(TextError::Limit);
    const auto &allocator = collection.allocator;
    auto boundaries = rstd_try(TextBoundaries::create(line.text, allocator.clone()));
    auto fonts = rstd_try(resolver(collection, request));
    Queries *query;
    auto result = new_layout(allocator, rstd::move(boundaries), query);
    auto &data = result.data;
    data.revision = collection.counters.revision;
    data.font_size = Some(Scalar(line.size));
    data.primary_widths = fonts.primary->widths;
    data.hinting = GlyphHinting::None;
    auto metrics = fonts.primary->extents;
    Index start{};
    Scalar pen{};
    query->stops.push({0, 0});
    for (const auto &input : line.glyphs) {
        if (input.byte_end <= start || usize(input.byte_end) > line.text->len() ||
            !line.text->is_char_boundary(usize(input.byte_end)) || !finite(input.spacing) ||
            (input.glyph && !line.source) || input.codepoint > 0x10ffff ||
            (input.codepoint >= 0xd800 && input.codepoint <= 0xdfff))
            return Err(TextError::InvalidValue);
        auto select = [&]() -> Result<ResolvedGlyph, TextError> {
            if (!input.glyph)
                return fonts.resolve(collection, input.codepoint);
            auto measured = rstd_try(fonts.primary->layout_metrics(*input.glyph, request));
            return Ok(
                ResolvedGlyph{fonts.primary.clone(), *input.glyph, *input.glyph == 0, measured});
        };
        auto resolved = rstd_try(select());
        Index slot{};
        while (usize(slot) < result.fonts.len() &&
               result.fonts[usize(slot)]->id != resolved.font->id)
            ++slot;
        if (usize(slot) == result.fonts.len())
            result.fonts.push(resolved.font.clone());
        metrics.ascent = rstd::cmp::max(metrics.ascent, resolved.font->extents.ascent);
        metrics.descent = rstd::cmp::max(metrics.descent, resolved.font->extents.descent);
        auto delta = (input.advance ? *input.advance : resolved.metrics.advance) + input.spacing;
        if (!finite(delta) || delta < 0 || !resolved.metrics.ink.valid())
            return Err(TextError::InvalidValue);
        auto ink = resolved.metrics.ink;
        ink.x += pen;
        unite(data.ink, ink);
        auto next = Index(data.glyphs.len().to_primitive());
        data.glyphs.push({slot,
                          resolved.glyph,
                          start,
                          input.byte_end,
                          0,
                          {pen, 0},
                          delta,
                          line.size != 0 && (input.glyph || input.codepoint != 32),
                          resolved.missing});
        if (resolved.missing)
            ++data.missing_glyphs;
        if (next && data.runs.last().unwrap()->font == slot) {
            auto &run = *data.runs.last_mut().unwrap();
            run.byte_end = input.byte_end;
            ++run.glyph_end;
        } else
            data.runs.push({slot, start, input.byte_end, next, next + 1, 0});
        pen += delta;
        if (pen > 1048576)
            return Err(TextError::Limit);
        start = input.byte_end;
        query->stops.push({start, pen});
    }
    if (usize(start) != line.text->len())
        return Err(TextError::InvalidValue);
    data.baseline = metrics.ascent;
    for (auto &glyph : data.glyphs)
        glyph.position.y = data.baseline;
    data.ink.y += data.baseline;
    data.logical = {0, 0, pen, metrics.ascent + metrics.descent};
    data.lines.push({0, start, 0, Index(line.glyphs.len().to_primitive()), data.logical, data.ink,
                     data.baseline, metrics.ascent, metrics.descent, metrics.ascent,
                     metrics.descent});
    query->lines.push(
        {data.logical, 0, Index(query->stops.len().to_primitive()), data.logical.height});
    ++collection.counters.layouts;
    return Ok(rstd::move(result));
}
#endif
auto build_prepared(Collection &collection, TextRequest request, const PreparedText &text)
    -> Result<BuiltLayout, TextError> {
    request.text = text.text.as_str();
    auto chars = text.characters.clone();
    auto spacing = request.spacing.resolve(request.size, request.character_spacing);
    if (spacing.is_err())
        return Err(spacing.unwrap_err());
    auto tracking = spacing.unwrap();
    if (__builtin_fabs(tracking) > 1048576)
        return Err(TextError::Limit);
    auto matched = resolver(collection, request);
    if (matched.is_err())
        return Err(matched.unwrap_err());
    auto fonts = rstd::move(matched).unwrap();
    const auto &allocator = collection.allocator;
    Queries *query;
    auto result = new_layout(allocator, text.boundaries, query);
    result.data.inline_objects = request.inline_objects;
    result.data.font_spans = request.font_spans;
    result.data.character_spacing = request.character_spacing;
    result.data.spacing = request.spacing;
    result.data.resolved_spacing = Some(Scalar(tracking));
    result.data.line_height = request.line_height;
    result.data.line_height_alignment = request.line_height_alignment;
    result.data.line_advance = request.line_advance;
    result.data.hinting = request.hinting;
    result.data.tab_stop_distance = request.tab_stop_distance;
    result.data.line_breaks = request.line_breaks;
    result.data.revision = collection.counters.revision;
    result.data.font_size = Some(Scalar(request.size));
    result.data.primary_widths = fonts.primary->widths;
    result.fonts.push(fonts.primary.clone());
    const auto base_style = request.font_style();
    struct VariantKey {
        Scalar size;
        unsigned weight;
        bool italic;
        ref<str> family;
        Option<FontSource> source;
        slice<String> fallbacks;
        slice<FontVariation> variations;
        auto operator<(const VariantKey &other) const -> bool {
            if (size != other.size)
                return size < other.size;
            if (weight != other.weight)
                return weight < other.weight;
            if (italic != other.italic)
                return italic < other.italic;
            if (family != other.family)
                return family < other.family;
            if (fallbacks.len() != other.fallbacks.len())
                return fallbacks.len() < other.fallbacks.len();
            for (usize i{}; i < fallbacks.len(); ++i)
                if (fallbacks[i] != other.fallbacks[i])
                    return fallbacks[i].as_str() < other.fallbacks[i].as_str();
            if (variations.len() != other.variations.len())
                return variations.len() < other.variations.len();
            for (usize i{}; i < variations.len(); ++i) {
                if (variations[i].tag != other.variations[i].tag)
                    return variations[i].tag < other.variations[i].tag;
                if (variations[i].value != other.variations[i].value)
                    return variations[i].value < other.variations[i].value;
            }
            if (!source || !other.source)
                return !source && other.source.is_some();
            if (source->collection != other.source->collection)
                return source->collection < other.source->collection;
            return source->source < other.source->source;
        }
    };
    rstd::collections::BTreeMap<VariantKey, FontResolver> variants;
    auto resolver_for = [&](TextFontStyle style, Scalar size) -> Result<FontResolver *, TextError> {
        const auto weight = style.requested_weight();
        if (size == request.size && weight == request.requested_weight() &&
            style.italic == request.italic && style.family == request.family &&
            style.source == request.source &&
            style.fallback_families == request.fallback_families &&
            style.variations == request.variations)
            return Ok(&fonts);
        const VariantKey key{size,         weight ? *weight : 0u,   style.italic,    style.family,
                             style.source, style.fallback_families, style.variations};
        if (auto cached = variants.get_mut(key))
            return Ok(&**cached);
        auto variant = request;
        variant.size = size;
        variant.bold = style.bold;
        variant.weight = style.weight;
        variant.italic = style.italic;
        variant.family = style.family;
        variant.fallback_families = style.fallback_families;
        variant.source = style.source;
        variant.variations = style.variations;
        auto matched = rstd_try(resolver(collection, variant));
        variants.insert(key, rstd::move(matched));
        return Ok(&*variants.get_mut(key).unwrap());
    };
    const auto primary_id = fonts.primary->id;
    rstd::collections::BTreeMap<Serial, Index> other_font_slots;
    auto font_slot = [&](const Arc<Font> &font) -> Index {
        if (font->id == primary_id)
            return 0;
        if (auto slot = other_font_slots.get(font->id))
            return **slot;
        const auto slot = static_cast<Index>(result.fonts.len().to_primitive());
        other_font_slots.insert(font->id, slot);
        result.fonts.push(font.clone());
        return slot;
    };
    auto tab_width = request.tab_stop_distance.unwrap_or(0.0);
    if (!request.tab_stop_distance) {
        auto &font = result.fonts[usize()];
        auto metrics = font->measure(font->glyph(' '), request);
        if (metrics.is_err())
            return Err(metrics.unwrap_err());
        tab_width = metrics->advance * 8;
        if (tab_width <= 0)
            tab_width = request.size * 4;
    }
    Index glyph_count{};
    const bool conditional_ellipsis =
        request.overflow == TextOverflow::EllipsisIfSuffixExceedsWidth;
    const bool want_dots = request.max_lines && request.overflow != TextOverflow::Clip &&
                           (!conditional_ellipsis || request.width.is_some());
    const auto dot_count = request.overflow == TextOverflow::ThreeDots ? 3 : 1;
    if (want_dots)
        chars.push(
            Character{.code = dot_count == 1 ? Index(0x2026) : Index('.'), .synthetic = true});
    auto objects = request.inline_objects.objects();
    usize next_object{};
    for (auto &character : chars) {
        auto cp = character.code;
        if (character.newline)
            continue;
        if ((!conditional_ellipsis || !character.synthetic) &&
            ++glyph_count > collection.limits.glyphs)
            return Err(TextError::Limit);
        const auto *span =
            character.synthetic ? nullptr : request.font_spans.span_at(character.begin);
        auto style = span ? span->apply(base_style) : base_style;
        auto size = style.size ? *style.size : request.size;
        character.size_override = size != request.size;
        if (span)
            character.features = span->features;
        character.tracking = tracking;
        if ((span && span->character_spacing) ||
            (character.size_override && request.spacing.unit != TextSpacingUnit::Logical)) {
            const auto value = span && span->character_spacing ? *span->character_spacing
                                                               : request.character_spacing;
            character.tracking = rstd_try(request.spacing.resolve(size, value));
            if (__builtin_fabs(character.tracking) > 1048576)
                return Err(TextError::Limit);
        }
        if (!character.synthetic && next_object < objects.len() &&
            character.begin == objects[next_object].range.start) {
            auto scaled = objects[next_object].scaled(size);
            if (scaled.is_err())
                return Err(scaled.unwrap_err());
            auto object = rstd::move(scaled).unwrap();
            character.object = static_cast<Index>((next_object++).to_primitive());
            character.advance = object.advance;
            character.ascent = object.ascent;
            character.descent = object.descent;
            character.ink = object.ink;
            if (character.size_override)
                character.font = font_slot(rstd_try(resolver_for(style, size))->primary);
            continue;
        }
        // Keep the source position and break constraints without measuring a fallback glyph.
        if (character.word_joiner())
            character.tracking = 0;
        if (!character.tab && !character.word_joiner()) {
            auto *selected = rstd_try(resolver_for(style, size));
            auto resolved = selected->resolve(collection, cp);
            if (resolved.is_err())
                return Err(resolved.unwrap_err());
            character.missing = resolved->missing;
            character.font = font_slot(resolved->font);
            character.glyph = resolved->glyph;
            character.advance = resolved->metrics.advance;
            character.ink = resolved->metrics.ink;
            if (!finite(character.advance) || character.advance < 0 || !character.ink.valid())
                return Err(TextError::Font);
        } else if (character.size_override)
            character.font = font_slot(rstd_try(resolver_for(style, size))->primary);
    }
    Character dot;
    if (want_dots) {
        dot = chars[chars.len() - usize(1)];
        chars.pop();
    }
    Index source_index{};
    for (auto &character : chars) {
        character.source_begin = source_index++;
        character.source_end = source_index;
    }
    const auto source = rstd::move(chars);
    auto shaped = shape_characters(source.as_slice(), request, result.fonts.as_slice(),
                                   collection.limits.glyphs, allocator);
    if (shaped.is_err())
        return Err(shaped.unwrap_err());
    auto layout = rstd::move(shaped).unwrap();
    chars = rstd::move(layout.characters);
    auto advance = [tab_width, request](const Character &c, Scalar x, bool followed = true) {
        auto value = c.tab && (request.tabs == TextTabs::Ignore || tab_width == 0) ? 0.0
                     : c.tab ? (__builtin_floor(x / tab_width) + 1) * tab_width - x
                             : c.advance;
        const bool web = request.spacing.policy == TextSpacingPolicy::Web;
        if (c.tab || c.tracking == 0 || (!followed && !web))
            return value;
        auto spaced = value + c.tracking;
        // Keep caret positions monotone even when CSS tracking exceeds a glyph's advance.
        return web && spaced < 0 ? Scalar(0) : spaced;
    };
    auto measure = [&](slice<Character> visible, bool followed = false) {
        Scalar width{};
        for (usize i; i < visible.len(); ++i)
            width += advance(visible[i], width, followed || i + usize(1) < visible.len());
        return width;
    };
    auto measure_suffix = [&](slice<Character> suffix) {
        Scalar width{};
        for (usize i{}; i < suffix.len(); ++i) {
            const auto &character = suffix[i];
            if (character.newline)
                continue;
            const auto next = i + usize(1);
            width += advance(character, width, next < suffix.len() && !suffix[next].newline);
        }
        return width;
    };
    auto unsafe_edge = [&](usize i) { return i < chars.len() && chars[i].reshape_before; };
    auto reshape = [&](usize begin, usize end) {
        const auto first = chars[begin].source_begin;
        const auto last = chars[end - usize(1)].source_end;
        const auto inputs = slice<Character>::from_raw_parts(source.as_slice().as_raw_ptr() + first,
                                                             usize(last - first));
        return shape_characters(inputs, request, result.fonts.as_slice(), collection.limits.glyphs,
                                allocator);
    };
    auto trimmable = [&chars](usize index) {
        const auto &character = chars[index];
        return (character.code == ' ' || character.tab) &&
               character.source_end == character.source_begin + 1 && character.cluster_end &&
               (index == usize() || chars[index - usize(1)].cluster_end);
    };
    const bool wrap = request.width && request.wrap != TextWrap::None;
    auto can_wrap_after = [&](usize i) {
        const auto &left = chars[i];
        if (!left.cluster_end)
            return false;
        if (objects.is_empty() || i + usize(1) == chars.len() || chars[i + usize(1)].newline)
            return true;
        const auto &right = chars[i + usize(1)];
        return (left.object == ~Index{} ||
                objects[usize(left.object)].edge != TextInlineEdge::Start) &&
               (right.object == ~Index{} ||
                objects[usize(right.object)].edge != TextInlineEdge::End);
    };
    const bool character_wrap = request.wrap == TextWrap::Character;
    const bool trim = request.whitespace == TextWhitespace::TrimWrap;
    const auto spans = request.font_spans.spans();
    usize first_span{};
    usize start{};
    Index byte_start{};
    Scalar y{};
    bool finished{};
    TextBuffer<Scalar> complete_widths(allocator.clone());
    TextBuffer<Character> visible(allocator.clone());
    usize band{};
    while (!finished) {
        while (band < request.line_bands.len() && request.line_bands[band].bottom <= y)
            ++band;
        const auto inset =
            band < request.line_bands.len() ? request.line_bands[band] : TextLineBand{};
        const auto indent = result.data.lines.is_empty() ? request.first_line_indent : 0.;
        const auto limit = request.width.unwrap_or(0.) - inset.left - inset.right - indent;
        const bool narrowed = inset.left > 0 || inset.right > 0;
        bool retry{};
        usize end = start, last_break = start;
        Scalar width{};
        while (end < chars.len() && !chars[end].newline) {
            auto cluster = end;
            auto next = width;
            Scalar visible_width{};
            do {
                const auto &character = chars[cluster++];
                visible_width = next + advance(character, next, false);
                next += advance(character, next);
            } while (!can_wrap_after(cluster - usize(1)));

            const bool trailing_space =
                trim && trimmable(end) && cluster < chars.len() && !chars[cluster].newline;
            bool overflow = wrap && !trailing_space && exceeds_width(visible_width, limit);
            if (overflow && (unsafe_edge(start) || unsafe_edge(cluster))) {
                auto candidate = rstd_try(reshape(start, cluster));
                overflow = exceeds_width(measure(candidate.characters.as_slice()), limit);
            }
            // Try the next available interval before breaking an unbreakable first item.
            if (overflow && narrowed && last_break == start && (end == start || !character_wrap)) {
                retry = true;
                break;
            }
            if (overflow && end > start) {
                if (last_break > start) {
                    end = last_break;
                    break;
                }
                if (character_wrap || request.wrap == TextWrap::WordOrCharacter) {
                    if (!character_wrap)
                        result.data.emergency_wrap = true;
                    break;
                }
            }
            width = next;
            end = cluster;
            if (chars[end - usize(1)].soft_break) {
                last_break = end;
                if (overflow)
                    break;
            }
        }
        if (retry) {
            y = inset.bottom;
            continue;
        }
        const bool last_line =
            request.max_lines && result.data.lines.len() + usize(1) == usize(request.max_lines);
        bool clipped{};
        usize visible_end, next_start;
        auto trim_line = [&] {
            clipped = last_line && end < chars.len();
            visible_end = next_start = end;
            if (trim && end < chars.len() && !chars[end].newline) {
                while (visible_end > start && trimmable(visible_end - usize(1)))
                    --visible_end;
                while (next_start < chars.len() && trimmable(next_start))
                    ++next_start;
            }
        };
        trim_line();
        bool width_elide{};
        bool needs_suffix_mark{};
        const bool marker_fits =
            !conditional_ellipsis || !want_dots || !exceeds_width(dot.advance, limit);
        if (conditional_ellipsis && want_dots && visible_end > start &&
            (last_line || (result.data.lines.is_empty() && end == chars.len()))) {
            auto source_part = [&](usize end) {
                return slice<Character>::from_raw_parts(
                    chars.as_slice().as_raw_ptr() + start.to_primitive(), end - start);
            };
            Scalar displayed_width{};
            if (unsafe_edge(start) || unsafe_edge(visible_end)) {
                auto candidate = rstd_try(reshape(start, visible_end));
                displayed_width = measure(candidate.characters.as_slice());
            } else
                displayed_width = measure(source_part(visible_end));
            width_elide = exceeds_width(displayed_width, limit);
            needs_suffix_mark = width_elide;
            if (!width_elide && clipped) {
                Scalar suffix_width{};
                if (unsafe_edge(start)) {
                    auto suffix = rstd_try(reshape(start, chars.len()));
                    suffix_width = measure_suffix(suffix.characters.as_slice());
                } else
                    suffix_width = measure_suffix(source_part(chars.len()));
                needs_suffix_mark = exceeds_width(suffix_width, limit);
            }
            if (needs_suffix_mark && !marker_fits)
                visible_end = start;
        }
        auto show_dots = [&] {
            return want_dots && (clipped || width_elide) &&
                   (!conditional_ellipsis || (needs_suffix_mark && marker_fits));
        };
        complete_widths.clear();
        ShapedText reshaped;
        bool have_reshaped{};
        // Kerning or contextual substitution can change the measured width at an actual line edge.
        while (visible_end > start) {
            have_reshaped = unsafe_edge(start) || unsafe_edge(visible_end);
            if (have_reshaped)
                reshaped = rstd_try(reshape(start, visible_end));
            const bool dots = show_dots();
            if (!request.width || (!dots && (!wrap || !have_reshaped)))
                break;
            Scalar actual{};
            if (have_reshaped) {
                actual = measure(reshaped.characters.as_slice(), dots);
            } else {
                if (complete_widths.is_empty()) {
                    complete_widths.push(0.0);
                    for (auto i = start; i < visible_end; ++i) {
                        actual += advance(chars[i], actual);
                        complete_widths.push(Scalar(actual));
                    }
                }
                actual = complete_widths[visible_end - start];
            }
            if (dots) {
                for (int i{}; i < dot_count; ++i)
                    actual += advance(dot, actual, i + 1 < dot_count);
            }
            if (!exceeds_width(actual, limit))
                break;
            auto earlier = visible_end;
            while (earlier > start) {
                --earlier;
                if ((earlier == start || can_wrap_after(earlier - usize(1))) &&
                    (dots || character_wrap ||
                     (earlier > start && chars[earlier - usize(1)].soft_break)))
                    break;
            }
            if (earlier == start && !dots) {
                if (request.wrap != TextWrap::WordOrCharacter)
                    break;
                earlier = visible_end - usize(1);
                while (earlier > start && !can_wrap_after(earlier - usize(1)))
                    --earlier;
                if (earlier == start)
                    break;
                result.data.emergency_wrap = true;
            }
            if (dots) {
                visible_end = earlier;
            } else {
                end = earlier;
                trim_line();
            }
            have_reshaped = false;
        }
        const auto &placed = have_reshaped ? reshaped.glyphs : layout.glyphs;
        visible.clear();
        if (have_reshaped)
            visible = rstd::move(reshaped.characters);
        else
            for (auto i = start; i < visible_end; ++i)
                visible.push(Character(chars[i]));
        const bool truncated = clipped || width_elide;
        if (truncated) {
            auto cut = visible.is_empty() ? byte_start : visible[visible.len() - usize(1)].end;
            result.data.hidden =
                Some(TextRange{cut, static_cast<Index>(request.text->len().to_primitive())});
            query->hidden = Some(cut);
            if (show_dots()) {
                dot.begin = dot.end = cut;
                for (int i = 0; i < dot_count; ++i)
                    visible.push(Character(dot));
            }
        }
        if (result.data.glyphs.len() + visible.len() > usize(collection.limits.glyphs))
            return Err(TextError::Limit);
        width = 0;
        auto &first = result.fonts[usize()];
        const bool primary_only = request.line_metrics == TextLineMetrics::PrimaryFont ||
                                  request.line_metrics == TextLineMetrics::RoundedPrimaryFont;
        bool use_base_metrics = primary_only || visible.is_empty();
        if (!use_base_metrics)
            for (const auto &character : visible)
                if (!character.size_override) {
                    use_base_metrics = true;
                    break;
                }
        const auto base = first->line_extents(request.line_metrics);
        Scalar ascent = use_base_metrics ? base.ascent : 0;
        Scalar descent = use_base_metrics ? base.descent : 0;
        Scalar height = use_base_metrics ? base.height : 0;
        Scalar object_ascent{}, object_descent{};
        for (usize i{}; i < visible.len(); ++i) {
            auto &c = visible[i];
            auto delta = advance(c, width, i + usize(1) < visible.len());
            if (!finite(delta))
                return Err(TextError::Limit);
            if (delta < 0)
                return Err(TextError::Unsupported);
            width += delta;
            if (c.object != ~Index{}) {
                object_ascent = rstd::cmp::max(object_ascent, c.ascent);
                object_descent = rstd::cmp::max(object_descent, c.descent);
                if (!c.size_override)
                    continue;
            }
            if (primary_only)
                continue;
            const auto metrics = result.fonts[usize(c.font)]->line_extents(request.line_metrics);
            ascent = rstd::cmp::max(ascent, metrics.ascent);
            descent = rstd::cmp::max(descent, metrics.descent);
            height = rstd::cmp::max(height, metrics.height);
        }
        const auto font_ascent = ascent;
        const auto font_descent = descent;
        const bool object_expands = object_ascent > ascent || object_descent > descent;
        ascent = rstd::cmp::max(ascent, object_ascent);
        descent = rstd::cmp::max(descent, object_descent);
        // Font leading can be negative; keep line bounds independent of baseline advance.
        const Scalar font_height = height;
        if (height < ascent + descent)
            height = ascent + descent;
        auto line_height = request.line_height.unwrap_or(0.);
        while (first_span < spans.len() && spans[first_span].range.end <= byte_start)
            ++first_span;
        if (visible_end > start) {
            const auto byte_end = chars[visible_end - usize(1)].end;
            for (auto i = first_span; i < spans.len() && spans[i].range.start < byte_end; ++i)
                line_height = rstd::cmp::max(line_height, spans[i].min_line_height);
        }
        Scalar top_leading{};
        const bool exact = request.line_advance == TextLineAdvance::ExactHeight;
        if (exact || line_height > 0) {
            const auto target = exact ? line_height : rstd::cmp::max(height, line_height);
            const auto leading = target - height;
            if (request.line_height_alignment == TextLineHeightAlignment::Center)
                top_leading = leading / 2;
            if (request.line_height_alignment == TextLineHeightAlignment::Bottom)
                top_leading = leading;
            height = target;
        }
        Scalar line_advance = height;
        if (request.line_advance == TextLineAdvance::FixedHeight)
            line_advance = line_height;
        else if (request.line_height.is_none() &&
                 request.line_advance == TextLineAdvance::FontHeight && !object_expands)
            line_advance = rstd::cmp::max(font_height, line_height);
        Scalar x = inset.left + (request.indent_right ? 0. : indent);
        if (request.width.is_some()) {
            const auto alignment = exceeds_width(width, limit)
                                       ? request.overflow_alignment.unwrap_or(request.alignment)
                                       : request.alignment;
            x += alignment_offset(alignment, limit - width);
        }
        TextLine line{.byte_start = byte_start,
                      .byte_end = truncated            ? result.data.hidden->start
                                  : next_start > start ? chars[next_start - usize(1)].end
                                                       : byte_start,
                      .glyph_start = static_cast<Index>(result.data.glyphs.len().to_primitive()),
                      .logical = {x, y, width, height},
                      .baseline = y + ascent + top_leading,
                      .ascent = ascent,
                      .descent = descent,
                      .font_ascent = font_ascent,
                      .font_descent = font_descent};
        auto stop_start = static_cast<Index>(query->stops.len().to_primitive());
        query->stops.push(Stop{byte_start, x});
        Scalar position{};
        auto line_index = static_cast<Index>(result.data.lines.len().to_primitive());
        for (usize i{}; i < visible.len(); ++i) {
            auto &c = visible[i];
            auto delta = advance(c, position, i + usize(1) < visible.len());
            auto ink = c.ink;
            ink.x += x + position;
            ink.y += line.baseline;
            const auto glyph_start = Index(result.data.glyphs.len().to_primitive());
            if (c.object != ~Index{}) {
                result.data.inline_boxes.push(
                    TextInlineBox{c.object, line_index, {x + position, y, delta, height}, ink});
            } else if (c.glyph_begin < c.glyph_end) {
                Scalar pen = x + position;
                for (auto j = c.glyph_begin; j < c.glyph_end; ++j) {
                    const auto &glyph = placed[usize(j)];
                    const auto gap = j + 1 == c.glyph_end ? delta - c.advance : 0;
                    result.data.glyphs.push(
                        TextGlyph{c.font,
                                  glyph.glyph,
                                  c.begin,
                                  c.end,
                                  line_index,
                                  {pen + glyph.offset.x, line.baseline + glyph.offset.y},
                                  glyph.advance + gap,
                                  result.fonts[usize(c.font)]->size != 0 && c.code != ' ',
                                  false,
                                  false,
                                  glyph.offset.x});
                    pen += glyph.advance;
                }
            } else {
                result.data.glyphs.push(TextGlyph{c.font,
                                                  c.glyph,
                                                  c.begin,
                                                  c.end,
                                                  line_index,
                                                  {x + position, line.baseline},
                                                  delta,
                                                  result.fonts[usize(c.font)]->size != 0 &&
                                                      !c.tab && !c.word_joiner() && c.code != ' ',
                                                  c.missing,
                                                  c.synthetic});
            }
            if (c.missing)
                ++result.data.missing_glyphs;
            unite(line.ink, ink);
            if (c.glyph_begin < c.glyph_end && c.source_end > c.source_begin + 1) {
                Index graphemes{};
                for (auto j = c.source_begin; j < c.source_end; ++j)
                    graphemes += source[usize(j)].cluster_end;
                Index passed{};
                for (auto j = c.source_begin; j + 1 < c.source_end; ++j) {
                    const auto &scalar = source[usize(j)];
                    const auto part = passed + 1;
                    query->stops.push(Stop{scalar.end, x + position + delta * part / graphemes});
                    passed += scalar.cluster_end;
                }
            }
            position += delta;
            query->stops.push(Stop{c.end, x + position});
            if (c.object != ~Index{})
                continue;
            auto glyph_end = static_cast<Index>(result.data.glyphs.len().to_primitive());
            if (!result.data.runs.is_empty() &&
                result.data.runs[result.data.runs.len() - usize(1)].line == line_index &&
                result.data.runs[result.data.runs.len() - usize(1)].font == c.font &&
                result.data.runs[result.data.runs.len() - usize(1)].byte_end == c.begin) {
                auto &run = result.data.runs[result.data.runs.len() - usize(1)];
                run.byte_end = c.end;
                run.glyph_end = glyph_end;
            } else
                result.data.runs.push(
                    TextRun{c.font, c.begin, c.end, glyph_start, glyph_end, line_index});
        }
        if (result.data.glyphs.len() > usize(collection.limits.glyphs))
            return Err(TextError::Limit);
        line.glyph_end = static_cast<Index>(result.data.glyphs.len().to_primitive());
        if (!truncated)
            for (auto i = visible_end; i < next_start; ++i)
                query->stops.push(Stop{chars[i].end, x + width});
        if (!truncated && end < chars.len() && chars[end].code == '\r' &&
            chars[end].end - chars[end].begin == 2)
            query->stops.push(Stop{chars[end].begin + 1, x + width});
        const bool final_break = !request.trailing_empty_line && !truncated &&
                                 next_start + usize(1) == chars.len() && chars[next_start].newline;
        if (final_break)
            query->stops.push(Stop{chars[next_start].end, x + width});
        auto bottom = y + height;
        if (!query->lines.is_empty())
            bottom = rstd::cmp::max(bottom, query->lines.last().unwrap()->maximum_bottom);
        query->lines.push(QueryLine{line.logical, stop_start,
                                    static_cast<Index>(query->stops.len().to_primitive()), bottom});
        unite(result.data.ink, line.ink);
        if (result.data.lines.is_empty()) {
            result.data.logical = line.logical;
            result.data.logical.y = 0;
            result.data.logical.height = bottom;
            result.data.baseline = line.baseline;
        } else {
            auto left = result.data.logical.x < x ? result.data.logical.x : x;
            auto right = result.data.logical.x + result.data.logical.width > x + width
                             ? result.data.logical.x + result.data.logical.width
                             : x + width;
            result.data.logical = {left, 0, right - left, bottom};
        }
        result.data.lines.push(rstd::move(line));
        y += line_advance + request.line_spacing;
        if (!finite(y) || y > 1048576 || width > 1048576)
            return Err(TextError::Limit);
        end = next_start;
        if (truncated || end == chars.len() || final_break)
            finished = true;
        else if (chars[end].newline) {
            byte_start = chars[end].end;
            start = end + usize(1);
        } else {
            byte_start = chars[end].begin;
            start = end;
        }
    }
    if (request.width.is_some() && request.alignment != TextAlignment::Natural) {
        auto right = result.data.logical.x + result.data.logical.width;
        auto left = result.data.logical.x < 0 ? result.data.logical.x : Scalar(0);
        result.data.logical.x = left;
        result.data.logical.width = (right > *request.width ? right : *request.width) - left;
    }
    if (request.width.is_none() && request.alignment != TextAlignment::Natural) {
        result.data.ink = {};
        usize box_index{};
        for (usize li{}; li < result.data.lines.len(); ++li) {
            auto &line = result.data.lines[li];
            const auto shift =
                alignment_offset(request.alignment, result.data.logical.width - line.logical.width);
            line.logical.x += shift;
            line.ink.x += shift;
            for (Index i = line.glyph_start; i < line.glyph_end; ++i)
                result.data.glyphs[usize(i)].position.x += shift;
            while (box_index < result.data.inline_boxes.len() &&
                   result.data.inline_boxes[box_index].line == li.to_primitive()) {
                auto &box = result.data.inline_boxes[box_index++];
                box.logical.x += shift;
                box.ink.x += shift;
            }
            auto &ql = query->lines[li];
            ql.bounds = line.logical;
            for (Index i = ql.start; i < ql.end; ++i)
                query->stops[usize(i)].x += shift;
            unite(result.data.ink, line.ink);
        }
    }
    ++collection.counters.layouts;
    return Ok(rstd::move(result));
}
auto build_layout(Collection &collection, TextRequest request) -> Result<BuiltLayout, TextError> {
    auto prepared = prepare_text(request, collection.limits, collection.allocator);
    if (prepared.is_err())
        return Err(prepared.unwrap_err());
    if (request.auto_size.is_none())
        return build_prepared(collection, request, *prepared);
    auto range = *request.auto_size;
    request.auto_size = None();
    auto fits = [&](const BuiltLayout &value) {
        if (value.data.hidden.is_some())
            return false;
        if (request.line_breaks.present() && value.data.emergency_wrap)
            return false;
        if (request.height.is_some() && value.data.logical.height > *request.height)
            return false;
        if (request.width)
            for (const auto &line : value.data.lines)
                if (exceeds_width(line.logical.width, *request.width))
                    return false;
        return true;
    };
    request.size = range.maximum;
    auto maximum = build_prepared(collection, request, *prepared);
    if (maximum.is_err())
        return Err(maximum.unwrap_err());
    if (fits(*maximum) || range.minimum == range.maximum)
        return maximum;
    request.size = range.minimum;
    auto minimum = build_prepared(collection, request, *prepared);
    if (minimum.is_err())
        return Err(minimum.unwrap_err());
    if (!fits(*minimum))
        return minimum;
    auto best = rstd::move(minimum).unwrap();
    Index low{}, high = Index(__builtin_ceil((range.maximum - range.minimum) / range.increment));
    while (high > low + 1) {
        auto middle = low + (high - low) / 2;
        request.size = rstd::min(range.maximum, range.minimum + range.increment * middle);
        auto candidate = build_prepared(collection, request, *prepared);
        if (candidate.is_err())
            return Err(candidate.unwrap_err());
        if (fits(*candidate)) {
            low = middle;
            best = rstd::move(candidate).unwrap();
        } else
            high = middle;
    }
    return Ok(rstd::move(best));
}
} // namespace vectext
