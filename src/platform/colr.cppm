module;
#include <limits.h>
#if __is_target_os(linux) && __has_include(<hb-raster.h>)
#include <hb.h>
#if HB_VERSION_ATLEAST(15, 0, 0)
#include <hb-raster.h>
#define VECTEXT_HB_RASTER 1
#endif
#endif

module vectext:platform.colr;
import :ffi.harfbuzz;
import :font;
import :layout;
import :platform.common;
import :types;
#if defined(VECTEXT_HB_RASTER) && !defined(VECTEXT_STATIC_HARFBUZZ_RASTER)
import rstd.dlopn;
#endif

using namespace rstd::prelude;

namespace vectext::colr {
namespace hb = ffi::harfbuzz;

#if defined(VECTEXT_HB_RASTER)
namespace {
#define RASTER_FUNCTIONS(X)                                                                        \
    X(hb_raster_paint_create_or_fail)                                                              \
    X(hb_raster_paint_destroy)                                                                     \
    X(hb_raster_paint_set_transform)                                                               \
    X(hb_raster_paint_set_extents)                                                                 \
    X(hb_raster_paint_set_foreground)                                                              \
    X(hb_raster_paint_glyph_or_fail)                                                               \
    X(hb_raster_paint_render)                                                                      \
    X(hb_raster_image_destroy)                                                                     \
    X(hb_raster_image_get_extents)                                                                 \
    X(hb_raster_image_get_buffer)

struct RasterApi {
#if !defined(VECTEXT_STATIC_HARFBUZZ_RASTER)
    rstd::dlopn::Library library;
#endif
#define DECLARE(name) decltype(&::name) name{};
    RASTER_FUNCTIONS(DECLARE)
#undef DECLARE

    static auto load() -> Option<RasterApi> {
#if defined(VECTEXT_STATIC_HARFBUZZ_RASTER)
#define LINK(name) &::name,
        return Some(RasterApi{RASTER_FUNCTIONS(LINK)});
#undef LINK
#else
        if (!hb_version_atleast(15, 0, 0))
            return None();
        auto opened =
            rstd::dlopn::Library::open(rstd::ffi::CStr::from_ptr("libharfbuzz-raster.so.0"));
        if (opened.is_err())
            return None();
        RasterApi api{rstd::move(opened).unwrap()};
#define LOAD(name)                                                                                 \
    auto name = api.library.symbol<decltype(&::name)>(rstd::ffi::CStr::from_ptr(#name));           \
    if (name.is_err() || !*name)                                                                   \
        return None();                                                                             \
    api.name = *name;
        RASTER_FUNCTIONS(LOAD)
#undef LOAD
        return Some(rstd::move(api));
#endif
    }
};
#undef RASTER_FUNCTIONS

auto raster_api() -> const Option<RasterApi> & {
    static rstd::sync::OnceLock<Option<RasterApi>> api;
    return *api.get_or_init(RasterApi::load);
}
} // namespace
#endif

auto available() -> bool {
#if defined(VECTEXT_HB_RASTER)
    return raster_api().is_some();
#else
    return false;
#endif
}

auto bounds(hb::hb_font_t *font, Index glyph) -> Option<Rect> {
    hb::hb_glyph_extents_t extents{};
    if (!hb::hb_font_get_glyph_extents(font, glyph, &extents) || extents.width < 0 ||
        extents.height > 0)
        return None();
    constexpr Scalar units = hb::design_scale;
    return Some(Rect{extents.x_bearing / units, -Scalar(extents.y_bearing) / units,
                     extents.width / units, -Scalar(extents.height) / units});
}

auto rasterize(hb::hb_font_t *font, Index glyph, Scalar scale, GlyphRasterOptions options,
               GlyphForeground foreground, const TextLimits &limits, const TextAllocator &allocator)
    -> Result<Option<ColorGlyphBitmap>, TextError> {
#if defined(VECTEXT_HB_RASTER)
    const auto &api = raster_api();
    if (!api || !font)
        return Ok(None());
    const auto ink = bounds(font, glyph);
    if (!ink)
        return Ok(None());
    if (!ink->width || !ink->height)
        return Ok(Some(ColorGlyphBitmap{0, 0, {}, scale, {}}));

    const auto phase = options.x_phase / 4.0;
    const auto left = __builtin_floor(ink->x * scale + phase);
    const auto right = __builtin_ceil((ink->x + ink->width) * scale + phase);
    const auto top = __builtin_ceil(-ink->y * scale);
    const auto bottom = __builtin_floor(-(ink->y + ink->height) * scale);
    if (left < INT_MIN || right > INT_MAX || bottom < INT_MIN || top > INT_MAX ||
        right - left > limits.bitmap_extent || top - bottom > limits.bitmap_extent ||
        !color_bitmap_fits(Index(right - left), Index(top - bottom), limits))
        return Err(TextError::Limit);

    struct Paint {
        const RasterApi &api;
        hb_raster_paint_t *value;
        ~Paint() {
            if (value)
                api.hb_raster_paint_destroy(value);
        }
    } paint{*api, api->hb_raster_paint_create_or_fail()};
    if (!paint.value)
        return Err(TextError::Raster);
    const auto factor = static_cast<float>(scale / hb::design_scale);
    api->hb_raster_paint_set_transform(paint.value, factor, 0, 0, factor, static_cast<float>(phase),
                                       0);
    const hb_raster_extents_t extents{int(left), int(bottom), Index(right - left),
                                      Index(top - bottom), 0};
    api->hb_raster_paint_set_extents(paint.value, &extents);
    api->hb_raster_paint_set_foreground(paint.value,
                                        HB_COLOR(foreground.b, foreground.g, foreground.r, 255));
    if (!api->hb_raster_paint_glyph_or_fail(paint.value, font, glyph))
        return Ok(None());

    struct Image {
        const RasterApi &api;
        hb_raster_image_t *value;
        ~Image() {
            if (value)
                api.hb_raster_image_destroy(value);
        }
    } image{*api, api->hb_raster_paint_render(paint.value)};
    if (!image.value)
        return Err(TextError::Raster);
    hb_raster_extents_t actual{};
    api->hb_raster_image_get_extents(image.value, &actual);
    // HarfBuzz rows start at the bottom of the glyph.
    auto rgba =
        bitmap_color(actual.width, actual.height, api->hb_raster_image_get_buffer(image.value),
                     -static_cast<rstd::int64_t>(actual.stride), limits, allocator);
    if (rgba.is_err())
        return Err(rgba.unwrap_err());
    return Ok(
        Some(ColorGlyphBitmap{actual.width,
                              actual.height,
                              {Scalar(actual.x_origin), -Scalar(actual.y_origin) - actual.height},
                              scale,
                              rstd::move(rgba).unwrap()}));
#else
    (void)font;
    (void)glyph;
    (void)scale;
    (void)options;
    (void)foreground;
    (void)limits;
    (void)allocator;
    return Ok(None());
#endif
}
} // namespace vectext::colr
