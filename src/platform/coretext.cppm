module vectext:platform.coretext;
import :font;
import :layout;
import :platform.common;
import :types;
import vectext.ffi.owner;
import vectext.ffi.corefoundation;
import vectext.ffi.coretext;
import vectext.ffi.coregraphics;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace vectext::coretext {
namespace cf = ffi::corefoundation;
namespace ct = ffi::coretext;
namespace cg = ffi::coregraphics;
template <class T> using Owned = ffi::Owner<rstd::mtp::rm_ptr<T>, cf::CFRelease>;
using Pattern = Owned<ct::CTFontDescriptorRef>;
using NativeFont = Owned<ct::CTFontRef>;

auto cf_string(ref<str> value) -> Owned<cf::CFStringRef> {
    return Owned<cf::CFStringRef>(cf::CFStringCreateWithBytes(
        cf::kCFAllocatorDefault,
        reinterpret_cast<const unsigned char *>(value->as_bytes().as_raw_ptr()),
        value->len().to_primitive(), cf::kCFStringEncodingUTF8, false));
}
auto string(cf::CFStringRef value) -> String {
    if (!value)
        return String();
    auto length = cf::CFStringGetMaximumSizeForEncoding(cf::CFStringGetLength(value),
                                                        cf::kCFStringEncodingUTF8);
    if (length < 0)
        return String();
    Vec<char> bytes;
    bytes.resize(usize(length + 1), '\0');
    if (!cf::CFStringGetCString(value, bytes.as_mut_slice().as_raw_ptr(), length + 1,
                                cf::kCFStringEncodingUTF8))
        return String();
    return String::make(string_view(bytes.as_slice().as_raw_ptr()));
}
auto retain(ct::CTFontDescriptorRef value) -> Pattern {
    return Pattern(static_cast<ct::CTFontDescriptorRef>(cf::CFRetain(value)));
}
struct SourceData {
    TextBuffer<u8> bytes;
    Index index{};
    String name, family;
    unsigned traits{}, weight{};
    Owned<cf::CFDataRef> data;
    Pattern pattern;
};
auto source_metadata(SourceData &source) -> Result<empty, TextError> {
    NativeFont font(ct::CTFontCreateWithFontDescriptor(source.pattern.get(), 16, nullptr));
    if (!font)
        return Err(TextError::Font);
    Owned<cf::CFStringRef> name(ct::CTFontCopyFullName(font.get()));
    Owned<cf::CFStringRef> family(ct::CTFontCopyFamilyName(font.get()));
    source.name = string(name.get());
    source.family = string(family.get());
    source.traits = ct::CTFontGetSymbolicTraits(font.get());
    source.weight = source.traits & ct::kCTFontBoldTrait ? 700 : 400;
    Owned<cf::CFDataRef> os2(ct::CTFontCopyTable(font.get(), font_axis_tag('O', 'S', '/', '2'),
                                                 ct::kCTFontTableOptionNoOptions));
    if (os2 && cf::CFDataGetLength(os2.get()) >= 6) {
        const auto *bytes = cf::CFDataGetBytePtr(os2.get());
        const unsigned weight = (unsigned(bytes[4]) << 8) | bytes[5];
        if (weight >= 1 && weight <= 1000)
            source.weight = weight;
    }
    return Ok(empty{});
}
struct Config;
auto parse_source(Config &, TextBuffer<u8> bytes, Index index, ref<str>)
    -> Result<SourceData, TextError> {
    SourceData source;
    source.bytes = rstd::move(bytes);
    source.index = index;
    // The descriptor and CFData are destroyed before the backing bytes.
    source.data.reset(cf::CFDataCreateWithBytesNoCopy(
        cf::kCFAllocatorDefault,
        reinterpret_cast<const unsigned char *>(source.bytes.as_slice().as_raw_ptr()),
        source.bytes.len().to_primitive(), cf::kCFAllocatorNull));
    if (!source.data)
        return Err(TextError::Font);
    Owned<cf::CFArrayRef> descriptors(
        ct::CTFontManagerCreateFontDescriptorsFromData(source.data.get()));
    if (!descriptors || index >= cf::CFArrayGetCount(descriptors.get()))
        return Err(TextError::Font);
    source.pattern = retain(
        static_cast<ct::CTFontDescriptorRef>(cf::CFArrayGetValueAtIndex(descriptors.get(), index)));
    auto status = source_metadata(source);
    if (status.is_err())
        return Err(status.unwrap_err());
    return Ok(rstd::move(source));
}
struct CachedMatch {
    String family, language;
    unsigned weight{};
    bool italic{};
    Vec<Pattern> patterns;
};
struct Config {
    bool system{};
    Vec<CachedMatch> matches;
};
auto make_config(bool system, ref<str> path) -> Result<Config, TextError> {
    if (!path->is_empty())
        return Err(TextError::Unsupported);
    return Ok(Config{system, {}});
}
auto generic_family(ref<str> family) -> ref<str> {
    if (family->is_empty() || family == "sans-serif"_str)
        return "Helvetica"_str;
    if (family == "serif"_str)
        return "Times"_str;
    if (family == "monospace"_str)
        return "Menlo"_str;
    return family;
}
constexpr auto weight_trait(unsigned weight) -> double {
    // Interpolate the NSFontWeight stops for CoreText's normalized trait.
    constexpr double stops[]{-1, -.8, -.6, -.4, 0, .23, .30, .40, .56, .62, 1};
    const auto index = weight / 100;
    if (index >= 10)
        return stops[10];
    return stops[index] + (stops[index + 1] - stops[index]) * (weight % 100) / 100;
}
auto system_patterns(Config &config, TextRequest request) -> Result<Vec<Pattern>, TextError> {
    const auto requested = request.resolved_weight();
    for (auto &cached : config.matches) {
        if (cached.family.as_str() != request.family ||
            cached.language.as_str() != request.language || cached.weight != requested ||
            cached.italic != request.italic)
            continue;
        Vec<Pattern> result;
        for (auto &pattern : cached.patterns)
            result.push(retain(pattern.get()));
        return Ok(rstd::move(result));
    }
    auto family = cf_string(generic_family(request.family));
    const auto weight = weight_trait(requested);
    const double slant = request.italic ? .07 : 0;
    Owned<cf::CFNumberRef> weight_value(
        cf::CFNumberCreate(cf::kCFAllocatorDefault, cf::kCFNumberDoubleType, &weight));
    Owned<cf::CFNumberRef> slant_value(
        cf::CFNumberCreate(cf::kCFAllocatorDefault, cf::kCFNumberDoubleType, &slant));
    if (!family || !weight_value || !slant_value)
        return Err(TextError::Font);
    const void *trait_keys[]{ct::kCTFontWeightTrait, ct::kCTFontSlantTrait},
        *trait_values[]{weight_value.get(), slant_value.get()};
    Owned<cf::CFDictionaryRef> trait_dict(cf::CFDictionaryCreate(
        cf::kCFAllocatorDefault, trait_keys, trait_values, 2, &cf::kCFTypeDictionaryKeyCallBacks,
        &cf::kCFTypeDictionaryValueCallBacks));
    const void *keys[]{ct::kCTFontFamilyNameAttribute, ct::kCTFontTraitsAttribute},
        *values[]{family.get(), trait_dict.get()};
    if (!trait_dict)
        return Err(TextError::Font);
    Owned<cf::CFDictionaryRef> attributes(cf::CFDictionaryCreate(
        cf::kCFAllocatorDefault, keys, values, 2, &cf::kCFTypeDictionaryKeyCallBacks,
        &cf::kCFTypeDictionaryValueCallBacks));
    if (!attributes)
        return Err(TextError::Font);
    Pattern descriptor(ct::CTFontDescriptorCreateWithAttributes(attributes.get()));
    if (!descriptor)
        return Err(TextError::Font);
    NativeFont font(ct::CTFontCreateWithFontDescriptor(descriptor.get(), 16, nullptr));
    if (!font)
        return Err(TextError::Font);
    auto language = cf_string(request.language);
    const void *languages[]{language.get()};
    Owned<cf::CFArrayRef> preferences;
    if (!request.language->is_empty()) {
        if (!language)
            return Err(TextError::Font);
        preferences.reset(
            cf::CFArrayCreate(cf::kCFAllocatorDefault, languages, 1, &cf::kCFTypeArrayCallBacks));
        if (!preferences)
            return Err(TextError::Font);
    }
    Owned<cf::CFArrayRef> cascade(
        ct::CTFontCopyDefaultCascadeListForLanguages(font.get(), preferences.get()));
    Vec<Pattern> patterns;
    Pattern primary(ct::CTFontCopyFontDescriptor(font.get()));
    if (!primary)
        return Err(TextError::Font);
    patterns.push(rstd::move(primary));
    if (cascade) {
        for (cf::CFIndex i = 0;
             i < cf::CFArrayGetCount(cascade.get()) && patterns.len() < usize(4096); ++i) {
            auto next =
                static_cast<ct::CTFontDescriptorRef>(cf::CFArrayGetValueAtIndex(cascade.get(), i));
            bool duplicate{};
            for (auto &entry : patterns)
                duplicate |= cf::CFEqual(entry.get(), next);
            if (!duplicate)
                patterns.push(retain(next));
        }
    }
    Vec<Pattern> result;
    for (auto &pattern : patterns)
        result.push(retain(pattern.get()));
    // Bound metadata retained independently of the font instance cache.
    if (config.matches.len() >= usize(64))
        config.matches.remove(usize());
    config.matches.push(CachedMatch{String::make(request.family), String::make(request.language),
                                    requested, request.italic, rstd::move(patterns)});
    return Ok(rstd::move(result));
}
struct Face {
    NativeFont font;
    Scalar size{}, ascent{}, descent{}, height{};
    TextLimits limits;
    bool color_capable{};
    auto has_color_glyphs() const -> bool { return color_capable; }
    auto glyph_color(Index) const -> GlyphColor {
        return color_capable ? GlyphColor::Unsupported : GlyphColor::Monochrome;
    }
    auto glyph(Index codepoint) -> Index {
        cf::UniChar chars[2]{};
        cg::CGGlyph glyphs[2]{};
        cf::CFIndex count = 1;
        if (codepoint <= 0xffff)
            chars[0] = static_cast<cf::UniChar>(codepoint);
        else {
            chars[0] = static_cast<cf::UniChar>(0xd800 + ((codepoint - 0x10000) >> 10));
            chars[1] = static_cast<cf::UniChar>(0xdc00 + ((codepoint - 0x10000) & 0x3ff));
            count = 2;
        }
        ct::CTFontGetGlyphsForCharacters(font.get(), chars, glyphs, count);
        return glyphs[0];
    }
    auto font_table(Index tag) -> Result<Vec<unsigned char>, TextError> {
        Owned<cf::CFDataRef> data(
            ct::CTFontCopyTable(font.get(), tag, ct::kCTFontTableOptionNoOptions));
        if (!data)
            return Ok(Vec<unsigned char>{});
        const auto size = static_cast<Serial>(cf::CFDataGetLength(data.get()));
        if (!size)
            return Ok(Vec<unsigned char>{});
        if (size > limits.font_bytes || size > ~Index{})
            return Err(TextError::Limit);
        return Ok(Vec<unsigned char>::from(
            slice<unsigned char>::from_raw_parts(cf::CFDataGetBytePtr(data.get()), usize(size))));
    }
    auto current_variations() -> Result<Vec<FontVariation>, TextError> {
        Vec<FontVariation> result;
        Owned<cf::CFDictionaryRef> coordinates(ct::CTFontCopyVariation(font.get()));
        if (!coordinates)
            return Ok(rstd::move(result));
        const auto count = cf::CFDictionaryGetCount(coordinates.get());
        if (!count)
            return Ok(rstd::move(result));
        if (count > 4096)
            return Err(TextError::Limit);
        Vec<const void *> keys, values;
        keys.resize(usize(count), nullptr);
        values.resize(usize(count), nullptr);
        cf::CFDictionaryGetKeysAndValues(coordinates.get(), keys.as_mut_slice().as_raw_ptr(),
                                         values.as_mut_slice().as_raw_ptr());
        result.reserve(usize(count));
        for (usize i{}; i < usize(count); ++i) {
            rstd::int64_t tag{};
            Scalar value{};
            if (!cf::CFNumberGetValue(static_cast<cf::CFNumberRef>(keys[i]),
                                      cf::kCFNumberSInt64Type, &tag) ||
                !cf::CFNumberGetValue(static_cast<cf::CFNumberRef>(values[i]),
                                      cf::kCFNumberDoubleType, &value) ||
                tag < 0 || tag > ~Index{} || !finite(value))
                return Err(TextError::Font);
            result.push({Index(tag), value});
        }
        return Ok(rstd::move(result));
    }
    auto measure(Index index) -> Result<GlyphMetrics, TextError> {
        if (index >= ct::CTFontGetGlyphCount(font.get()))
            return Err(TextError::InvalidIndex);
        auto glyph = static_cast<cg::CGGlyph>(index);
        cg::CGSize advance{};
        ct::CTFontGetAdvancesForGlyphs(font.get(), ct::kCTFontOrientationHorizontal, &glyph,
                                       &advance, 1);
        auto bounds = ct::CTFontGetBoundingRectsForGlyphs(
            font.get(), ct::kCTFontOrientationHorizontal, &glyph, nullptr, 1);
        return Ok(GlyphMetrics{advance.width,
                               {bounds.origin.x, -bounds.origin.y - bounds.size.height,
                                bounds.size.width, bounds.size.height}});
    }
    auto empty_glyph(Index index) -> Result<empty, TextError> {
        if (color_capable)
            return Err(TextError::Unsupported);
        auto metrics = measure(index);
        if (metrics.is_err())
            return Err(metrics.unwrap_err());
        if (metrics->ink.width > 0 && metrics->ink.height > 0)
            return Err(TextError::Unsupported);
        return Ok(empty{});
    }
    auto outline(Index index, const TextAllocator &allocator) -> Result<GlyphOutline, TextError> {
        if (index >= ct::CTFontGetGlyphCount(font.get()))
            return Err(TextError::InvalidIndex);
        ffi::Owner<rstd::mtp::rm_ptr<cg::CGPathRef>, cg::CGPathRelease> path(
            ct::CTFontCreatePathForGlyph(font.get(), static_cast<cg::CGGlyph>(index), nullptr));
        if (!path || cg::CGPathIsEmpty(path.get())) {
            auto status = empty_glyph(index);
            if (status.is_err())
                return Err(status.unwrap_err());
            return Ok(GlyphOutline{});
        }
        GlyphOutlineBuilder builder(allocator);
        cg::CGPathApply(path.get(), &builder, [](void *data, const cg::CGPathElement *element) {
            auto &output = *static_cast<GlyphOutlineBuilder *>(data);
            auto point = [element](unsigned index) {
                const auto value = element->points[index];
                return Point{value.x, -value.y};
            };
            switch (element->type) {
            case cg::kCGPathElementMoveToPoint:
                output.move(point(0));
                break;
            case cg::kCGPathElementAddLineToPoint:
                output.line(point(0));
                break;
            case cg::kCGPathElementAddQuadCurveToPoint:
                output.quadratic(point(0), point(1));
                break;
            case cg::kCGPathElementAddCurveToPoint:
                output.cubic(point(0), point(1), point(2));
                break;
            case cg::kCGPathElementCloseSubpath:
                output.close();
                break;
            }
        });
        return builder.finish();
    }
    auto rasterize(Index index, Scalar scale, const TextAllocator &allocator)
        -> Result<GlyphBitmap, TextError> {
        if (index >= ct::CTFontGetGlyphCount(font.get()))
            return Err(TextError::InvalidIndex);
        auto transform = cg::CGAffineTransformMakeScale(scale, scale);
        ffi::Owner<rstd::mtp::rm_ptr<cg::CGPathRef>, cg::CGPathRelease> path(
            ct::CTFontCreatePathForGlyph(font.get(), static_cast<cg::CGGlyph>(index), &transform));
        if (!path || cg::CGPathIsEmpty(path.get())) {
            auto status = empty_glyph(index);
            if (status.is_err())
                return Err(status.unwrap_err());
            return Ok(GlyphBitmap{0, 0, {}, scale, {}});
        }
        auto bounds = cg::CGPathGetPathBoundingBox(path.get());
        Scalar left = __builtin_floor(bounds.origin.x), bottom = __builtin_floor(bounds.origin.y);
        Scalar top = __builtin_ceil(bounds.origin.y + bounds.size.height);
        Scalar width = __builtin_ceil(bounds.origin.x + bounds.size.width) - left,
               height = top - bottom;
        if (!finite(left) || !finite(bottom) || !finite(top) || !finite(width) || !finite(height) ||
            width < 0 || height < 0)
            return Err(TextError::Raster);
        if (width > limits.bitmap_extent || height > limits.bitmap_extent ||
            width * height > limits.bitmap_bytes)
            return Err(TextError::Limit);
        GlyphBitmap result{static_cast<Index>(width),
                           static_cast<Index>(height),
                           {left, -top},
                           scale,
                           TextBuffer<unsigned char>(allocator.clone())};
        if (!result.width || !result.height)
            return Ok(rstd::move(result));
        result.coverage.resize(usize(result.width) * usize(result.height), 0);
        ffi::Owner<rstd::mtp::rm_ptr<cg::CGColorSpaceRef>, cg::CGColorSpaceRelease> colors(
            cg::CGColorSpaceCreateDeviceGray());
        if (!colors)
            return Err(TextError::Raster);
        ffi::Owner<rstd::mtp::rm_ptr<cg::CGContextRef>, cg::CGContextRelease> context(
            cg::CGBitmapContextCreate(result.coverage.as_mut_slice().as_raw_ptr(), result.width,
                                      result.height, 8, result.width, colors.get(),
                                      cg::kCGImageAlphaNone));
        if (!context)
            return Err(TextError::Raster);
        cg::CGContextSetAllowsAntialiasing(context.get(), true);
        cg::CGContextSetShouldAntialias(context.get(), true);
        cg::CGContextSetGrayFillColor(context.get(), 1, 1);
        cg::CGContextTranslateCTM(context.get(), -left, -bottom);
        cg::CGContextAddPath(context.get(), path.get());
        cg::CGContextFillPath(context.get());
        return Ok(rstd::move(result));
    }
};
auto source_bytes(const SourceData &source) -> Serial { return source.bytes.len().to_primitive(); }
auto source_weight(const SourceData &source) -> unsigned { return source.weight; }
auto source_axes(const SourceData &source) -> Result<Vec<FontAxis>, TextError> {
    NativeFont font(ct::CTFontCreateWithFontDescriptor(source.pattern.get(), 16, nullptr));
    if (!font)
        return Err(TextError::Font);
    Owned<cf::CFArrayRef> axes(ct::CTFontCopyVariationAxes(font.get()));
    Vec<FontAxis> result;
    if (!axes)
        return Ok(rstd::move(result));
    auto count = cf::CFArrayGetCount(axes.get());
    if (count > 4096)
        return Err(TextError::Limit);
    Owned<cf::CFDictionaryRef> selected(ct::CTFontCopyVariation(font.get()));
    for (cf::CFIndex i{}; i < count; ++i) {
        auto item = static_cast<cf::CFDictionaryRef>(cf::CFArrayGetValueAtIndex(axes.get(), i));
        if (!item)
            return Err(TextError::Font);
        auto identifier = static_cast<cf::CFNumberRef>(
            cf::CFDictionaryGetValue(item, ct::kCTFontVariationAxisIdentifierKey));
        rstd::int64_t tag{};
        if (!identifier || !cf::CFNumberGetValue(identifier, cf::kCFNumberSInt64Type, &tag) ||
            tag < 0 || tag > ~Index{})
            return Err(TextError::Font);
        FontAxis axis{Index(tag)};
        auto read = [&](cf::CFStringRef key, double &value) {
            auto number = static_cast<cf::CFNumberRef>(cf::CFDictionaryGetValue(item, key));
            return number && cf::CFNumberGetValue(number, cf::kCFNumberDoubleType, &value);
        };
        if (!read(ct::kCTFontVariationAxisMinimumValueKey, axis.minimum) ||
            !read(ct::kCTFontVariationAxisMaximumValueKey, axis.maximum) ||
            !read(ct::kCTFontVariationAxisDefaultValueKey, axis.default_value))
            return Err(TextError::Font);
        if (selected) {
            auto current =
                static_cast<cf::CFNumberRef>(cf::CFDictionaryGetValue(selected.get(), identifier));
            if (current &&
                !cf::CFNumberGetValue(current, cf::kCFNumberDoubleType, &axis.default_value))
                return Err(TextError::Font);
        }
        result.push(FontAxis(axis));
    }
    return Ok(rstd::move(result));
}
auto initialize(Face &face, const SourceData &source, Scalar size, TextLimits limits,
                slice<FontVariation> variations) -> Result<empty, TextError> {
    auto descriptor = retain(source.pattern.get());
    for (auto coordinate : variations) {
        const auto tag = rstd::int64_t(coordinate.tag);
        Owned<cf::CFNumberRef> identifier(
            cf::CFNumberCreate(cf::kCFAllocatorDefault, cf::kCFNumberSInt64Type, &tag));
        if (!identifier)
            return Err(TextError::Font);
        descriptor.reset(ct::CTFontDescriptorCreateCopyWithVariation(
            descriptor.get(), identifier.get(), coordinate.value));
        if (!descriptor)
            return Err(TextError::Font);
    }
    face.font.reset(ct::CTFontCreateWithFontDescriptor(descriptor.get(), size, nullptr));
    if (!face.font)
        return Err(TextError::Font);
    constexpr Index color_tables[]{
        font_axis_tag('C', 'O', 'L', 'R'), font_axis_tag('C', 'B', 'D', 'T'),
        font_axis_tag('s', 'b', 'i', 'x'), font_axis_tag('S', 'V', 'G', ' ')};
    for (auto table : color_tables) {
        Owned<cf::CFDataRef> data(
            ct::CTFontCopyTable(face.font.get(), table, ct::kCTFontTableOptionNoOptions));
        if (data) {
            face.color_capable = true;
            break;
        }
    }
    face.size = size;
    face.limits = limits;
    face.ascent = ct::CTFontGetAscent(face.font.get());
    face.descent = ct::CTFontGetDescent(face.font.get());
    face.height = face.ascent + face.descent + ct::CTFontGetLeading(face.font.get());
    return Ok(empty{});
}
} // namespace vectext::coretext
