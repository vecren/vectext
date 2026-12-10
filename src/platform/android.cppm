module;
#include <jni.h>

module vectext:platform.android;
import :font;
import :platform.common;
import :platform.android_runtime;
import :platform.android.sfnt;
import :types;

namespace vectext::android {
using namespace rstd::prelude;
struct Config {
    bool system{};
};
struct Pattern {
    String path;
    Index index{};
    rstd::uint16_t weight{};
    bool italic{};
    Vec<FontVariation> axes;
};
struct SourceData {
    GlobalRef buffer, base_font;
    slice<u8> bytes;
    Sfnt metadata;
    Index index{};
    String name, family;
    bool bold{}, italic{};
    Pattern pattern;
};
class Face {
    const SourceData *source_{};
    Scalar size_{}, paint_size_{};
    TextLimits limits_;
    GlobalRef font_, typeface_, paint_, bounds_;

    auto measure_at(JNIEnv *env, Index glyph, Scalar size) -> Result<GlyphMetrics, TextError>;

  public:
    Scalar ascent{}, descent{}, height{};
    auto configure(const SourceData &source, Scalar size, TextLimits limits,
                   slice<FontVariation> variations) -> Result<empty, TextError>;
    auto glyph(Index codepoint) const -> Index;
    auto has_color_glyphs() const -> bool { return source_->metadata.color_capable; }
    auto glyph_color(Index) const -> GlyphColor {
        return has_color_glyphs() ? GlyphColor::Unsupported : GlyphColor::Monochrome;
    }
    auto measure(Index glyph) -> Result<GlyphMetrics, TextError>;
    auto outline(Index glyph, const TextAllocator &) const -> Result<GlyphOutline, TextError>;
    auto rasterize(Index glyph, Scalar scale, const TextAllocator &)
        -> Result<GlyphBitmap, TextError>;
    auto java_font() const -> jobject { return font_.get(); }
    auto java_typeface() const -> jobject { return typeface_.get(); }
};

auto make_config(bool system, ref<str> path) -> Result<Config, TextError>;
auto parse_source(Config &, TextBuffer<u8> bytes, Index index, ref<str> path)
    -> Result<SourceData, TextError>;
auto system_match(const Config &, TextRequest request, Index cp) -> Result<Pattern, TextError>;
auto copy_pattern(const Pattern &pattern) -> Pattern;
auto same_pattern(const Pattern &a, const Pattern &b) -> bool;
auto source_bytes(const SourceData &source) -> Serial;
auto source_bold(const SourceData &source) -> bool;
auto source_axes(const SourceData &source) -> Result<Vec<FontAxis>, TextError>;
auto initialize(Face &face, const SourceData &source, Scalar size, TextLimits limits,
                slice<FontVariation> variations) -> Result<empty, TextError>;
} // namespace vectext::android
