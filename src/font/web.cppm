module;
#include <rstd/macro.hpp>
module vectext:font.web;
import :font.cache;
import :font.types;
import :font.web_outline;
import :layout;
import :platform.common;
import :platform.web;
import :types;
import liunicode;
import rstd;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace vectext {
using rstd::sync::Arc;
namespace platform {
using Config = Arc<rstd::sync::Mutex<TextCanvas>>;
auto make_config(bool system, ref<str> file) -> Result<Config, TextError> {
    if (!system || !file->is_empty())
        return Err(TextError::Unsupported);
    auto canvas = rstd_try(TextCanvas::create());
    return Ok(Config::make(rstd::move(canvas)));
}
} // namespace platform

struct WebGlyph {
    String text;
    CanvasMetrics metrics;
};
auto emoji_presentation(ref<str> text) -> bool {
    constexpr u16 epres[]{u16('E'), u16('P'), u16('r'), u16('e'), u16('s')};
    static const auto emoji = liunicode::property(liunicode::PropertyGroup::Binary,
                                                  slice<u16>::from_raw_parts(epres, usize(5)))
                                  .unwrap();
    bool color{};
    for (auto scalar : text->chars()) {
        const auto cp = scalar.to_primitive();
        if (cp == 0xfe0e || cp == 0xfe0f)
            return cp == 0xfe0f;
        color |= emoji.contains(cp);
    }
    return color;
}
struct Cluster {
    Index glyph;
    CanvasMetrics metrics;
};
struct Font {
    static constexpr Index compound = 0x110000;
    Serial id{new_identity()}, revision;
    String family, css;
    Scalar size{}, ascent{}, descent{}, height{};
    FontWidths widths;
    auto line_extents(TextLineMetrics) const -> LineExtents { return {ascent, descent, height}; }
    TextAllocator allocator;
    TextLimits limits;
    platform::Config canvas;
    mutable rstd::collections::BTreeMap<Index, WebGlyph> glyphs;
    mutable rstd::collections::BTreeMap<String, Index> clusters;
    mutable rstd::collections::BTreeMap<Serial, Scalar> kern;
    mutable Serial bytes{};

    Font(Serial revision, String family, String css, Scalar size, TextAllocator allocator,
         TextLimits limits, platform::Config canvas)
        : revision(revision), family(rstd::move(family)), css(rstd::move(css)), size(size),
          allocator(rstd::move(allocator)), limits(limits), canvas(rstd::move(canvas)) {}

    auto initialize() -> Result<empty, TextError> {
        if (!size)
            return Ok(empty{});
        const auto metrics = rstd_try(canvas->lock().unwrap()->measure({css.as_str(), "Mg"_str}));
        ascent = metrics.ascent;
        descent = metrics.descent;
        if (ascent + descent <= 0) {
            ascent = size * .8;
            descent = size - ascent;
        }
        height = ascent + descent;
        return Ok(empty{});
    }

    auto glyph(Index code) const -> Index { return code; }
    auto insert(Index code, String text) const -> Result<CanvasMetrics, TextError> {
        if (text.len().to_primitive() > limits.font_bytes - bytes)
            return Err(TextError::Limit);
        CanvasMetrics metrics;
        if (size)
            metrics = rstd_try(canvas->lock().unwrap()->measure({css.as_str(), text.as_str()}));
        bytes += text.len().to_primitive();
        glyphs.insert(code, WebGlyph{rstd::move(text), metrics});
        return Ok(rstd::move(metrics));
    }
    auto measure(Index code) const -> Result<CanvasMetrics, TextError> {
        if (auto value = glyphs.get(code))
            return Ok(CanvasMetrics((*value)->metrics));
        if (code >= compound)
            return Err(TextError::InvalidIndex);
        String text;
        text.push(static_cast<char32_t>(code));
        return insert(code, rstd::move(text));
    }
    auto measure(Index code, const TextRequest &) const -> Result<CanvasMetrics, TextError> {
        return measure(code);
    }
    auto cluster(ref<str> text) const -> Result<Cluster, TextError> {
        if (auto code = clusters.get(text))
            return Ok(Cluster{**code, glyphs.get(**code).unwrap()->metrics});
        auto code = compound + Index(clusters.len().to_primitive());
        auto metrics = rstd_try(insert(code, String::make(text)));
        clusters.insert(String::make(text), code);
        return Ok(Cluster{code, metrics});
    }
    auto kerning(Index left, Index right, ref<str> pair) const -> Result<Scalar, TextError> {
        const auto key = (Serial(left) << 32) | right;
        if (auto adjustment = kern.get(key))
            return Ok(Scalar(**adjustment));
        const auto metrics = rstd_try(canvas->lock().unwrap()->measure({css.as_str(), pair}));
        const auto first = glyphs.get(left).unwrap()->metrics.advance;
        const auto second = glyphs.get(right).unwrap()->metrics.advance;
        auto adjustment = metrics.advance - first - second;
        if (first + adjustment < 0 || !finite(adjustment))
            return Err(TextError::Font);
        if (kern.len() < usize(limits.glyphs))
            kern.insert(key, adjustment);
        return Ok(rstd::move(adjustment));
    }
};

struct Collection {
    TextLimits limits;
    TextAllocator allocator;
    platform::Config config;
    FontStats counters{.revision = new_identity()};
    FontCache<Font> fonts;

    Collection(bool, String, TextLimits limits, TextAllocator allocator, platform::Config config)
        : limits(limits), allocator(rstd::move(allocator)), config(rstd::move(config)),
          fonts(this->allocator) {}
    auto source_bytes() const -> Serial { return 0; }
    void clear_cache() { fonts.clear(); }
    auto make_config() const -> Result<platform::Config, TextError> {
        return platform::make_config(true, ""_str);
    }
};
struct ResolvedGlyph {
    Arc<Font> font;
    Index glyph;
    bool missing;
    CanvasMetrics metrics;
};
struct FontResolver {
    Arc<Font> primary;
    auto resolve(Collection &, Index code) -> Result<ResolvedGlyph, TextError> {
        auto measured = rstd_try(primary->measure(code));
        return Ok(ResolvedGlyph{primary.clone(), code, false, measured});
    }
};
auto css_family(ref<str> family) -> String {
    if (family == "sans-serif"_str || family == "serif"_str || family == "monospace"_str ||
        family == "system-ui"_str || family == "cursive"_str || family == "fantasy"_str ||
        family == "emoji"_str || family == "math"_str)
        return String::make(family);
    String result;
    result.push(U'"');
    for (auto scalar : family->chars()) {
        const auto cp = scalar.to_primitive();
        if (cp == '"' || cp == '\\')
            result.push(U'\\');
        result.push(cp < 0x20 ? U' ' : cp);
    }
    result.push(U'"');
    return result;
}
auto resolver(Collection &collection, TextRequest request) -> Result<FontResolver, TextError> {
    if (request.source || !request.variations.is_empty())
        return Err(TextError::Unsupported);
    auto family = request.family;
    if (family->is_empty() || family == "sans"_str)
        family = "sans-serif"_str;
    auto style =
        rstd::format("{} {} {}px {}, sans-serif", request.italic ? "italic"_str : "normal"_str,
                     request.resolved_weight(), f64(request.size), css_family(family).as_str());
    auto matches = [&](const Arc<Font> &instance) { return instance->css == style; };
    auto font =
        rstd_try(collection.fonts.resolve(collection.limits, collection.counters, matches, [&] {
            return Arc<Font>::make_in(collection.allocator.clone(), collection.counters.revision,
                                      String::make(family), rstd::move(style), request.size,
                                      collection.allocator.clone(), collection.limits,
                                      collection.config.clone());
        }));
    return Ok(FontResolver{rstd::move(font)});
}

struct Rasterizer final : FontRasterizer {
    struct Image {
        Index width{}, height{};
        Point origin;
        Vec<byte> rgba;
        auto bytes() const -> const unsigned char * {
            return reinterpret_cast<const unsigned char *>(rgba.as_slice().as_raw_ptr());
        }
    };
    Arc<Font> font;
    explicit Rasterizer(Arc<Font> value) : font(rstd::move(value)) {}
    auto canvas_glyph(Index index) const -> Option<CanvasGlyph> override {
        auto glyph = font->glyphs.get(index);
        if (!glyph)
            return None();
        return Some(CanvasGlyph{font->css.as_str(), (*glyph)->text.as_str()});
    }
    auto render(Index index, Scalar scale, GlyphForeground foreground) const
        -> Result<Image, TextError> {
        auto glyph = canvas_glyph(index);
        if (!glyph)
            return Err(TextError::InvalidIndex);
        const auto metrics = rstd_try(font->measure(index));
        const auto ink = metrics.ink;
        Image result;
        if (ink.width == 0 || ink.height == 0)
            return Ok(rstd::move(result));
        const auto left = __builtin_floor(ink.x * scale) - 1;
        const auto top = __builtin_floor(ink.y * scale) - 1;
        const auto w = __builtin_ceil((ink.x + ink.width) * scale) - left + 1;
        const auto h = __builtin_ceil((ink.y + ink.height) * scale) - top + 1;
        if (w > font->limits.bitmap_extent || h > font->limits.bitmap_extent ||
            w * h * 4 > font->limits.bitmap_bytes)
            return Err(TextError::Limit);
        result.origin = {left, top};
        result.width = Index(w);
        result.height = Index(h);
        auto canvas = font->canvas->lock().unwrap();
        rstd_try(canvas->begin(result.width, result.height, scale));
        rstd_try(canvas->draw(*glyph, {-left / scale, -top / scale}, {foreground}));
        result.rgba = rstd_try(canvas->pixels(result.width, result.height));
        return Ok(rstd::move(result));
    }
    auto rasterize(Index index, Scalar scale) const -> Result<GlyphBitmap, TextError> override {
        auto image = rstd_try(render(index, scale, {255, 255, 255}));
        GlyphBitmap result{image.width, image.height, image.origin, scale,
                           TextBuffer<unsigned char>(font->allocator.clone())};
        const auto *bytes = image.bytes();
        result.coverage.reserve(usize(result.width * result.height));
        for (Index i = 0; i < result.width * result.height; ++i)
            result.coverage.push(static_cast<unsigned char>(bytes[i * 4 + 3]));
        return Ok(rstd::move(result));
    }
    auto glyph_color(Index index) const -> GlyphColor override {
        auto symbol = canvas_glyph(index);
        if (!symbol)
            return GlyphColor::Unsupported;
        return emoji_presentation(symbol->text) ? GlyphColor::Color : GlyphColor::Monochrome;
    }
    auto color_uses_foreground(Index index) const -> bool override {
        return glyph_color(index) == GlyphColor::Color;
    }
    auto rasterize_color(Index index, Scalar scale, GlyphRasterOptions options,
                         GlyphForeground foreground) const
        -> Result<Option<ColorGlyphBitmap>, TextError> override {
        if (options != GlyphRasterOptions{})
            return Err(TextError::Unsupported);
        if (glyph_color(index) == GlyphColor::Monochrome)
            return Ok(None());
        auto image = rstd_try(render(index, scale, foreground));
        auto rgba =
            rstd_try(bitmap_color(image.width, image.height, image.bytes(), image.width * 4,
                                  font->limits, font->allocator, BitmapFormat::StraightRGBA));
        return Ok(Some(
            ColorGlyphBitmap{image.width, image.height, image.origin, scale, rstd::move(rgba)}));
    }
    auto outline(Index index) const -> Result<GlyphOutline, TextError> override {
        const auto mask = rstd_try(rasterize(index, 2));
        return web_outline(mask, font->allocator);
    }
};
} // namespace vectext
