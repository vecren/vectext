module vectext;
import :layout.types;
import vectext.error;
import :boundaries;
import :types;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace vectext {
auto TextFontSpans::create(ref<str> text, slice<TextFontSpan> spans)
    -> Result<TextFontSpans, TextError> {
    if (text->len() > usize(~Index{}))
        return Err(TextError::InvalidValue);
    Vec<TextFontSpan> checked;
    Index end{};
    for (auto span : spans) {
        if (span.range.start < end || span.range.start >= span.range.end ||
            usize(span.range.end) > text->len() ||
            !text->is_char_boundary(usize(span.range.start)) ||
            !text->is_char_boundary(usize(span.range.end)) ||
            (!span.family && !span.fallback_families.is_empty()) ||
            (span.bold.is_none() && span.italic.is_none() && span.size.is_none() &&
             span.weight.is_none() && !span.family && !span.source && !span.min_line_height &&
             !span.character_spacing && span.features.is_empty() && !span.variations) ||
            (span.character_spacing &&
             (!finite(*span.character_spacing) || *span.character_spacing < -1048576 ||
              *span.character_spacing > 1048576)) ||
            !finite(span.min_line_height) || span.min_line_height < 0 ||
            span.min_line_height > 1048576 || !detail::valid_font_weight(span.weight) ||
            (span.size && (!finite(*span.size) || (*span.size != 0 && *span.size < 1.0 / 64) ||
                           *span.size > 16384)))
            return Err(TextError::InvalidValue);
        if (span.variations)
            for (auto axis : *span.variations)
                if (!finite(axis.value))
                    return Err(TextError::InvalidValue);
        if (span.family) {
            auto valid = detail::validate_name(*span.family, usize(4096));
            if (!valid)
                return Err(valid.unwrap_err());
            for (const auto &fallback : span.fallback_families) {
                auto checked_name = detail::validate_name(fallback.as_str(), usize(4096));
                if (!checked_name)
                    return Err(checked_name.unwrap_err());
            }
        }
        end = span.range.end;
        if (!checked.is_empty()) {
            auto &previous = checked[checked.len() - usize(1)];
            auto comparable = previous;
            comparable.range = span.range;
            if (previous.range.end == span.range.start && comparable == span) {
                previous.range.end = span.range.end;
                continue;
            }
        }
        checked.push(rstd::move(span));
    }
    if (checked.is_empty())
        return Ok(TextFontSpans{});
    return Ok(TextFontSpans(text, rstd::move(checked)));
}

auto TextInlineObjects::create(ref<str> text, slice<TextInlineObject> objects)
    -> Result<TextInlineObjects, TextError> {
    if (text->len() > usize(~Index{}))
        return Err(TextError::InvalidValue);
    Index end{};
    for (const auto &object : objects) {
        auto range = object.range;
        if (!object.valid() || range.start < end || range.end < range.start ||
            range.end - range.start != 3 || usize(range.end) > text->len() ||
            text->as_bytes()[usize(range.start)] != u8(0xef) ||
            text->as_bytes()[usize(range.start + 1)] != u8(0xbf) ||
            text->as_bytes()[usize(range.start + 2)] != u8(0xbc))
            return Err(TextError::InvalidValue);
        end = range.end;
    }
    if (objects.is_empty())
        return Ok(TextInlineObjects{});
    return Ok(TextInlineObjects(text, Vec<TextInlineObject>::from(objects)));
}

auto TextLineBreaks::create(ref<str> text, slice<Index> positions)
    -> Result<TextLineBreaks, TextError> {
    if (text->len() > usize(~Index{}) || rstd::str_::from_utf8(text->as_bytes()).is_err())
        return Err(TextError::InvalidValue);
    Index previous{};
    for (auto position : positions) {
        if (position <= previous || usize(position) > text->len() ||
            !text->is_char_boundary(usize(position)))
            return Err(TextError::InvalidValue);
        previous = position;
    }
    return Ok(TextLineBreaks(text, positions));
}

auto FontInstance::rasterize(Index glyph, Scalar scale, GlyphRasterOptions options) const
    -> Result<GlyphBitmap, TextError> {
    if (!finite(scale) || scale <= 0 || scale > 64 || !options.valid())
        return Err(TextError::InvalidValue);
    auto result = data_->rasterizer->rasterize(glyph, scale, options);
    if (result.is_err())
        return Err(result.unwrap_err());
    auto bitmap = rstd::move(result).unwrap();
    if (bitmap.scale != scale || !finite(bitmap.origin.x) || !finite(bitmap.origin.y) ||
        Serial(bitmap.width) * bitmap.height != bitmap.coverage.len().to_primitive())
        return Err(TextError::Raster);
    return Ok(rstd::move(bitmap));
}

auto FontInstance::rasterize_color(Index glyph, Scalar scale, GlyphRasterOptions options,
                                   GlyphForeground foreground) const
    -> Result<Option<ColorGlyphBitmap>, TextError> {
    if (!finite(scale) || scale <= 0 || scale > 64 || !options.valid())
        return Err(TextError::InvalidValue);
    auto result = data_->rasterizer->rasterize_color(glyph, scale, options, foreground);
    if (result.is_err())
        return Err(result.unwrap_err());
    auto bitmap = rstd::move(result).unwrap();
    if (bitmap && (bitmap->scale != scale || !finite(bitmap->origin.x) ||
                   !finite(bitmap->origin.y) || bitmap->rgba.len().to_primitive() % 4 != 0 ||
                   Serial(bitmap->width) * bitmap->height != bitmap->rgba.len().to_primitive() / 4))
        return Err(TextError::Raster);
    return Ok(rstd::move(bitmap));
}

auto TextLayout::create(TextLayoutData data, TextAllocator allocator)
    -> Result<TextLayout, TextError> {
    if (data.boundaries.present()) {
        if (data.boundaries.text() != data.text.as_str())
            return Err(TextError::InvalidValue);
    } else {
        auto boundaries = TextBoundaries::create(data.text.as_str(), allocator.clone());
        if (boundaries.is_err())
            return Err(boundaries.unwrap_err());
        data.boundaries = rstd::move(boundaries).unwrap();
    }
    data.text = {};
    return from_boundaries(rstd::move(data), rstd::move(allocator));
}

auto TextLayout::from_boundaries(TextLayoutData data, TextAllocator allocator)
    -> Result<TextLayout, TextError> {
    if (!data.boundaries.present())
        return Err(TextError::InvalidValue);
    auto text = data.boundaries.text();
    auto bytes = text->len().to_primitive();
    if (!data.logical.valid() || !data.ink.valid() || !finite(data.baseline) ||
        !finite(data.character_spacing) || !data.spacing.valid() ||
        (data.resolved_spacing.is_some() && !finite(*data.resolved_spacing)) ||
        (data.spacing != TextSpacing{} && data.resolved_spacing.is_none()) ||
        (data.font_size.is_some() && (!finite(*data.font_size) || *data.font_size < 0)) ||
        (data.line_height.is_some() && (!finite(*data.line_height) || *data.line_height < 0)) ||
        !valid_line_advance(data.line_advance, data.line_height.is_some()) ||
        data.line_height_alignment < TextLineHeightAlignment::Top ||
        data.line_height_alignment > TextLineHeightAlignment::Bottom ||
        !valid_hinting(data.hinting) || !detail::valid_tab_stop_distance(data.tab_stop_distance) ||
        data.lines.is_empty())
        return Err(TextError::InvalidValue);
    if (!data.inline_objects.matches(text) || !data.font_spans.matches(text) ||
        !data.line_breaks.matches(text))
        return Err(TextError::InvalidValue);
    if (data.hidden.is_some() &&
        (data.hidden->start > data.hidden->end || data.hidden->end != bytes ||
         !text->is_char_boundary(usize(data.hidden->start))))
        return Err(TextError::InvalidValue);
    Index missing{};
    for (const auto &glyph : data.glyphs) {
        if (usize(glyph.font) >= data.fonts.len() || usize(glyph.line) >= data.lines.len() ||
            (glyph.synthetic ? glyph.byte_start != glyph.byte_end
                             : glyph.byte_start >= glyph.byte_end) ||
            glyph.byte_end > bytes || !text->is_char_boundary(usize(glyph.byte_start)) ||
            !text->is_char_boundary(usize(glyph.byte_end)) || !finite(glyph.position.x) ||
            !finite(glyph.position.y) || !finite(glyph.advance) || !finite(glyph.x_offset))
            return Err(TextError::InvalidValue);
        if (glyph.synthetic && (data.hidden.is_none() || glyph.byte_start != data.hidden->start))
            return Err(TextError::InvalidValue);
        if (data.inline_objects.overlaps({glyph.byte_start, glyph.byte_end}))
            return Err(TextError::InvalidValue);
        if (glyph.missing)
            ++missing;
    }
    if (missing != data.missing_glyphs)
        return Err(TextError::InvalidValue);
    Index next_glyph{}, line_index{};
    for (const auto &line : data.lines) {
        if (!line.logical.valid() || !line.ink.valid() || !finite(line.baseline) ||
            !finite(line.ascent) || !finite(line.descent) || line.ascent < 0 || line.descent < 0 ||
            !finite(line.font_ascent) || !finite(line.font_descent) || line.font_ascent < 0 ||
            line.font_ascent > line.ascent || line.font_descent < 0 ||
            line.font_descent > line.descent || !finite(line.baseline - line.ascent) ||
            !finite(line.baseline + line.descent) || line.byte_start > line.byte_end ||
            line.byte_end > bytes || !text->is_char_boundary(usize(line.byte_start)) ||
            !text->is_char_boundary(usize(line.byte_end)) || line.glyph_start != next_glyph ||
            line.glyph_start > line.glyph_end || usize(line.glyph_end) > data.glyphs.len())
            return Err(TextError::InvalidValue);
        for (Index i = line.glyph_start; i < line.glyph_end; ++i) {
            const auto &glyph = data.glyphs[usize(i)];
            if (glyph.line != line_index || glyph.byte_start < line.byte_start ||
                glyph.byte_end > line.byte_end)
                return Err(TextError::InvalidValue);
        }
        next_glyph = line.glyph_end;
        ++line_index;
    }
    if (usize(next_glyph) != data.glyphs.len())
        return Err(TextError::InvalidValue);
    Index run_glyph{};
    for (const auto &run : data.runs) {
        if (usize(run.font) >= data.fonts.len() || usize(run.line) >= data.lines.len() ||
            run.byte_start > run.byte_end || run.byte_end > bytes ||
            !text->is_char_boundary(usize(run.byte_start)) ||
            !text->is_char_boundary(usize(run.byte_end)) || run.glyph_start != run_glyph ||
            run.glyph_end < run.glyph_start || usize(run.glyph_end) > data.glyphs.len())
            return Err(TextError::InvalidValue);
        const auto &line = data.lines[usize(run.line)];
        if (run.byte_start < line.byte_start || run.byte_end > line.byte_end ||
            run.glyph_start < line.glyph_start || run.glyph_end > line.glyph_end)
            return Err(TextError::InvalidValue);
        for (Index i = run.glyph_start; i < run.glyph_end; ++i) {
            const auto &glyph = data.glyphs[usize(i)];
            if (glyph.font != run.font || glyph.line != run.line ||
                glyph.byte_start < run.byte_start || glyph.byte_end > run.byte_end)
                return Err(TextError::InvalidValue);
        }
        run_glyph = run.glyph_end;
    }
    if (!data.runs.is_empty() && usize(run_glyph) != data.glyphs.len())
        return Err(TextError::InvalidValue);
    usize box_index{};
    auto objects = data.inline_objects.objects();
    for (usize i{}; i < objects.len(); ++i) {
        const auto &object = objects[i];
        if (data.hidden.is_some() && object.range.start >= data.hidden->start)
            break;
        if (box_index >= data.inline_boxes.len())
            return Err(TextError::InvalidValue);
        const auto &box = data.inline_boxes[box_index++];
        if (box.object != i.to_primitive() || usize(box.line) >= data.lines.len() ||
            !box.logical.valid() || !box.ink.valid())
            return Err(TextError::InvalidValue);
        if (box_index > usize(1) && box.line < data.inline_boxes[box_index - usize(2)].line)
            return Err(TextError::InvalidValue);
        const auto &line = data.lines[usize(box.line)];
        if (object.range.start < line.byte_start || object.range.end > line.byte_end ||
            box.logical.y != line.logical.y || box.logical.height != line.logical.height)
            return Err(TextError::InvalidValue);
    }
    if (box_index != data.inline_boxes.len())
        return Err(TextError::InvalidValue);
    return Ok(TextLayout(rstd::move(data), rstd::move(allocator)));
}

auto TextLayout::typographic_bounds() const -> Rect {
    auto bounds = logical_bounds();
    Scalar top = lines()[usize()].baseline - lines()[usize()].ascent;
    Scalar bottom = top;
    for (const auto &line : lines()) {
        top = rstd::cmp::min(top, line.baseline - line.ascent);
        bottom = rstd::cmp::max(bottom, line.baseline + line.descent);
    }
    return {bounds.x, top, bounds.width, bottom - top};
}

auto TextLayout::range_boxes(TextRange range) const -> Result<Vec<TextRangeBox>, TextError> {
    if (range.start > range.end || usize(range.end) > text()->len() ||
        !text()->is_char_boundary(usize(range.start)) ||
        !text()->is_char_boundary(usize(range.end)))
        return Err(TextError::InvalidIndex);
    Vec<TextRangeBox> result;
    if (range.start == range.end)
        return Ok(rstd::move(result));
    if (data_->value.hidden.is_some() && range.end > data_->value.hidden->start)
        range.end = data_->value.hidden->start;
    usize object_begin{};
    for (usize line_index{}; line_index < lines().len(); ++line_index) {
        const auto &line = lines()[line_index];
        if (range.start >= line.byte_end || range.end <= line.byte_start)
            continue;
        Vec<Rect> intervals;
        for (Index i = line.glyph_start; i < line.glyph_end; ++i) {
            const auto &glyph = glyphs()[usize(i)];
            if (glyph.synthetic || glyph.byte_start >= range.end || glyph.byte_end <= range.start)
                continue;
            auto start = glyph.position.x - glyph.x_offset;
            auto end = start + glyph.advance;
            auto left = rstd::cmp::min(start, end), right = rstd::cmp::max(start, end);
            Rect bounds{left, line.logical.y, right - left, line.logical.height};
            if (!bounds.valid())
                return Err(TextError::Layout);
            if (bounds.width > 0 && bounds.height > 0)
                intervals.push(rstd::move(bounds));
        }
        auto boxes = inline_boxes();
        while (object_begin < boxes.len() && boxes[object_begin].line < line_index.to_primitive())
            ++object_begin;
        for (auto i = object_begin; i < boxes.len() && boxes[i].line == line_index.to_primitive();
             ++i) {
            auto object_range = inline_objects().objects()[usize(boxes[i].object)].range;
            if (object_range.start < range.end && object_range.end > range.start &&
                boxes[i].logical.width > 0 && boxes[i].logical.height > 0)
                intervals.push(Rect(boxes[i].logical));
        }
        rstd::slice_::sort_unstable_by(
            intervals.as_mut_slice().as_mut_ref(),
            [](const Rect &left, const Rect &right) { return left.x < right.x; });
        for (auto bounds : intervals) {
            if (!result.is_empty()) {
                auto &previous = result[result.len() - usize(1)];
                auto right = previous.bounds.x + previous.bounds.width;
                auto tolerance = __DBL_EPSILON__ * 8 *
                                 rstd::cmp::max(1.0, rstd::cmp::max(__builtin_fabs(right),
                                                                    __builtin_fabs(bounds.x)));
                if (previous.line == line_index.to_primitive() && bounds.x <= right + tolerance) {
                    previous.bounds.width =
                        rstd::cmp::max(previous.bounds.x + previous.bounds.width,
                                       bounds.x + bounds.width) -
                        previous.bounds.x;
                    if (!previous.bounds.valid())
                        return Err(TextError::Layout);
                    continue;
                }
            }
            result.push(
                TextRangeBox{static_cast<Index>(line_index.to_primitive()), bounds, line.baseline});
        }
    }
    return Ok(rstd::move(result));
}

auto TextLayout::hit(Point point) const -> Result<TextHit, TextError> {
    if (!finite(point.x) || !finite(point.y))
        return Err(TextError::InvalidValue);
    auto result = data_->value.queries->hit(point);
    if (result.is_ok() && (!text()->is_char_boundary(usize(result.unwrap().byte_index)) ||
                           (result.unwrap().affinity != TextAffinity::Downstream &&
                            result.unwrap().affinity != TextAffinity::Upstream)))
        return Err(TextError::Layout);
    return result;
}

auto TextLayout::caret(Index byte_index, TextAffinity affinity) const
    -> Result<TextCaret, TextError> {
    if (affinity != TextAffinity::Downstream && affinity != TextAffinity::Upstream)
        return Err(TextError::InvalidValue);
    if (!text()->is_char_boundary(usize(byte_index)))
        return Err(TextError::InvalidIndex);
    auto result = data_->value.queries->caret(byte_index, affinity);
    if (result.is_ok() && !result.unwrap().bounds.valid())
        return Err(TextError::Layout);
    return result;
}

auto TextLayout::caret_grapheme(Index byte_index, TextAffinity affinity) const
    -> Result<TextCaret, TextError> {
    if (!boundaries().contains(byte_index))
        return Err(TextError::InvalidIndex);
    return caret(byte_index, affinity);
}

auto TextLayout::hit_grapheme(Point point) const -> Result<TextHit, TextError> {
    auto result = hit(point);
    if (result.is_err())
        return result;
    auto found = result.unwrap();
    auto before = boundaries().snap(found.byte_index, TextBoundaryBias::Before);
    auto after = boundaries().snap(found.byte_index, TextBoundaryBias::After);
    if (before.is_err() || after.is_err())
        return Err(TextError::Layout);
    if (before.unwrap() == after.unwrap())
        return result;
    auto left = caret(before.unwrap(), found.affinity),
         right = caret(after.unwrap(), found.affinity);
    if (left.is_err() || right.is_err())
        return Err(TextError::Layout);
    auto distance = [&](Rect rect) {
        auto x = point.x - rect.x, y = point.y - rect.y - rect.height / 2;
        return x * x + y * y;
    };
    found.byte_index = distance(left.unwrap().bounds) <= distance(right.unwrap().bounds)
                           ? before.unwrap()
                           : after.unwrap();
    return Ok(found);
}
} // namespace vectext
