module vectext;
#if defined(__wasm32__) && __is_target_os(unknown)
import :font.web;
#else
import :font.state;
import :font.collection;
import :font.raster;
#endif
import :layout.build;
import :types;
using namespace rstd::prelude;
namespace vectext {
struct FontCollection::Impl {
    rstd::sync::Mutex<Collection> state;
    Impl(FontCollectionOptions options, TextAllocator allocator, platform::Config config)
        : state(options.system_fonts, String::make(options.config_file), options.limits,
                rstd::move(allocator), rstd::move(config)) {}
};
FontCollection::FontCollection(rstd::sync::Arc<Impl> impl) : impl_(rstd::move(impl)) {}
FontCollection::FontCollection(const FontCollection &other) : impl_(other.impl_.clone()) {}
FontCollection::FontCollection(FontCollection &&) = default;
FontCollection::~FontCollection() = default;
auto FontCollection::operator=(const FontCollection &other) -> FontCollection & {
    if (this != &other)
        impl_ = other.impl_.clone();
    return *this;
}
auto FontCollection::operator=(FontCollection &&) -> FontCollection & = default;
auto FontCollection::create(FontCollectionOptions options, TextAllocator allocator)
    -> Result<FontCollection, TextError> {
    if (options.config_file->len() > usize(4096))
        return Err(TextError::Limit);
    if (rstd::str_::from_utf8(options.config_file->as_bytes()).is_err())
        return Err(TextError::InvalidUtf8);
    for (auto byte : options.config_file->as_bytes())
        if (byte == u8())
            return Err(TextError::InvalidValue);
    auto limits = options.limits;
    if (!limits.text_bytes || !limits.glyphs || !limits.fallback_attempts ||
        !limits.font_instances || !limits.bitmap_extent || !limits.font_bytes ||
        !limits.bitmap_bytes)
        return Err(TextError::InvalidValue);
    if (limits.text_bytes > 1048576 || limits.glyphs > 1048576 || limits.fallback_attempts > 4096 ||
        limits.font_instances > 16384 || limits.font_bytes > 1073741824 ||
        limits.bitmap_extent > 65536 || limits.bitmap_bytes > 1073741824)
        return Err(TextError::Limit);
    auto config = platform::make_config(options.system_fonts, options.config_file);
    if (config.is_err())
        return Err(config.unwrap_err());
    return Ok(FontCollection(Arc<Impl>::make_in(allocator.clone(), options, rstd::move(allocator),
                                                rstd::move(config).unwrap())));
}
auto FontCollection::add_font(slice<unsigned char> bytes, Index face_index)
    -> Result<empty, TextError> {
    auto result = register_font(bytes, face_index);
    if (result.is_err())
        return Err(result.unwrap_err());
    return Ok(empty{});
}
#if defined(__wasm32__) && __is_target_os(unknown)
auto FontCollection::register_font(slice<unsigned char>, Index, Option<FontMetrics>, FontAccess)
    -> Result<FontSource, TextError> {
    return Err(TextError::Unsupported);
}
auto FontCollection::axes(FontSource) const -> Result<Vec<FontAxis>, TextError> {
    return Err(TextError::Unsupported);
}
#else
auto FontCollection::register_font(slice<unsigned char> bytes, Index face_index,
                                   Option<FontMetrics> metrics, FontAccess access)
    -> Result<FontSource, TextError> {
    auto guard = impl_->state.lock().unwrap();
    auto &state = *guard;
    if (metrics.is_some() && !metrics->valid())
        return Err(TextError::InvalidValue);
    if (bytes.len().to_primitive() > state.limits.font_bytes - state.source_bytes())
        return Err(TextError::Limit);
    auto owned = TextBuffer<u8>::with_capacity_in(bytes.len(), state.allocator.clone());
    for (auto byte : bytes)
        owned.push(u8(byte));
    auto added = add_source(state, rstd::move(owned), face_index, String(), true, metrics, access);
    if (added.is_err())
        return Err(added.unwrap_err());
    auto source = rstd::move(added).unwrap();
    state.clear_cache();
    state.counters.revision = new_identity();
    return Ok(FontSource{state.id, source->id});
}
auto FontCollection::axes(FontSource handle) const -> Result<Vec<FontAxis>, TextError> {
    auto state = impl_->state.lock().unwrap();
    auto source = state->registered(handle);
    if (source.is_none())
        return Err(TextError::InvalidValue);
    auto result = (*source)->axes();
    if (result.is_err())
        return Err(result.unwrap_err());
    return Ok(Vec<FontAxis>::from(result.unwrap()));
}
#endif
auto FontCollection::refresh() -> Result<empty, TextError> {
    auto guard = impl_->state.lock().unwrap();
    auto &state = *guard;
    auto config = state.make_config();
    if (config.is_err())
        return Err(config.unwrap_err());
    state.config = rstd::move(config).unwrap();
    state.clear_cache();
    state.counters.revision = new_identity();
    return Ok(empty{});
}
void FontCollection::clear_cache() {
    auto state = impl_->state.lock().unwrap();
    state->clear_cache();
}
auto FontCollection::stats() const -> FontStats {
    auto guard = impl_->state.lock().unwrap();
    auto &state = *guard;
    auto stats = state.counters;
    stats.font_bytes = state.source_bytes();
    stats.instances = state.fonts.alive();
    return stats;
}
auto FontCollection::revision() const -> Serial { return stats().revision; }
SystemTextService::SystemTextService() : SystemTextService(TextAllocator{}) {}
SystemTextService::SystemTextService(TextAllocator allocator) {
    auto result = FontCollection::create({}, rstd::move(allocator));
    if (result.is_err())
        initialization_error_ = result.unwrap_err();
    else
        collection_ = Some(rstd::move(result).unwrap());
}
SystemTextService::SystemTextService(FontCollection collection)
    : collection_(Some(rstd::move(collection))) {}
SystemTextService::~SystemTextService() = default;
auto SystemTextService::layout(TextRequest request) -> Result<TextLayout, TextError> {
    if (collection_.is_none())
        return Err(initialization_error_);
    auto guard = collection_->impl_->state.lock().unwrap();
    auto &state = *guard;
    auto built = build_layout(state, request);
    if (built.is_err())
        return Err(built.unwrap_err());
    return finish(rstd::move(built).unwrap(), state.allocator.clone());
}
#if !defined(__wasm32__) || !__is_target_os(unknown)
auto SystemTextService::glyph_line(GlyphLineRequest request) -> Result<TextLayout, TextError> {
    if (!collection_)
        return Err(initialization_error_);
    auto guard = collection_->impl_->state.lock().unwrap();
    auto built = build_glyph_line(*guard, request);
    if (!built)
        return Err(built.unwrap_err());
    return finish(built.unwrap(), guard->allocator.clone());
}
#endif
auto SystemTextService::finish(BuiltLayout result, TextAllocator allocator)
    -> Result<TextLayout, TextError> {
    for (auto &font : result.fonts) {
        auto rasterizer = Box<Rasterizer>::make(font.clone());
#if defined(__wasm32__) && __is_target_os(unknown)
        auto name = font->family.clone();
#else
        auto name = font->source->data.name.clone();
#endif
        result.data.fonts.push(
            FontInstance(font->id, rstd::move(name),
                         Box<FontRasterizer>::from_raw(
                             rstd::move(rasterizer).into_raw().template cast<FontRasterizer>()),
                         allocator.clone()));
    }
    return TextLayout::from_boundaries(rstd::move(result.data), rstd::move(allocator));
}
} // namespace vectext
