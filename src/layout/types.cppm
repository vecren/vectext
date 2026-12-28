export module vectext:layout.types;
export import vectext.error;
export import :boundaries;
import :types;
using namespace rstd::prelude;
using namespace rstd::literals;

namespace vectext::detail {
inline auto validate_name(ref<str> name, usize limit) -> Result<empty, TextError> {
    if (name->len() > limit)
        return Err(TextError::Limit);
    if (!rstd::str_::from_utf8(name->as_bytes()))
        return Err(TextError::InvalidUtf8);
    for (auto byte : name->as_bytes())
        if (byte == u8())
            return Err(TextError::InvalidValue);
    return Ok(empty{});
}
inline auto valid_font_weight(Option<unsigned> weight) -> bool {
    return !weight || (*weight >= 1 && *weight <= 1000);
}
inline auto requested_weight(Option<unsigned> weight, bool bold) -> Option<unsigned> {
    return weight || !bold ? weight : Some(700u);
}
inline auto valid_tab_stop_distance(Option<Scalar> value) -> bool {
    return !value || (finite(*value) && *value >= 1.0 / 64 && *value <= 1048576);
}
} // namespace vectext::detail

export namespace vectext {

enum class TextDirection { Auto, LeftToRight, RightToLeft };
enum class TextWrap { None, Word, WordOrCharacter, Character };
enum class TextLineBreakPolicy { Unicode, Web };
enum class TextAlignment { Natural, Start, End, Left, Right, Center };
inline constexpr auto valid_alignment(TextAlignment value) -> bool {
    return value >= TextAlignment::Natural && value <= TextAlignment::Center;
}
enum class TextAffinity { Downstream, Upstream };
enum class TextSpacingUnit { Logical, Em, PercentEm };
enum class TextSpacingArithmetic { Double, Float32 };
enum class TextSpacingPolicy { BetweenCharacters, Web };
struct TextSpacing {
    TextSpacingUnit unit{TextSpacingUnit::Logical};
    Scalar scale{1};
    TextSpacingArithmetic arithmetic{TextSpacingArithmetic::Double};
    TextSpacingPolicy policy{TextSpacingPolicy::BetweenCharacters};
    auto valid() const -> bool {
        return unit >= TextSpacingUnit::Logical && unit <= TextSpacingUnit::PercentEm &&
               finite(scale) && scale >= 0 &&
               (policy == TextSpacingPolicy::BetweenCharacters ||
                policy == TextSpacingPolicy::Web) &&
               (arithmetic == TextSpacingArithmetic::Double ||
                arithmetic == TextSpacingArithmetic::Float32);
    }
    auto resolve(Scalar size, Scalar value) const -> Result<Scalar, TextError> {
        if (!valid() || !finite(size) || size < 0 || !finite(value))
            return Err(TextError::InvalidValue);
        Scalar result;
        if (arithmetic == TextSpacingArithmetic::Float32) {
            if (size > __FLT_MAX__ || scale > __FLT_MAX__ || __builtin_fabs(value) > __FLT_MAX__)
                return Err(TextError::Limit);
            float basis = unit == TextSpacingUnit::Logical ? 1.0f : float(size);
            if (unit == TextSpacingUnit::PercentEm)
                basis = basis * .01f;
            basis = basis * float(scale);
            float resolved = float(value) * basis;
            result = resolved;
        } else if (unit == TextSpacingUnit::Logical && scale == 1)
            result = value;
        else {
            auto basis = unit == TextSpacingUnit::Logical ? Scalar(1) : size;
            if (unit == TextSpacingUnit::PercentEm)
                basis *= .01;
            basis *= scale;
            result = value * basis;
        }
        if (!finite(result))
            return Err(TextError::Limit);
        return Ok(result);
    }
    auto operator==(const TextSpacing &) const -> bool = default;
};

// Metrics are expressed in em units and belong to one registered font source.
struct FontMetrics {
    Scalar ascent{}, descent{}, height{};
    auto valid() const -> bool {
        return finite(ascent) && finite(descent) && finite(height) && ascent >= 0 && descent >= 0 &&
               height > 0 && ascent <= 64 && descent <= 64 && height <= 64 && ascent + descent > 0;
    }
    auto operator==(const FontMetrics &) const -> bool = default;
};
struct FontSource {
    Serial collection{}, source{};
    friend auto operator==(const FontSource &, const FontSource &) -> bool = default;
};
constexpr auto font_axis_tag(char a, char b, char c, char d) -> Index {
    return (Index(static_cast<unsigned char>(a)) << 24) |
           (Index(static_cast<unsigned char>(b)) << 16) |
           (Index(static_cast<unsigned char>(c)) << 8) | Index(static_cast<unsigned char>(d));
}
struct FontAxis {
    Index tag{};
    Scalar minimum{}, default_value{}, maximum{};
    friend auto operator==(const FontAxis &, const FontAxis &) -> bool = default;
};
struct FontFeature {
    Index tag{};
    Index value{1};
    auto operator==(const FontFeature &) const -> bool = default;
};
struct FontVariation {
    Index tag{};
    Scalar value{};
    friend auto operator==(const FontVariation &, const FontVariation &) -> bool = default;
};
enum class FontVariationMode { Exact, MatchAxes };
enum class TextOverflow {
    Clip,
    ThreeDots,
    Ellipsis,
    // Keep lines past the cap hidden, but mark truncation only if the remaining text exceeds the
    // width.
    EllipsisIfSuffixExceedsWidth,
};
enum class TextTabs { Stops, Ignore };
enum class TextWhitespace { Preserve, TrimWrap };
enum class InvalidText { Reject, Replace };
struct TextFontStyle {
    bool bold{}, italic{};
    Option<Scalar> size{};
    Option<unsigned> weight{};
    ref<str> family{"sans"_str};
    Option<FontSource> source{};
    slice<String> fallback_families;
    slice<FontVariation> variations;
    FontVariationMode variation_mode{FontVariationMode::Exact};
    auto requested_weight() const -> Option<unsigned> {
        return detail::requested_weight(weight, bold);
    }
    auto resolved_weight() const -> unsigned { return requested_weight().unwrap_or(400u); }
    auto operator==(const TextFontStyle &) const -> bool = default;
};
struct TextFontSpan {
    TextRange range;
    Option<bool> bold, italic;
    Option<Scalar> size{}; // Absolute logical pixels; absent keeps the inherited size.
    Option<unsigned> weight{};
    Option<ref<str>> family{};
    Option<FontSource> source{};
    slice<String> fallback_families;
    Scalar min_line_height{}; // Applies only to lines containing visible text from this range.
    Option<Scalar> character_spacing{};
    slice<FontFeature> features;
    Option<slice<FontVariation>> variations;

    auto apply(TextFontStyle inherited) const -> TextFontStyle {
        if (weight || bold.is_some()) {
            inherited.weight = weight;
            inherited.bold = !weight && *bold;
        }
        if (italic)
            inherited.italic = *italic;
        if (size)
            inherited.size = size;
        if (family) {
            inherited.family = *family;
            inherited.fallback_families = fallback_families;
        }
        if (family || source) {
            if (inherited.source != source && inherited.variation_mode == FontVariationMode::Exact)
                inherited.variations = {};
            inherited.source = source;
        }
        if (variations)
            inherited.variations = *variations;
        return inherited;
    }
    auto operator==(const TextFontSpan &) const -> bool = default;
};
class TextFontSpans {
    friend struct TextRequest;
    struct Data {
        struct Family {
            String name;
            Vec<String> fallbacks;
        };
        String text;
        Vec<Family> families;
        Vec<Vec<FontFeature>> features;
        Vec<Vec<FontVariation>> variations;
        Vec<TextFontSpan> spans;
        Data(ref<str> text, Vec<TextFontSpan> spans)
            : text(String::make(text)), spans(rstd::move(spans)) {
            usize count{};
            for (const auto &span : this->spans)
                if (span.family)
                    ++count;
            families.reserve(count);
            for (auto &span : this->spans) {
                if (!span.features.is_empty()) {
                    features.push(Vec<FontFeature>::from(span.features));
                    span.features = features[features.len() - usize(1)].as_slice();
                }
                if (span.variations) {
                    variations.push(Vec<FontVariation>::from(*span.variations));
                    span.variations = Some(variations[variations.len() - usize(1)].as_slice());
                }
                if (!span.family)
                    continue;
                families.push(
                    {String::make(*span.family), Vec<String>::from(span.fallback_families)});
                const auto &owned = families[families.len() - usize(1)];
                span.family = Some(owned.name.as_str());
                span.fallback_families = owned.fallbacks.as_slice();
            }
        }
    };
    Option<rstd::sync::Arc<Data>> data_;
    TextFontSpans(ref<str> text, Vec<TextFontSpan> spans)
        : data_(Some(rstd::sync::Arc<Data>::make(text, rstd::move(spans)))) {}

  public:
    TextFontSpans() = default;
    TextFontSpans(const TextFontSpans &other)
        : data_(other.data_.is_some() ? Some(other.data_->clone())
                                      : None<rstd::sync::Arc<Data>>()) {}
    auto operator=(const TextFontSpans &other) -> TextFontSpans & {
        if (this != &other)
            data_ =
                other.data_.is_some() ? Some(other.data_->clone()) : None<rstd::sync::Arc<Data>>();
        return *this;
    }
    TextFontSpans(TextFontSpans &&) = default;
    auto operator=(TextFontSpans &&) -> TextFontSpans & = default;
    static auto create(ref<str> text, slice<TextFontSpan> spans)
        -> Result<TextFontSpans, TextError>;
    auto spans() const -> slice<TextFontSpan> {
        return data_.is_some() ? (*data_)->spans.as_slice() : slice<TextFontSpan>{};
    }
    auto matches(ref<str> text) const -> bool {
        return data_.is_none() || (*data_)->text.as_str() == text;
    }
    auto span_at(Index byte) const [[clang::lifetimebound]] -> const TextFontSpan * {
        auto values = spans();
        usize first{}, last = values.len();
        while (first < last) {
            auto middle = first + (last - first) / usize(2);
            const auto &span = values[middle];
            if (byte < span.range.start)
                last = middle;
            else if (byte >= span.range.end)
                first = middle + usize(1);
            else
                return &span;
        }
        return nullptr;
    }
    auto style(Index byte, TextFontStyle inherited = {}) const -> TextFontStyle {
        const auto *span = span_at(byte);
        return span ? span->apply(inherited) : inherited;
    }
    auto operator==(const TextFontSpans &other) const -> bool {
        if (data_.is_none() || other.data_.is_none())
            return data_.is_none() && other.data_.is_none();
        return rstd::sync::Arc<Data>::ptr_eq(*data_, *other.data_) ||
               ((*data_)->text == (*other.data_)->text && spans() == other.spans());
    }
};
enum class TextInlineUnit { Logical, Em };
enum class TextInlineEdge { None, Start, End };
struct TextInlineObject {
    TextRange range;
    Scalar advance{}, ascent{}, descent{};
    Rect ink;
    TextInlineUnit unit{TextInlineUnit::Logical};
    TextInlineEdge edge{TextInlineEdge::None};
    auto valid() const -> bool {
        return finite(advance) && advance >= 0 && finite(ascent) && ascent >= 0 &&
               finite(descent) && descent >= 0 && ink.valid() &&
               (unit == TextInlineUnit::Logical || unit == TextInlineUnit::Em) &&
               edge >= TextInlineEdge::None && edge <= TextInlineEdge::End;
    }
    auto scaled(Scalar em) const -> Result<TextInlineObject, TextError> {
        if (!valid() || !finite(em) || em < 0)
            return Err(TextError::InvalidValue);
        auto factor = unit == TextInlineUnit::Em ? em : 1;
        TextInlineObject result{
            range,
            advance * factor,
            ascent * factor,
            descent * factor,
            {ink.x * factor, ink.y * factor, ink.width * factor, ink.height * factor},
            TextInlineUnit::Logical,
            edge};
        if (!result.valid() || result.advance > 1048576 ||
            result.ascent + result.descent > 1048576 || __builtin_fabs(result.ink.x) > 1048576 ||
            __builtin_fabs(result.ink.y) > 1048576 || result.ink.width > 1048576 ||
            result.ink.height > 1048576)
            return Err(TextError::Limit);
        return Ok(result);
    }
    auto operator==(const TextInlineObject &) const -> bool = default;
};
class TextInlineObjects {
    struct Data {
        String text;
        Vec<TextInlineObject> objects;
        Data(ref<str> text, Vec<TextInlineObject> objects)
            : text(String::make(text)), objects(rstd::move(objects)) {}
    };
    Option<rstd::sync::Arc<Data>> data_;
    TextInlineObjects(ref<str> text, Vec<TextInlineObject> objects)
        : data_(Some(rstd::sync::Arc<Data>::make(text, rstd::move(objects)))) {}

  public:
    TextInlineObjects() = default;
    TextInlineObjects(const TextInlineObjects &other)
        : data_(other.data_.is_some() ? Some(other.data_->clone())
                                      : None<rstd::sync::Arc<Data>>()) {}
    auto operator=(const TextInlineObjects &other) -> TextInlineObjects & {
        if (this != &other)
            data_ =
                other.data_.is_some() ? Some(other.data_->clone()) : None<rstd::sync::Arc<Data>>();
        return *this;
    }
    TextInlineObjects(TextInlineObjects &&) = default;
    auto operator=(TextInlineObjects &&) -> TextInlineObjects & = default;
    static auto create(ref<str> text, slice<TextInlineObject> objects)
        -> Result<TextInlineObjects, TextError>;
    auto objects() const -> slice<TextInlineObject> {
        return data_.is_some() ? (*data_)->objects.as_slice() : slice<TextInlineObject>{};
    }
    auto matches(ref<str> text) const -> bool {
        return data_.is_none() || (*data_)->text.as_str() == text;
    }
    auto overlaps(TextRange range) const -> bool {
        auto values = objects();
        usize first{}, last = values.len();
        while (first < last) {
            auto middle = first + (last - first) / usize(2);
            if (values[middle].range.end <= range.start)
                first = middle + usize(1);
            else
                last = middle;
        }
        return range.start < range.end && first < values.len() &&
               values[first].range.start < range.end;
    }
    auto operator==(const TextInlineObjects &other) const -> bool {
        if (data_.is_none() || other.data_.is_none())
            return data_.is_none() && other.data_.is_none();
        return rstd::sync::Arc<Data>::ptr_eq(*data_, *other.data_) ||
               ((*data_)->text == (*other.data_)->text && objects() == other.objects());
    }
};
struct TextAutoSize {
    Scalar minimum{}, maximum{}, increment{.05};
    auto valid() const -> bool {
        return finite(minimum) && finite(maximum) && finite(increment) && minimum >= 0 &&
               (minimum == 0 || minimum >= 1.0 / 64) && maximum >= minimum &&
               (maximum == 0 || maximum >= 1.0 / 64) && maximum <= 16384 && increment > 0 &&
               (minimum != 0 || maximum == 0 || increment >= 1.0 / 64) &&
               (maximum - minimum) / increment <= 65536;
    }
    auto operator==(const TextAutoSize &) const -> bool = default;
};
// Preferred UTF-8 break positions for the word-based wrap modes.
class TextLineBreaks {
    struct Data {
        String text;
        Vec<Index> positions;
        Data(ref<str> text, slice<Index> positions)
            : text(String::make(text)), positions(Vec<Index>::from(positions)) {}
    };
    Option<rstd::sync::Arc<Data>> data_;
    TextLineBreaks(ref<str> text, slice<Index> positions)
        : data_(Some(rstd::sync::Arc<Data>::make(text, positions))) {}

  public:
    TextLineBreaks() = default;
    TextLineBreaks(const TextLineBreaks &other)
        : data_(other.data_.is_some() ? Some(other.data_->clone())
                                      : None<rstd::sync::Arc<Data>>()) {}
    auto operator=(const TextLineBreaks &other) -> TextLineBreaks & {
        if (this != &other)
            data_ =
                other.data_.is_some() ? Some(other.data_->clone()) : None<rstd::sync::Arc<Data>>();
        return *this;
    }
    TextLineBreaks(TextLineBreaks &&) = default;
    auto operator=(TextLineBreaks &&) -> TextLineBreaks & = default;
    static auto create(ref<str> text, slice<Index> positions) -> Result<TextLineBreaks, TextError>;
    auto present() const -> bool { return data_.is_some(); }
    auto positions() const -> slice<Index> {
        return present() ? (*data_)->positions.as_slice() : slice<Index>{};
    }
    auto matches(ref<str> text) const -> bool {
        return !present() || (*data_)->text.as_str() == text;
    }
    auto operator==(const TextLineBreaks &other) const -> bool {
        if (!present() || !other.present())
            return present() == other.present();
        return rstd::sync::Arc<Data>::ptr_eq(*data_, *other.data_) ||
               ((*data_)->text == (*other.data_)->text && positions() == other.positions());
    }
};
enum class TextLineMetrics { AllFonts, PrimaryFont, RoundedFonts, RoundedPrimaryFont };
enum class TextLineAdvance { LineBox, FontHeight, FixedHeight, ExactHeight };
inline constexpr auto valid_line_advance(TextLineAdvance mode, bool has_height) -> bool {
    return mode == TextLineAdvance::LineBox || mode == TextLineAdvance::FontHeight ||
           (has_height &&
            (mode == TextLineAdvance::FixedHeight || mode == TextLineAdvance::ExactHeight));
}
enum class TextLineHeightAlignment { Top, Center, Bottom };
enum class GlyphHinting { None, Light, Default, Medium, Full };
inline constexpr auto valid_hinting(GlyphHinting value) -> bool {
    return value >= GlyphHinting::None && value <= GlyphHinting::Full;
}
// Insets apply to lines starting above bottom in paragraph coordinates.
struct TextLineBand {
    Scalar bottom, left, right;
};
struct TextRequest {
    ref<str> text{""_str}, family{"sans"_str}, language{"und"_str};
    Scalar size{16};
    Option<Scalar> width{};
    TextDirection direction{TextDirection::Auto};
    TextWrap wrap{TextWrap::WordOrCharacter};
    bool bold{}, italic{};
    TextAlignment alignment{TextAlignment::Natural};
    Scalar line_spacing{};
    Option<FontSource> source;
    Index max_lines{};
    TextOverflow overflow{TextOverflow::Clip};
    TextTabs tabs{TextTabs::Stops};
    TextWhitespace whitespace{TextWhitespace::Preserve};
    // Byte input is decoded once; all result indices refer to normalized text().
    Option<slice<u8>> bytes;
    InvalidText invalid_text{InvalidText::Reject};
    const TextBoundaries *boundaries{};
    TextInlineObjects inline_objects;
    TextFontSpans font_spans;
    Scalar character_spacing{};
    TextSpacing spacing;
    Option<Scalar> height;
    Option<TextAutoSize> auto_size;
    TextLineBreaks line_breaks;
    TextLineMetrics line_metrics{TextLineMetrics::AllFonts};
    TextLineAdvance line_advance{TextLineAdvance::LineBox};
    // Exact coordinates require an explicit source. MatchAxes clamps per face during fallback.
    slice<FontVariation> variations;
    FontVariationMode variation_mode{FontVariationMode::Exact};
    // FixedHeight fixes the advance. ExactHeight also fixes the logical box, allowing negative
    // leading.
    Option<Scalar> line_height;
    TextLineHeightAlignment line_height_alignment{TextLineHeightAlignment::Center};
    GlyphHinting hinting{GlyphHinting::Default};
    // Fixed logical-pixel interval for TextTabs::Stops. Unset uses the primary font's space
    // advance.
    Option<Scalar> tab_stop_distance;
    // OpenType weight (1..1000) overrides bold. An unset regular style keeps the source default.
    Option<unsigned> weight{};
    slice<String> fallback_families;
    // Override alignment only for lines wider than the requested width.
    Option<TextAlignment> overflow_alignment;
    slice<TextLineBand> line_bands;
    Scalar first_line_indent{};
    bool indent_right{}, trailing_empty_line{true};
    TextLineBreakPolicy line_break_policy{TextLineBreakPolicy::Unicode};
    // Resolve the primary family independently of hints contributed by later fallbacks.
    bool ordered_families{};
    // Keep nominal advances when synthetic bold expands the glyph ink.
    bool preserve_advance_on_embolden{};
    auto requested_weight() const -> Option<unsigned> {
        return detail::requested_weight(weight, bold);
    }
    auto resolved_weight() const -> unsigned { return requested_weight().unwrap_or(400u); }
    auto font_style() const -> TextFontStyle {
        return {bold,       italic,        {}, weight, family, source, fallback_families,
                variations, variation_mode};
    }

    void resolve_font_sources(auto lookup) {
        const auto base = font_style();
        if (!source)
            source = lookup(base);
        const auto spans = font_spans.spans();
        Vec<TextFontSpan> resolved;
        for (usize i{}; i < spans.len(); ++i) {
            const auto &span = spans[i];
            if (span.source || (base.source && !span.family))
                continue;
            const auto style = span.apply(base);
            if (!span.family && style.italic == base.italic &&
                style.requested_weight() == base.requested_weight())
                continue;
            const auto selected = lookup(style);
            if (selected == (span.family ? None<FontSource>() : source))
                continue;
            if (resolved.is_empty())
                resolved = Vec<TextFontSpan>::from(spans);
            resolved[i].source = selected;
            // An explicit family suppresses inheritance of the paragraph's registered source.
            if (!selected) {
                resolved[i].family = Some(ref<str>(base.family));
                resolved[i].fallback_families = base.fallback_families;
            }
        }
        if (!resolved.is_empty())
            font_spans = TextFontSpans((*font_spans.data_)->text.as_str(), rstd::move(resolved));
    }
};
struct TextFormat {
    ref<str> family{"sans"_str}, language{"und"_str};
    Scalar size{16};
    TextDirection direction{TextDirection::Auto};
    TextWrap wrap{TextWrap::WordOrCharacter};
    bool bold{}, italic{};
    TextAlignment alignment{TextAlignment::Natural};
    Scalar line_spacing{};
    Scalar character_spacing{};
    TextSpacing spacing;
    Index max_lines{};
    TextOverflow overflow{TextOverflow::Clip};
    Option<TextAutoSize> auto_size;
    Option<FontSource> source;
    TextLineBreaks line_breaks;
    TextWhitespace whitespace{TextWhitespace::Preserve};
    TextLineMetrics line_metrics{TextLineMetrics::AllFonts};
    TextLineAdvance line_advance{TextLineAdvance::LineBox};
    Option<Scalar> line_height;
    TextLineHeightAlignment line_height_alignment{TextLineHeightAlignment::Center};
    GlyphHinting hinting{GlyphHinting::Default};
    Option<Scalar> tab_stop_distance;
    Option<unsigned> weight{};
    auto requested_weight() const -> Option<unsigned> {
        return detail::requested_weight(weight, bold);
    }
    auto resolved_weight() const -> unsigned { return requested_weight().unwrap_or(400u); }
    auto operator==(const TextFormat &) const -> bool = default;
    auto valid() const -> bool {
        return finite(size) && size >= 0 && finite(line_spacing) && line_spacing >= 0 &&
               finite(character_spacing) && spacing.valid() &&
               detail::valid_tab_stop_distance(tab_stop_distance) &&
               detail::valid_font_weight(weight) &&
               (whitespace >= TextWhitespace::Preserve && whitespace <= TextWhitespace::TrimWrap) &&
               (line_metrics >= TextLineMetrics::AllFonts &&
                line_metrics <= TextLineMetrics::RoundedPrimaryFont) &&
               valid_line_advance(line_advance, line_height.is_some()) &&
               (line_height.is_none() || (finite(*line_height) && *line_height >= 0)) &&
               (line_height_alignment >= TextLineHeightAlignment::Top &&
                line_height_alignment <= TextLineHeightAlignment::Bottom) &&
               valid_hinting(hinting) &&
               (overflow >= TextOverflow::Clip &&
                overflow <= TextOverflow::EllipsisIfSuffixExceedsWidth) &&
               (auto_size.is_none() || auto_size->valid()) && valid_alignment(alignment) &&
               (direction == TextDirection::Auto || direction == TextDirection::LeftToRight ||
                direction == TextDirection::RightToLeft) &&
               (wrap == TextWrap::None || wrap == TextWrap::Word ||
                wrap == TextWrap::WordOrCharacter || wrap == TextWrap::Character);
    }
};
struct GlyphRasterOptions {
    GlyphHinting hinting{GlyphHinting::None};
    // Quarter-pixel horizontal phase, applied to coverage relative to the integer origin.
    unsigned x_phase{};
    bool autohint{};

    auto supports_x_phase() const -> bool {
        return hinting == GlyphHinting::None || hinting == GlyphHinting::Light;
    }
    auto valid() const -> bool {
        return valid_hinting(hinting) && hinting != GlyphHinting::Default && x_phase < 4 &&
               (x_phase == 0 || supports_x_phase());
    }
    auto operator==(const GlyphRasterOptions &) const -> bool = default;
};
struct GlyphBitmap {
    Index width{}, height{};
    Point origin;
    Scalar scale{1};
    TextBuffer<unsigned char> coverage;
};
enum class GlyphColor { Monochrome, Color, Unsupported };
struct GlyphForeground {
    // Opaque sRGB. Text opacity is applied when the glyph image is composited.
    unsigned char r{}, g{}, b{};
    auto operator==(const GlyphForeground &) const -> bool = default;
};
struct ColorGlyphBitmap {
    Index width{}, height{};
    Point origin;
    Scalar scale{1};
    // Tightly packed, top-down RGBA8 in linear sRGB, with premultiplied alpha.
    TextBuffer<unsigned char> rgba;
};
enum class GlyphOutlineVerb { Move, Line, Quadratic, Cubic, Close };
struct GlyphOutlineCommand {
    GlyphOutlineVerb verb;
    Point end, control1, control2;
};
struct GlyphOutline {
    TextBuffer<GlyphOutlineCommand> commands;
};
#if defined(__wasm32__) && __is_target_os(unknown)
struct CanvasGlyph {
    ref<str> font, text;
};
#endif
struct MathGlyph {
    Index glyph;
    Scalar advance;
    Rect ink;
};
struct MathMetrics {
    Scalar axis, rule, numerator_gap, denominator_gap, numerator_shift, denominator_shift;
    Scalar script_scale, scriptscript_scale, superscript_shift, subscript_shift, script_gap;
    Scalar radical_gap, radical_rule, operator_height;
};
struct FontRasterizer {
    virtual ~FontRasterizer() = default;
    // The resolved family of the face, or empty if the backend cannot identify it.
    virtual auto family() const -> ref<str> { return ""_str; }
    virtual auto vertical_math_variant(Index, Scalar) const -> Option<MathGlyph> { return None(); }
    virtual auto math_metrics(bool) const -> Option<MathMetrics> { return None(); }
#if defined(__wasm32__) && __is_target_os(unknown)
    virtual auto canvas_glyph(Index) const -> Option<CanvasGlyph> { return None(); }
#endif
    // Concurrent rasterization is opt-in for custom implementations.
    virtual auto concurrent_rasterization() const -> bool { return false; }
    virtual auto supports_raster_options() const -> bool { return false; }
    virtual auto native_raster_options(GlyphHinting preference, Scalar) const
        -> GlyphRasterOptions {
        return {preference == GlyphHinting::Default ? GlyphHinting::Light : preference};
    }
    virtual auto rasterize(Index glyph, Scalar scale) const -> Result<GlyphBitmap, TextError> = 0;
    virtual auto rasterize(Index glyph, Scalar scale, GlyphRasterOptions options) const
        -> Result<GlyphBitmap, TextError> {
        if (options != GlyphRasterOptions{})
            return Err(TextError::Unsupported);
        return rasterize(glyph, scale);
    }
    // Metadata only. Unsupported means the backend cannot produce color for this glyph or face.
    virtual auto glyph_color(Index) const -> GlyphColor { return GlyphColor::Monochrome; }
    virtual auto color_uses_foreground(Index) const -> bool { return false; }
    // No color image leaves the caller free to request coverage instead.
    virtual auto rasterize_color(Index, Scalar, GlyphRasterOptions) const
        -> Result<Option<ColorGlyphBitmap>, TextError> {
        return Ok(None());
    }
    virtual auto rasterize_color(Index glyph, Scalar scale, GlyphRasterOptions options,
                                 GlyphForeground) const
        -> Result<Option<ColorGlyphBitmap>, TextError> {
        return rasterize_color(glyph, scale, options);
    }
    virtual auto outline(Index) const -> Result<GlyphOutline, TextError> {
        return Err(TextError::Unsupported);
    }
};
class SystemTextService;
class FontInstance {
    struct Data {
        Serial id;
        String name;
        Box<FontRasterizer> rasterizer;
        Data(Serial id, String name, Box<FontRasterizer> rasterizer)
            : id(id), name(rstd::move(name)), rasterizer(rstd::move(rasterizer)) {}
    };
    rstd::sync::Arc<Data> data_;

    friend class SystemTextService;
    FontInstance(Serial id, String name, Box<FontRasterizer> rasterizer, TextAllocator allocator)
        : data_(rstd::sync::Arc<Data>::make_in(rstd::move(allocator), id, rstd::move(name),
                                               rstd::move(rasterizer))) {}

  public:
    FontInstance(String name, Box<FontRasterizer> rasterizer)
        : data_(rstd::sync::Arc<Data>::make(new_identity(), rstd::move(name),
                                            rstd::move(rasterizer))) {}
    FontInstance(const FontInstance &other) : data_(other.data_.clone()) {}
    auto operator=(const FontInstance &other) -> FontInstance & {
        if (this != &other)
            data_ = other.data_.clone();
        return *this;
    }
    FontInstance(FontInstance &&) = default;
    auto operator=(FontInstance &&) -> FontInstance & = default;
    auto concurrent_rasterization() const -> bool {
        return data_->rasterizer->concurrent_rasterization();
    }
    auto supports_raster_options() const -> bool {
        return data_->rasterizer->supports_raster_options();
    }
    auto native_raster_options(GlyphHinting preference, Scalar device_scale) const
        -> GlyphRasterOptions {
        return data_->rasterizer->native_raster_options(preference, device_scale);
    }
    auto id() const -> Serial { return data_->id; }
    auto name() const -> ref<str> { return data_->name.as_str(); }
    auto family() const -> ref<str> { return data_->rasterizer->family(); }
    auto vertical_math_variant(Index glyph, Scalar height) const -> Option<MathGlyph> {
        return data_->rasterizer->vertical_math_variant(glyph, height);
    }
    auto math_metrics(bool display) const -> Option<MathMetrics> {
        return data_->rasterizer->math_metrics(display);
    }
#if defined(__wasm32__) && __is_target_os(unknown)
    auto canvas_glyph(Index glyph) const -> Option<CanvasGlyph> {
        return data_->rasterizer->canvas_glyph(glyph);
    }
#endif
    auto glyph_color(Index glyph) const -> GlyphColor {
        return data_->rasterizer->glyph_color(glyph);
    }
    auto color_uses_foreground(Index glyph) const -> bool {
        return data_->rasterizer->color_uses_foreground(glyph);
    }
    // Coordinates are relative to the glyph baseline at the layout size, with Y pointing down.
    auto outline(Index glyph) const -> Result<GlyphOutline, TextError> {
        return data_->rasterizer->outline(glyph);
    }
    auto rasterize(Index glyph, Scalar scale, GlyphRasterOptions options = {}) const
        -> Result<GlyphBitmap, TextError>;
    auto rasterize_color(Index glyph, Scalar scale, GlyphRasterOptions options = {},
                         GlyphForeground foreground = {}) const
        -> Result<Option<ColorGlyphBitmap>, TextError>;
};
struct TextGlyph {
    Index font{}, glyph{}, byte_start{}, byte_end{}, line{};
    Point position;
    Scalar advance{};
    bool drawable{true}, missing{}, synthetic{};
    Scalar x_offset{}; // Shift from the logical pen to the positioned glyph.
};
struct TextLine {
    Index byte_start{}, byte_end{}, glyph_start{}, glyph_end{};
    Rect logical, ink;
    Scalar baseline{};
    Scalar ascent{}, descent{};
    // Font extents exclude inline objects and extra leading.
    Scalar font_ascent{}, font_descent{};
};
struct TextRun {
    Index font{}, byte_start{}, byte_end{}, glyph_start{}, glyph_end{}, line{};
};
struct TextHit {
    Index byte_index{};
    bool inside{};
    TextAffinity affinity{TextAffinity::Downstream};
};
struct TextCaret {
    Rect bounds;
    Index line{~Index{}};
};
struct TextRangeBox {
    Index line{};
    Rect bounds;
    Scalar baseline{};
    auto operator==(const TextRangeBox &) const -> bool = default;
};
struct TextInlineBox {
    Index object{}, line{};
    Rect logical, ink;
};
struct TextQueries {
    virtual ~TextQueries() = default;
    virtual auto hit(Point point) const -> Result<TextHit, TextError> = 0;
    virtual auto caret(Index byte_index) const -> Result<TextCaret, TextError> = 0;
    virtual auto caret(Index byte_index, TextAffinity) const -> Result<TextCaret, TextError> {
        return caret(byte_index);
    }
};
struct FontWidths {
    Scalar average{}, maximum{}, zero{};
};
struct TextLayoutData {
    String text;
    Rect logical, ink;
    Scalar baseline{};
    Index missing_glyphs{};
    TextBuffer<FontInstance> fonts;
    TextBuffer<TextGlyph> glyphs;
    TextBuffer<TextLine> lines;
    Box<TextQueries> queries;
    TextBuffer<TextRun> runs;
    Serial revision{};
    Option<TextRange> hidden;
    TextBoundaries boundaries;
    TextInlineObjects inline_objects;
    TextBuffer<TextInlineBox> inline_boxes;
    TextFontSpans font_spans;
    Scalar character_spacing{};
    TextSpacing spacing;
    Option<Scalar> resolved_spacing;
    Option<Scalar> font_size;
    TextLineBreaks line_breaks;
    bool emergency_wrap{};
    Option<Scalar> line_height;
    TextLineHeightAlignment line_height_alignment{TextLineHeightAlignment::Center};
    GlyphHinting hinting{GlyphHinting::Default};
    TextLineAdvance line_advance{TextLineAdvance::LineBox};
    Option<Scalar> tab_stop_distance;
    FontWidths primary_widths;
};
class TextLayout {
    struct Data {
        Serial id{new_identity()};
        TextLayoutData value;
        explicit Data(TextLayoutData value) : value(rstd::move(value)) {}
    };
    rstd::sync::Arc<Data> data_;
    explicit TextLayout(TextLayoutData data, TextAllocator allocator)
        : data_(rstd::sync::Arc<Data>::make_in(rstd::move(allocator), rstd::move(data))) {}

  public:
    TextLayout(const TextLayout &other) : data_(other.data_.clone()) {}
    auto operator=(const TextLayout &other) -> TextLayout & {
        if (this != &other)
            data_ = other.data_.clone();
        return *this;
    }
    TextLayout(TextLayout &&) = default;
    auto operator=(TextLayout &&) -> TextLayout & = default;
    static auto create(TextLayoutData data, TextAllocator allocator = {})
        -> Result<TextLayout, TextError>;

  private:
    friend class SystemTextService;
    static auto from_boundaries(TextLayoutData data, TextAllocator allocator)
        -> Result<TextLayout, TextError>;

  public:
    auto id() const -> Serial { return data_->id; }
    auto text() const -> ref<str> { return data_->value.boundaries.text(); }
    auto logical_bounds() const -> Rect { return data_->value.logical; }
    // Font extents retain interline spacing, without leading after the last line.
    auto typographic_bounds() const -> Rect;
    auto ink_bounds() const -> Rect { return data_->value.ink; }
    auto baseline() const -> Scalar { return data_->value.baseline; }
    auto missing_glyphs() const -> Index { return data_->value.missing_glyphs; }
    auto glyphs() const -> slice<TextGlyph> { return data_->value.glyphs.as_slice(); }
    auto fonts() const -> slice<FontInstance> { return data_->value.fonts.as_slice(); }
    auto runs() const -> slice<TextRun> { return data_->value.runs.as_slice(); }
    auto hidden_range() const -> Option<TextRange> { return data_->value.hidden; }
    auto revision() const -> Serial { return data_->value.revision; }
    auto font_size() const -> Option<Scalar> { return data_->value.font_size; }
    auto primary_widths() const -> FontWidths { return data_->value.primary_widths; }
    auto line_height() const -> Option<Scalar> { return data_->value.line_height; }
    auto line_height_alignment() const -> TextLineHeightAlignment {
        return data_->value.line_height_alignment;
    }
    auto line_advance() const -> TextLineAdvance { return data_->value.line_advance; }
    auto hinting() const -> GlyphHinting { return data_->value.hinting; }
    auto tab_stop_distance() const -> Option<Scalar> { return data_->value.tab_stop_distance; }
    auto lines() const -> slice<TextLine> { return data_->value.lines.as_slice(); }
    auto boundaries() const -> const TextBoundaries & { return data_->value.boundaries; }
    auto inline_objects() const -> const TextInlineObjects & { return data_->value.inline_objects; }
    auto font_spans() const -> const TextFontSpans & { return data_->value.font_spans; }
    auto character_spacing() const -> Scalar { return data_->value.character_spacing; }
    auto spacing() const -> const TextSpacing & { return data_->value.spacing; }
    auto resolved_character_spacing() const -> Scalar {
        const auto &value = data_->value;
        return value.resolved_spacing ? *value.resolved_spacing : value.character_spacing;
    }
    auto line_breaks() const -> const TextLineBreaks & { return data_->value.line_breaks; }
    auto emergency_wrap() const -> bool { return data_->value.emergency_wrap; }
    auto inline_boxes() const -> slice<TextInlineBox> {
        return data_->value.inline_boxes.as_slice();
    }
    // Logical advances cover whole intersecting clusters, excluding synthetic glyphs.
    auto range_boxes(TextRange range) const -> Result<Vec<TextRangeBox>, TextError>;
    auto hit(Point point) const -> Result<TextHit, TextError>;
    auto caret(Index byte_index, TextAffinity affinity = TextAffinity::Downstream) const
        -> Result<TextCaret, TextError>;
    auto caret_grapheme(Index byte_index, TextAffinity affinity = TextAffinity::Downstream) const
        -> Result<TextCaret, TextError>;
    auto hit_grapheme(Point point) const -> Result<TextHit, TextError>;
};
struct TextService {
    virtual ~TextService() = default;
    virtual auto layout(TextRequest request) -> Result<TextLayout, TextError> = 0;
};
} // namespace vectext
