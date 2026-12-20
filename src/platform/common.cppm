module;
#if !(defined(__wasm32__) && __is_target_os(unknown))
#include <string.h>
#endif
module vectext:platform.common;
import :types;
import :layout;
import :font.types;
using namespace rstd::prelude;
namespace vectext {
struct GlyphMetrics {
    Scalar advance{};
    Rect ink;
};
struct LineExtents {
    Scalar ascent{}, descent{}, height{};
};
inline auto color_bitmap_fits(Index width, Index height, const TextLimits &limits) -> bool {
    return width <= limits.bitmap_extent && height <= limits.bitmap_extent &&
           (!height ||
            Serial(width) * 4 <=
                rstd::cmp::min(limits.bitmap_bytes, Serial(usize::MAX.to_primitive())) / height);
}
enum class BitmapFormat { PremultipliedBGRA, StraightRGBA };
inline auto bitmap_color(Index width, Index height, const unsigned char *bytes,
                         rstd::int64_t stride, const TextLimits &limits,
                         const TextAllocator &allocator,
                         BitmapFormat format = BitmapFormat::PremultipliedBGRA)
    -> Result<TextBuffer<unsigned char>, TextError> {
    if (!color_bitmap_fits(width, height, limits))
        return Err(TextError::Limit);
    const auto row_bytes = Serial(width) * 4;
    TextBuffer<unsigned char> rgba(allocator.clone());
    if (!width || !height)
        return Ok(rstd::move(rgba));
    const auto pitch = stride < 0 ? -static_cast<rstd::int64_t>(stride) : stride;
    if (!bytes || static_cast<Serial>(pitch) < row_bytes)
        return Err(TextError::Raster);
    rgba.reserve(usize(row_bytes * height));
    for (Index y{}; y < height; ++y) {
        auto row = bytes + (stride < 0 ? height - 1 - y : y) * pitch;
        for (Index x{}; x < width; ++x) {
            const auto *pixel = row + Serial(x) * 4;
            const auto alpha = pixel[3];
            for (int channel = 0; channel < 3; ++channel) {
                const auto normalized = format == BitmapFormat::StraightRGBA
                                            ? Scalar(pixel[channel]) / 255
                                        : alpha ? Scalar(pixel[2 - channel]) / alpha
                                                : 0;
                const auto srgb = normalized > 1 ? 1 : normalized;
                const auto linear = srgb <= .04045
                                        ? srgb / 12.92
                                        : f64((srgb + .055) / 1.055).powf(f64(2.4)).to_primitive();
                rgba.push(static_cast<unsigned char>(linear * alpha + .5));
            }
            rgba.push(static_cast<unsigned char>(alpha));
        }
    }
    return Ok(rstd::move(rgba));
}

struct GlyphOutlineBuilder {
    GlyphOutline outline;
    Option<TextError> error;
    bool open{};

    explicit GlyphOutlineBuilder(const TextAllocator &allocator)
        : outline{TextBuffer<GlyphOutlineCommand>(allocator.clone())} {}

    void push(GlyphOutlineCommand command) {
        if (error)
            return;
        if (outline.commands.len() >= usize(65536)) {
            error = Some(TextError::Limit);
            return;
        }
        const Point points[]{command.end, command.control1, command.control2};
        for (const auto point : points) {
            if (!finite(point.x) || !finite(point.y)) {
                error = Some(TextError::Font);
                return;
            }
        }
        outline.commands.push(rstd::move(command));
    }
    void move(Point to) {
        close();
        push({GlyphOutlineVerb::Move, to});
        open = true;
    }
    void line(Point to) { push({GlyphOutlineVerb::Line, to}); }
    void quadratic(Point control, Point to) { push({GlyphOutlineVerb::Quadratic, to, control}); }
    void cubic(Point first, Point second, Point to) {
        push({GlyphOutlineVerb::Cubic, to, first, second});
    }
    void close() {
        if (open)
            push({GlyphOutlineVerb::Close});
        open = false;
    }
    auto finish() -> Result<GlyphOutline, TextError> {
        close();
        if (error)
            return Err(*error);
        return Ok(rstd::move(outline));
    }
};
#if !(defined(__wasm32__) && __is_target_os(unknown))
inline auto string_view(const char *s) -> ref<str> {
    return ref<str>::from_raw_parts_unchecked(reinterpret_cast<const rstd::byte *>(s),
                                              usize(strlen(s)));
}
inline auto terminated(ref<str> s) -> Vec<char> {
    Vec<char> out;
    out.reserve(s->len() + usize(1));
    for (auto b : s->as_bytes())
        out.push(static_cast<char>(b.to_primitive()));
    out.push('\0');
    return out;
}
#endif
} // namespace vectext
