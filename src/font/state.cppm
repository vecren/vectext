module;
#include <rstd/macro.hpp>
module vectext:font.state;
import :font;
import :font.cache;
import :layout;
import :types;
import :platform;
import :platform.common;
import :font.synthesis;
#if !__is_target_environment(android)
import :ffi.harfbuzz;
#endif
using namespace rstd::prelude;
using namespace rstd::literals;

namespace vectext {
using rstd::sync::Arc;
using rstd::sync::Weak;
inline constexpr auto weight_axis_tag = font_axis_tag('w', 'g', 'h', 't');
struct DesignCoordinates {
    slice<FontVariation> values;
    FontVariationMode mode{FontVariationMode::Exact};

    static auto fallback(const TextRequest &request) -> DesignCoordinates {
        if (request.variation_mode == FontVariationMode::MatchAxes)
            return {request.variations, request.variation_mode};
        return {};
    }
};
auto axis_weight(FontAxis axis, unsigned weight) -> Scalar {
    return rstd::cmp::max(axis.minimum, rstd::cmp::min(axis.maximum, Scalar(weight)));
}
struct Source {
    platform::SourceData data;
    Serial id{new_identity()}, revision;
    String path;
    bool application{};
    FontAccess access;
    Option<FontMetrics> metrics;
    rstd::sync::OnceLock<Vec<FontAxis>> variation_axes;
    Source(platform::SourceData data, String path, bool application, Serial revision,
           Option<FontMetrics> metrics = {}, FontAccess access = FontAccess::Collection)
        : data(rstd::move(data)), revision(revision), path(rstd::move(path)),
          application(application), access(access), metrics(metrics) {}

    auto available_by_name() const -> bool {
        return application && access == FontAccess::Collection;
    }

    auto axes() const -> Result<slice<FontAxis>, TextError> {
        if (auto cached = variation_axes.get())
            return Ok((*cached)->as_slice());
        auto loaded = platform::source_axes(data);
        if (loaded.is_err())
            return Err(loaded.unwrap_err());
        auto described = rstd::move(loaded).unwrap();
        for (auto axis : described)
            if (!finite(axis.minimum) || !finite(axis.default_value) || !finite(axis.maximum) ||
                axis.default_value < axis.minimum || axis.default_value > axis.maximum)
                return Err(TextError::Font);
        return Ok(variation_axes.get_or_init([&] { return rstd::move(described); })->as_slice());
    }
    auto weight_axis() const -> Option<FontAxis> {
        auto described = axes();
        if (described.is_ok())
            for (auto axis : described.unwrap())
                if (axis.tag == weight_axis_tag)
                    return Some(axis);
        return None();
    }
    struct Coordinates {
        Vec<FontVariation> variations;
        bool embolden{};
    };
    auto coordinates(DesignCoordinates settings, Option<unsigned> weight) const
        -> Result<Coordinates, TextError> {
        const auto requested = settings.values;
        const bool exact = settings.mode == FontVariationMode::Exact;
        Coordinates result;
        if (requested.is_empty() && !weight)
            return Ok(rstd::move(result));
        auto described = axes();
        slice<FontAxis> available{};
        if (described.is_err()) {
            auto error = described.unwrap_err();
            if ((exact && !requested.is_empty()) || error != TextError::Unsupported)
                return Err(error);
        } else {
            available = described.unwrap();
        }
        if (exact && requested.len() > available.len())
            return Err(TextError::InvalidValue);
        usize matched{};
        bool has_weight{};
        for (auto axis : available) {
            auto value = axis.default_value;
            if (axis.tag == weight_axis_tag) {
                has_weight = true;
                if (weight)
                    value = axis_weight(axis, *weight);
            }
            bool found{};
            for (auto coordinate : requested) {
                if (coordinate.tag != axis.tag)
                    continue;
                if (!finite(coordinate.value) ||
                    (exact &&
                     (found || coordinate.value < axis.minimum || coordinate.value > axis.maximum)))
                    return Err(TextError::InvalidValue);
                found = true;
                ++matched;
                value =
                    rstd::cmp::max(axis.minimum, rstd::cmp::min(axis.maximum, coordinate.value));
            }
            if (value != axis.default_value)
                result.variations.push({axis.tag, value});
        }
        if (exact && matched != requested.len())
            return Err(TextError::InvalidValue);
        constexpr unsigned bold_threshold = 600;
        result.embolden = !has_weight && weight && *weight >= bold_threshold &&
                          platform::source_weight(data) < bold_threshold;
        return Ok(rstd::move(result));
    }
};
struct Font {
    struct NativeState {
        platform::Face face;
#if !__is_target_environment(android)
        ffi::harfbuzz::Font design, shaper;
        Option<TextError> shaping_error;
        Scalar bold_advance{};
#endif
    };
    Arc<Source> source;
    rstd::sync::Mutex<NativeState> native;
    Scalar size{};
    LineExtents extents, rounded_extents;
    FontWidths widths;
    bool embolden{}, color_capable{};
    Serial id{new_identity()}, revision{};
    TextLimits limits;
    Vec<FontVariation> variations;
    GlyphRasterOptions raster_defaults;
    TextAllocator allocator;
#if !__is_target_environment(android)
    auto prepare_design(NativeState &state) const -> Result<ffi::harfbuzz::hb_font_t *, TextError>;
#endif
#if __is_target_os(linux) && !__is_target_environment(android)
    auto prepare_colr(NativeState &state, Index glyph) const
        -> Result<ffi::harfbuzz::hb_font_t *, TextError> {
        if (!state.face.has_colr_paint(glyph))
            return Ok(static_cast<ffi::harfbuzz::hb_font_t *>(nullptr));
        state.shaping_error = None();
        return prepare_design(state);
    }
#endif
    Font(Arc<Source> source, Scalar size, Serial revision, TextLimits limits, bool embolden,
         Vec<FontVariation> variations, GlyphRasterOptions raster_defaults, TextAllocator allocator)
        : source(rstd::move(source)), size(size), embolden(embolden), revision(revision),
          limits(limits), variations(rstd::move(variations)), raster_defaults(raster_defaults),
          allocator(rstd::move(allocator)) {}
    auto initialize() -> Result<empty, TextError> {
        auto state = native.lock().unwrap();
        auto &face = state->face;
        auto result = platform::initialize(face, source->data, size == 0 ? Scalar(1) : size, limits,
                                           variations.as_slice());
        if (result.is_err())
            return result;
        // A zero logical font keeps a native face for glyph identity and fallback.
        if (size == 0)
            return Ok(empty{});
        color_capable = face.has_color_glyphs();
        const auto ascent =
            source->metrics.is_some() ? source->metrics->ascent * size : face.ascent;
        const auto descent =
            source->metrics.is_some() ? source->metrics->descent * size : face.descent;
        const auto height =
            source->metrics.is_some() ? source->metrics->height * size : face.height;
        if (!finite(ascent) || !finite(descent) || !finite(height) || ascent < 0 || descent < 0 ||
            height <= 0)
            return Err(TextError::Font);
        extents = {ascent, descent, height};
        auto design = source->metrics;
        [&]<class Native>(const Native &native) {
            if constexpr (requires { native.design_metrics(); })
                if (!design)
                    design = native.design_metrics();
            if constexpr (requires { native.character_widths(); })
                widths = native.character_widths();
        }(face);
        if (const auto zero = face.glyph('0'))
            if (auto measured = face.measure(zero))
                widths.zero = measured->advance;
        rounded_extents = extents;
        if (design) {
            const auto above = __builtin_round(design->ascent * size);
            const auto below = __builtin_round(design->descent * size);
            const auto gap =
                __builtin_round((design->height - design->ascent - design->descent) * size);
            if (above + below > 0)
                rounded_extents = {above, below, above + below + rstd::cmp::max(0., gap)};
        }
        return Ok(empty{});
    }
    auto line_extents(TextLineMetrics mode) const -> LineExtents {
        return mode == TextLineMetrics::RoundedFonts || mode == TextLineMetrics::RoundedPrimaryFont
                   ? rounded_extents
                   : extents;
    }
    auto glyph(Index codepoint) const -> Index {
        auto state = native.lock().unwrap();
        return state->face.glyph(codepoint);
    }
    auto embolden_strength() const -> Scalar { return embolden ? size / 24 : 0; }
    auto bold_advance(const TextRequest &request) const -> Scalar {
        return request.preserve_advance_on_embolden ? 0 : embolden_strength();
    }
    auto measure_impl(Index glyph, bool for_layout, Scalar advance_delta) const
        -> Result<GlyphMetrics, TextError> {
        if (size == 0)
            return Ok(GlyphMetrics{});
        auto state = native.lock().unwrap();
        auto value = [&]<class Native>(Native &face) -> Result<GlyphMetrics, TextError> {
#if __is_target_os(linux) && !__is_target_environment(android)
            if (for_layout && face.has_colr_paint(glyph)) {
                auto design = rstd_try(prepare_colr(*state, glyph));
                auto measured = face.layout_metrics(glyph, design);
                if (state->shaping_error)
                    return Err(*state->shaping_error);
                return measured;
            }
#endif
            if constexpr (requires { face.layout_metrics(glyph); })
                if (for_layout)
                    return face.layout_metrics(glyph);
            return face.measure(glyph);
        }(state->face);
        if (value.is_ok() && embolden) {
            if (value->advance > 0)
                value->advance += advance_delta;
            if (value->ink.width > 0 && value->ink.height > 0) {
                const auto strength = embolden_strength();
                value->ink.width += strength;
                value->ink.height += strength;
            }
        }
        return value;
    }
    auto measure(Index glyph, const TextRequest &request = {}) const
        -> Result<GlyphMetrics, TextError> {
        return measure_impl(glyph, false, bold_advance(request));
    }
    auto layout_metrics(Index glyph, const TextRequest &request) const
        -> Result<GlyphMetrics, TextError> {
        return measure_impl(glyph, true, bold_advance(request));
    }
    auto glyph_color(Index glyph) const -> GlyphColor {
        if (!color_capable)
            return GlyphColor::Monochrome;
        auto state = native.lock().unwrap();
        return state->face.glyph_color(glyph);
    }
    auto color_uses_foreground(Index glyph) const -> bool {
#if __is_target_os(linux) && !__is_target_environment(android)
        return color_capable && native.lock().unwrap()->face.has_colr_paint(glyph);
#else
        (void)glyph;
        return false;
#endif
    }
    auto rasterize_color(Index glyph, Scalar scale, GlyphRasterOptions options,
                         GlyphForeground foreground = {}) const
        -> Result<Option<ColorGlyphBitmap>, TextError> {
        if (!color_capable)
            return Ok(None());
        auto state = native.lock().unwrap();
#if __is_target_os(linux) && !__is_target_environment(android)
        auto design = rstd_try(prepare_colr(*state, glyph));
        auto result =
            state->face.rasterize_color(glyph, scale, options, allocator, design, foreground);
        if (design && state->shaping_error)
            return Err(*state->shaping_error);
        return result;
#else
        (void)foreground;
        return
            [=, this]<class Native>(Native &face) -> Result<Option<ColorGlyphBitmap>, TextError> {
                if constexpr (requires { face.rasterize_color(glyph, scale, options, allocator); })
                    return face.rasterize_color(glyph, scale, options, allocator);
                return Ok(None());
            }(state->face);
#endif
    }
    auto outline(Index glyph) const -> Result<GlyphOutline, TextError> {
        if (size == 0)
            return Ok(GlyphOutline{});
        auto state = native.lock().unwrap();
        return state->face.outline(glyph, allocator);
    }
    auto rasterize(Index glyph, Scalar scale, GlyphRasterOptions options = {}) const
        -> Result<GlyphBitmap, TextError> {
        if (size == 0)
            return Ok(GlyphBitmap{0, 0, {}, scale, {}});
        auto state = native.lock().unwrap();
        auto value = rasterize_native(*state, glyph, scale, options);
        if (value.is_err() || !embolden)
            return value;
        return embolden_bitmap(rstd::move(value).unwrap(), embolden_strength(), limits);
    }
#if __is_target_os(linux) && !__is_target_environment(android)
    static constexpr bool supports_raster_options = true;
    auto rasterize_native(NativeState &state, Index glyph, Scalar scale,
                          GlyphRasterOptions options) const -> Result<GlyphBitmap, TextError> {
        auto design = rstd_try(prepare_colr(state, glyph));
        auto result = state.face.rasterize(glyph, scale, options, allocator, design);
        if (design && state.shaping_error)
            return Err(*state.shaping_error);
        return result;
    }
#else
    static constexpr bool supports_raster_options = false;
    auto rasterize_native(NativeState &state, Index glyph, Scalar scale, GlyphRasterOptions) const
        -> Result<GlyphBitmap, TextError> {
        return state.face.rasterize(glyph, scale, allocator);
    }
#endif
};
#if !__is_target_environment(android)
namespace {
namespace hb = ffi::harfbuzz;
auto reference_font_table(hb::hb_face_t *, hb::hb_tag_t tag, void *data) -> hb::hb_blob_t * {
    auto &state = *static_cast<Font::NativeState *>(data);
    auto result = state.face.font_table(tag);
    if (result.is_err()) {
        if (!state.shaping_error)
            state.shaping_error = Some(result.unwrap_err());
        return nullptr;
    }
    auto bytes = rstd::move(result).unwrap();
    if (bytes.is_empty())
        return nullptr;
    return hb::hb_blob_create(reinterpret_cast<const char *>(bytes.as_slice().as_raw_ptr()),
                              static_cast<unsigned>(bytes.len().to_primitive()),
                              hb::HB_MEMORY_MODE_DUPLICATE, nullptr, nullptr);
}
} // namespace

auto Font::prepare_design(NativeState &state) const -> Result<hb::hb_font_t *, TextError> {
    if (state.design)
        return Ok(state.design.get());
    hb::Face face(hb::hb_face_create_for_tables(reference_font_table, &state, nullptr));
    const auto glyph_count = hb::hb_face_get_glyph_count(face.get());
    const auto units = hb::hb_face_get_upem(face.get());
    if (state.shaping_error)
        return Err(*state.shaping_error);
    if (!glyph_count || !units)
        return Err(TextError::Unsupported);

    hb::Font design(hb::hb_font_create(face.get()));
    hb::hb_ot_font_set_funcs(design.get());
    const auto scale =
        size > 0 ? static_cast<int>(__builtin_round(size * hb::design_scale)) : hb::design_scale;
    hb::hb_font_set_scale(design.get(), scale, scale);
    auto coordinates = rstd_try(state.face.current_variations());
    if (!coordinates.is_empty()) {
        TextBuffer<hb::hb_variation_t> coordinates_in_design(allocator.clone());
        coordinates_in_design.reserve(coordinates.len());
        for (auto coordinate : coordinates)
            coordinates_in_design.push({coordinate.tag, static_cast<float>(coordinate.value)});
        hb::hb_font_set_variations(
            design.get(), coordinates_in_design.as_slice().as_raw_ptr(),
            static_cast<unsigned>(coordinates_in_design.len().to_primitive()));
    }
    if (state.shaping_error)
        return Err(*state.shaping_error);
    state.design = rstd::move(design);
    return Ok(state.design.get());
}
#endif
#if !__is_target_environment(android) && !__is_target_os(macos) && !__is_target_os(windows)
struct FontconfigMatch {
    String family, language;
    Vec<String> fallbacks;
    Scalar size;
    Option<unsigned> weight;
    bool italic, ordered_families;
    Arc<platform::Pattern> request;
    platform::FontSet application;
    // The font collection guard covers lazy match results.
    mutable platform::Pattern primary;
    mutable platform::FontSet fallback;
    mutable TextBuffer<bool> rejected;

    auto is_rejected(int index) const -> bool {
        return !rejected.is_empty() && rejected[usize(index)];
    }
    void reject(int index) const {
        if (rejected.is_empty())
            rejected.resize(usize(fallback->nfont), false);
        rejected[usize(index)] = true;
    }

    auto matches(const TextRequest &value) const -> bool {
        return family.as_str() == value.family && language.as_str() == value.language &&
               fallbacks.as_slice() == value.fallback_families && size == value.size &&
               weight == value.requested_weight() && italic == value.italic &&
               ordered_families == value.ordered_families;
    }
};
#endif
struct Collection {
    Serial id{new_identity()};
    bool system;
    String config_path;
    TextLimits limits;
    TextAllocator allocator;
    FontStats counters{.revision = new_identity()};
    platform::Config config;
    TextBuffer<Arc<Source>> sources;
    TextBuffer<Weak<Source>> all_sources;
    FontCache<Font> fonts;
#if !__is_target_environment(android) && !__is_target_os(macos) && !__is_target_os(windows)
    TextBuffer<Arc<FontconfigMatch>> fontconfig_matches;
    TextBuffer<Weak<platform::FontFile>> font_files;
#endif
    Collection(bool system, String path, TextLimits limits, TextAllocator storage,
               platform::Config initial = {})
        : system(system), config_path(rstd::move(path)), limits(limits),
          allocator(rstd::move(storage)), config(rstd::move(initial)), sources(allocator.clone()),
          all_sources(allocator.clone()), fonts(allocator)
#if !__is_target_environment(android) && !__is_target_os(macos) && !__is_target_os(windows)
          ,
          fontconfig_matches(allocator.clone()), font_files(allocator.clone())
#endif
    {
    }
    auto source_bytes() -> Serial {
        Serial bytes{};
        for (usize i{}; i < all_sources.len();) {
            auto source = all_sources[i].upgrade();
            if (!source) {
                all_sources.remove(i);
                continue;
            }
            bytes += platform::source_bytes(source->data);
            ++i;
        }
#if !__is_target_environment(android) && !__is_target_os(macos) && !__is_target_os(windows)
        for (usize i{}; i < font_files.len();) {
            auto file = font_files[i].upgrade();
            if (!file) {
                font_files.remove(i);
                continue;
            }
            bytes += file->length.to_primitive();
            ++i;
        }
#endif
        return bytes;
    }
    void clear_cached_fonts() {
        fonts.clear();
        for (usize i{}; i < sources.len();) {
            if (!sources[i]->application) {
                sources.remove(i);
                continue;
            }
            ++i;
        }
    }
    void clear_cache() {
        clear_cached_fonts();
#if !__is_target_environment(android) && !__is_target_os(macos) && !__is_target_os(windows)
        fontconfig_matches.clear();
#endif
    }
    auto make_config() -> Result<platform::Config, TextError> {
        return platform::make_config(system, config_path.as_str());
    }
    auto registered(FontSource handle) -> Option<Arc<Source>> {
        if (handle.collection == id)
            for (auto &source : sources)
                if (source->application && source->id == handle.source)
                    return Some(source.clone());
        return None();
    }
    auto font(Arc<Source> source, Scalar size, Option<unsigned> weight = {},
              DesignCoordinates requested = {}, GlyphRasterOptions raster_defaults = {})
        -> Result<Arc<Font>, TextError> {
        auto normalized = source->coordinates(requested, weight);
        if (normalized.is_err())
            return Err(normalized.unwrap_err());
        auto [variations, embolden] = rstd::move(normalized).unwrap();
        auto matches = [&](const Arc<Font> &instance) {
            return instance->size == size && instance->embolden == embolden &&
                   Arc<Source>::ptr_eq(instance->source, source) &&
                   instance->raster_defaults == raster_defaults &&
                   instance->variations.as_slice() == variations.as_slice();
        };
        return fonts.resolve(limits, counters, matches, [&] {
            return Arc<Font>::make_in(allocator.clone(), rstd::move(source), size,
                                      counters.revision, limits, embolden, rstd::move(variations),
                                      raster_defaults, allocator.clone());
        });
    }
};
struct Candidate {
    platform::Pattern pattern;
    Option<Arc<Font>> font;
    Option<Arc<Source>> source;
    Scalar scale{1};
#if __is_target_os(linux) && !__is_target_environment(android)
    Option<Arc<platform::Pattern>> render_request;
#endif
};
} // namespace vectext
