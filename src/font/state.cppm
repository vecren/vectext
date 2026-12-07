module vectext:font.state;
import :font;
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
struct Source {
    platform::SourceData data;
    Serial id{new_identity()}, revision{};
    String path;
    bool application{};
    Option<FontMetrics> metrics;
    Option<Vec<FontAxis>> variation_axes;
    Source(platform::SourceData data, String path, bool application)
        : data(rstd::move(data)), path(rstd::move(path)), application(application) {}

    auto axes() -> Result<slice<FontAxis>, TextError> {
        if (variation_axes.is_none()) {
            auto loaded = platform::source_axes(data);
            if (loaded.is_err()) return Err(loaded.unwrap_err());
            auto described = rstd::move(loaded).unwrap();
            for (auto axis : described)
                if (!finite(axis.minimum) || !finite(axis.default_value) || !finite(axis.maximum) ||
                    axis.default_value < axis.minimum || axis.default_value > axis.maximum)
                    return Err(TextError::Font);
            variation_axes = Some(rstd::move(described));
        }
        return Ok(variation_axes->as_slice());
    }
    auto coordinates(slice<FontVariation> requested) -> Result<Vec<FontVariation>, TextError> {
        Vec<FontVariation> canonical;
        if (requested.is_empty()) return Ok(rstd::move(canonical));
        auto described = axes();
        if (described.is_err()) return Err(described.unwrap_err());
        auto available = described.unwrap();
        if (requested.len() > available.len()) return Err(TextError::InvalidValue);
        usize matched{};
        for (auto axis : available) {
            bool found{};
            for (auto coordinate : requested) {
                if (coordinate.tag != axis.tag) continue;
                if (found || !finite(coordinate.value) || coordinate.value < axis.minimum ||
                    coordinate.value > axis.maximum)
                    return Err(TextError::InvalidValue);
                found = true;
                ++matched;
                if (coordinate.value != axis.default_value) canonical.push(FontVariation(coordinate));
            }
        }
        if (matched != requested.len()) return Err(TextError::InvalidValue);
        return Ok(rstd::move(canonical));
    }
};
struct Font {
    Arc<Source> source;
    platform::Face native;
#if !__is_target_environment(android)
    ffi::harfbuzz::Font shaper;
    Option<TextError> shaping_error;
#endif
    Scalar size{}, ascent{}, descent{}, height{};
    bool embolden{};
    Serial id{new_identity()}, revision{};
    TextLimits limits;
    Vec<FontVariation> variations;
    GlyphRasterOptions raster_defaults;
    TextAllocator allocator;
    rstd::sync::Mutex<empty> mutex;
    Font(Arc<Source> source, Scalar size, Serial revision, TextLimits limits, bool embolden,
         Vec<FontVariation> variations, GlyphRasterOptions raster_defaults, TextAllocator allocator)
        : source(rstd::move(source)), size(size), embolden(embolden), revision(revision),
          limits(limits), variations(rstd::move(variations)), raster_defaults(raster_defaults),
          allocator(rstd::move(allocator)) {}
    auto initialize() -> Result<empty, TextError> {
        auto result = platform::initialize(native, source->data, size == 0 ? Scalar(1) : size, limits,
                                           variations.as_slice());
        if (result.is_err())
            return result;
        // A zero logical font keeps a native face for glyph identity and fallback.
        if (size == 0) return Ok(empty{});
        ascent = source->metrics.is_some()?source->metrics->ascent*size:native.ascent;
        descent = source->metrics.is_some()?source->metrics->descent*size:native.descent;
        height = source->metrics.is_some()?source->metrics->height*size:native.height;
        if (!finite(ascent) || !finite(descent) || !finite(height) || ascent < 0 || descent < 0 ||
            height <= 0)
            return Err(TextError::Font);
        return Ok(empty{});
    }
    auto glyph(Index codepoint) -> Index {
        auto guard = mutex.lock().unwrap();
        return native.glyph(codepoint);
    }
    auto measure_impl(Index glyph, bool for_layout) -> Result<GlyphMetrics, TextError> {
        if (size == 0) return Ok(GlyphMetrics{});
        auto guard = mutex.lock().unwrap();
        auto value = [=]<class Native>(Native &face) {
            if constexpr (requires { face.layout_metrics(glyph); })
                if (for_layout) return face.layout_metrics(glyph);
            return face.measure(glyph);
        }(native);
        if (value.is_ok() && embolden) {
            auto strength=size/24;
            if (value->advance>0) value->advance+=strength;
            if (value->ink.width>0 && value->ink.height>0) {value->ink.width+=strength; value->ink.height+=strength;}
        }
        return value;
    }
    auto measure(Index glyph) -> Result<GlyphMetrics, TextError> {
        return measure_impl(glyph, false);
    }
    auto layout_metrics(Index glyph) -> Result<GlyphMetrics, TextError> {
        return measure_impl(glyph, true);
    }
    auto glyph_color(Index glyph) -> GlyphColor {
        if (size == 0 || !native.has_color_glyphs()) return GlyphColor::Monochrome;
        auto guard = mutex.lock().unwrap();
        return native.glyph_color(glyph);
    }
    auto rasterize_color(Index glyph, Scalar scale, GlyphRasterOptions options)
        -> Result<Option<ColorGlyphBitmap>, TextError> {
        if (size == 0 || !native.has_color_glyphs()) return Ok(None());
        auto guard = mutex.lock().unwrap();
        return [=, this]<class Native>(Native &face) -> Result<Option<ColorGlyphBitmap>, TextError> {
            if constexpr (requires { face.rasterize_color(glyph, scale, options, allocator); })
                return face.rasterize_color(glyph, scale, options, allocator);
            return Ok(None());
        }(native);
    }
    auto outline(Index glyph) -> Result<GlyphOutline, TextError> {
        if (size == 0) return Ok(GlyphOutline{});
        auto guard = mutex.lock().unwrap();
        return native.outline(glyph, allocator);
    }
    auto rasterize(Index glyph, Scalar scale, GlyphRasterOptions options = {}) -> Result<GlyphBitmap, TextError> {
        if (size == 0) return Ok(GlyphBitmap{0, 0, {}, scale, {}});
        auto guard = mutex.lock().unwrap();
        auto value = rasterize_native(glyph, scale, options);
        if (value.is_err() || !embolden) return value;
        return embolden_bitmap(rstd::move(value).unwrap(),size/24,limits);
    }
#if __is_target_os(linux) && !__is_target_environment(android)
    static constexpr bool supports_raster_options = true;
    auto rasterize_native(Index glyph, Scalar scale, GlyphRasterOptions options) -> Result<GlyphBitmap, TextError> {
        return native.rasterize(glyph, scale, options, allocator);
    }
#else
    static constexpr bool supports_raster_options = false;
    auto rasterize_native(Index glyph, Scalar scale, GlyphRasterOptions) -> Result<GlyphBitmap, TextError> {
        return native.rasterize(glyph, scale, allocator);
    }
#endif
};
#if !__is_target_environment(android) && !__is_target_os(macos) && !__is_target_os(windows)
struct FontconfigMatch {
    String family, language;
    Scalar size;
    bool bold, italic;
    Arc<platform::Pattern> request;
    platform::FontSet application;
    // Match results are populated under Collection::mutex.
    mutable platform::Pattern primary;
    mutable platform::FontSet fallback;

    auto matches(const TextRequest &value) const -> bool {
        return family.as_str() == value.family && language.as_str() == value.language &&
               size == value.size && bold == value.bold && italic == value.italic;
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
    TextBuffer<Weak<Font>> instances;
    TextBuffer<Arc<Font>> retained;
#if !__is_target_environment(android) && !__is_target_os(macos) && !__is_target_os(windows)
    TextBuffer<Arc<FontconfigMatch>> fontconfig_matches;
    TextBuffer<Weak<platform::FontFile>> font_files;
#endif
    rstd::sync::Mutex<empty> mutex;
    Collection(bool system, String path, TextLimits limits, TextAllocator storage)
        : system(system), config_path(rstd::move(path)), limits(limits), allocator(rstd::move(storage)),
          sources(allocator.clone()), all_sources(allocator.clone()), instances(allocator.clone()),
          retained(allocator.clone())
#if !__is_target_environment(android) && !__is_target_os(macos) && !__is_target_os(windows)
          , fontconfig_matches(allocator.clone()), font_files(allocator.clone())
#endif
    {}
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
    void clear_cache() {
        retained.clear();
#if !__is_target_environment(android) && !__is_target_os(macos) && !__is_target_os(windows)
        fontconfig_matches.clear();
#endif
        for (usize i{}; i < sources.len();) {
            if (!sources[i]->application) {
                sources.remove(i);
                continue;
            }
            ++i;
        }
    }
    auto make_config() -> Result<platform::Config, TextError> {
        return platform::make_config(system, config_path.as_str());
    }
    auto registered(FontSource handle) -> Option<Arc<Source>> {
        if (handle.collection == id)
            for (auto &source : sources)
                if (source->application && source->id == handle.source) return Some(source.clone());
        return None();
    }
    auto font(Arc<Source> source, Scalar size, bool embolden = false,
              slice<FontVariation> requested = {}, GlyphRasterOptions raster_defaults = {}) -> Result<Arc<Font>, TextError> {
        auto normalized = source->coordinates(requested);
        if (normalized.is_err()) return Err(normalized.unwrap_err());
        auto variations = rstd::move(normalized).unwrap();
        Serial alive{};
        for (usize i{}; i < instances.len();) {
            auto instance = instances[i].upgrade();
            if (!instance) {
                instances.remove(i);
                continue;
            }
            ++alive;
            if (instance->revision == counters.revision && instance->size == size && instance->embolden == embolden &&
                Arc<Source>::ptr_eq(instance->source, source) &&
                instance->raster_defaults == raster_defaults &&
                instance->variations.as_slice() == variations.as_slice()) {
                ++counters.font_hits;
                return Ok(rstd::move(instance));
            }
            ++i;
        }
        if (alive >= limits.font_instances) {
            retained.clear();
            alive = 0;
            for (auto &weak : instances)
                if (!weak.expired())
                    ++alive;
            if (alive >= limits.font_instances)
                return Err(TextError::Limit);
        }
        auto result = Arc<Font>::make_in(allocator.clone(), rstd::move(source), size, counters.revision,
                                        limits, embolden, rstd::move(variations), raster_defaults, allocator.clone());
        auto status = result->initialize();
        if (status.is_err())
            return Err(status.unwrap_err());
        instances.push(result.downgrade());
        retained.push(result.clone());
        ++counters.font_loads;
        return Ok(rstd::move(result));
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
