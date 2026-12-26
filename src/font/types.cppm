export module vectext:font.types;
import :layout;
import :types;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace vectext {
struct BuiltLayout;
}
export namespace vectext {
enum class FontAccess { Collection, SourceOnly, GlyphIndices };
struct TextLimits {
    Index text_bytes{1048576}, glyphs{1048576}, fallback_attempts{128}, font_instances{1024};
    Index bitmap_extent{8192};
    Serial font_bytes{268435456}, bitmap_bytes{16777216};
};
struct FontCollectionOptions {
    bool system_fonts{true};
    // Fontconfig configuration; nonempty values are unsupported on other font backends.
    ref<str> config_file{""_str};
    TextLimits limits;
};
// font_bytes counts live font data, including the length of each shared file mapping once.
struct FontStats {
    Serial revision{}, font_bytes{}, instances{}, font_loads{}, font_hits{}, layouts{};
};
class FontCollection {
    struct Impl;
    rstd::sync::Arc<Impl> impl_;
    friend class SystemTextService;
    explicit FontCollection(rstd::sync::Arc<Impl> impl);

  public:
    static auto create(FontCollectionOptions options = {}, TextAllocator allocator = {})
        -> Result<FontCollection, TextError>;
    FontCollection(const FontCollection &other);
    FontCollection(FontCollection &&);
    auto operator=(const FontCollection &other) -> FontCollection &;
    auto operator=(FontCollection &&) -> FontCollection &;
    ~FontCollection();
    auto register_font(slice<unsigned char> bytes, Index face_index = 0,
                       Option<FontMetrics> metrics = {}, FontAccess access = FontAccess::Collection)
        -> Result<FontSource, TextError>;
    auto axes(FontSource source) const -> Result<Vec<FontAxis>, TextError>;
    auto add_font(slice<unsigned char> bytes, Index face_index = 0) -> Result<empty, TextError>;
    auto refresh() -> Result<empty, TextError>;
    void clear_cache();
    auto stats() const -> FontStats;
    auto revision() const -> Serial;
};
#if !defined(__wasm32__) || !__is_target_os(unknown)
// Byte ends partition UTF-8 text. An explicit glyph addresses the selected font source.
struct GlyphInput {
    Index byte_end{}, codepoint{};
    Option<Index> glyph;
    Option<Scalar> advance;
    Scalar spacing{};
};
struct GlyphLineRequest {
    ref<str> text{""_str}, family{"sans"_str};
    slice<GlyphInput> glyphs;
    Scalar size{16};
    Option<FontSource> source;
    bool bold{}, italic{};
};
#endif
class SystemTextService final : public TextService {
    auto finish(BuiltLayout, TextAllocator) -> Result<TextLayout, TextError>;
    Option<FontCollection> collection_;
    TextError initialization_error_{TextError::Font};

  public:
    SystemTextService();
    explicit SystemTextService(rstd::alloc::SharedAllocator allocator);
    explicit SystemTextService(FontCollection collection);
    ~SystemTextService();
    auto layout(TextRequest request) -> Result<TextLayout, TextError> override;
#if !defined(__wasm32__) || !__is_target_os(unknown)
    auto glyph_line(GlyphLineRequest request) -> Result<TextLayout, TextError>;
#endif
    auto collection() const -> Result<FontCollection, TextError> {
        if (collection_.is_none())
            return Err(initialization_error_);
        return Ok(FontCollection(*collection_));
    }
};
} // namespace vectext
