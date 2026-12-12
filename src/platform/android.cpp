module vectext;
import :platform.android;
import :layout;
import :ffi.android;

namespace vectext::android {
using namespace rstd::prelude;

auto make_config(bool system, ref<str> path) -> Result<Config, TextError> {
    if (!path->is_empty())
        return Err(TextError::Unsupported);
    return Ok(Config{system});
}

auto copy_pattern(const Pattern &pattern) -> Pattern {
    Pattern result{String::make(pattern.path.as_str()), pattern.index, pattern.weight,
                   pattern.italic};
    for (auto axis : pattern.axes)
        result.axes.push(FontVariation(axis));
    return result;
}

auto same_pattern(const Pattern &a, const Pattern &b) -> bool {
    if (a.path.as_str() != b.path.as_str() || a.index != b.index || a.weight != b.weight ||
        a.italic != b.italic || a.axes.len() != b.axes.len())
        return false;
    for (usize i{}; i < a.axes.len(); ++i)
        if (a.axes[i] != b.axes[i])
            return false;
    return true;
}

auto system_match(const Config &config, TextRequest request, Index cp)
    -> Result<Pattern, TextError> {
    if (!config.system || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
        return Err(TextError::InvalidValue);
    auto family = terminated(request.family);
    auto language = terminated(request.language);
    ::ffi::Matcher matcher(::ffi::AFontMatcher_create());
    if (!matcher)
        return Err(TextError::Font);
    ::ffi::AFontMatcher_setStyle(matcher.get(), rstd::uint16_t(request.resolved_weight()),
                                 request.italic);
    ::ffi::AFontMatcher_setLocales(matcher.get(), language.as_slice().as_raw_ptr());
    rstd::uint16_t text[2]{};
    unsigned count = 1;
    if (cp < 0x10000)
        text[0] = rstd::uint16_t(cp);
    else {
        auto scalar = cp - 0x10000;
        text[0] = rstd::uint16_t(0xd800 + (scalar >> 10));
        text[1] = rstd::uint16_t(0xdc00 + (scalar & 0x3ff));
        count = 2;
    }
    ::ffi::Font font(::ffi::AFontMatcher_match(matcher.get(), family.as_slice().as_raw_ptr(), text,
                                               count, nullptr));
    if (!font)
        return Err(TextError::Font);
    auto raw_path = ::ffi::AFont_getFontFilePath(font.get());
    auto index = ::ffi::AFont_getCollectionIndex(font.get());
    if (!raw_path || index > ~Index{})
        return Err(TextError::Font);
    Pattern result{String::make(string_view(raw_path)), Index(index),
                   ::ffi::AFont_getWeight(font.get()), ::ffi::AFont_isItalic(font.get())};
    auto axes = ::ffi::AFont_getAxisCount(font.get());
    if (axes > 4096)
        return Err(TextError::Limit);
    for (rstd::uint32_t i{}; i < axes; ++i) {
        auto value = Scalar(::ffi::AFont_getAxisValue(font.get(), i));
        if (!finite(value))
            return Err(TextError::Font);
        result.axes.push({::ffi::AFont_getAxisTag(font.get(), i), value});
    }
    return Ok(rstd::move(result));
}

auto source_bytes(const SourceData &source) -> Serial { return source.bytes.len().to_primitive(); }
auto source_weight(const SourceData &source) -> unsigned {
    for (auto axis : source.pattern.axes)
        if (axis.tag == font_axis_tag('w', 'g', 'h', 't') && axis.value >= 1 && axis.value <= 1000)
            return unsigned(axis.value + 0.5);
    return source.pattern.weight;
}

auto source_axes(const SourceData &source) -> Result<Vec<FontAxis>, TextError> {
    auto axes = Vec<FontAxis>::from(source.metadata.axes.as_slice());
    for (auto &axis : axes)
        for (auto coordinate : source.pattern.axes)
            if (coordinate.tag == axis.tag)
                axis.default_value = coordinate.value;
    return Ok(rstd::move(axes));
}

auto initialize(Face &face, const SourceData &source, Scalar size, TextLimits limits,
                slice<FontVariation> variations) -> Result<empty, TextError> {
    if (variations.is_empty())
        return face.configure(source, size, limits, source.pattern.axes.as_slice());
    if (source.pattern.axes.is_empty())
        return face.configure(source, size, limits, variations);
    auto coordinates = Vec<FontVariation>::from(variations);
    for (auto axis : source.pattern.axes) {
        bool overridden{};
        for (auto coordinate : variations)
            overridden |= coordinate.tag == axis.tag;
        if (!overridden)
            coordinates.push(FontVariation(axis));
    }
    return face.configure(source, size, limits, coordinates.as_slice());
}
} // namespace vectext::android
