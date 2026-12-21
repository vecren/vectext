module;
#include <jni.h>
#include <rstd/macro.hpp>

module vectext;
import :platform.android;
import :platform.android_runtime;
import :font.state;
import :layout.shaping_font;
import :layout;
import :types;

using namespace rstd::prelude;
namespace vectext {
namespace {
struct AndroidShapeRange {
    jint first{};
    Index byte{}, nominal_glyph{};
    Scalar advance{};
};

struct AndroidPositionedGlyph {
    Index glyph;
    Point position;
};

class AndroidShaper {
    JNIEnv *env_;
    jobject font_;
    jclass shaper_{};
    jobject paint_{};
    jcharArray text_{};
    jint length_{};
    jmethodID shape_{}, count_{}, advance_{}, get_font_{}, equals_{}, glyph_{}, glyph_x_{},
        glyph_y_{}, advances_{};

    auto method(jclass type, const char *name, const char *signature) -> jmethodID {
        return type && !env_->ExceptionCheck() ? env_->GetMethodID(type, name, signature) : nullptr;
    }

  public:
    AndroidShaper(JNIEnv *env, const android::Face &face) : env_(env), font_(face.java_font()) {}

    auto prepare(const Font &font, const android::Face &face, slice<jchar> text, ref<str> language,
                 bool ligatures, slice<FontFeature> overrides) -> bool {
        if (!font_ || !face.java_typeface())
            return false;
        const auto paint_type = env_->FindClass("android/graphics/Paint");
        const auto ctor = method(paint_type, "<init>", "()V");
        const auto typeface = method(paint_type, "setTypeface",
                                     "(Landroid/graphics/Typeface;)Landroid/graphics/Typeface;");
        const auto size = method(paint_type, "setTextSize", "(F)V");
        const auto subpixel = method(paint_type, "setSubpixelText", "(Z)V");
        const auto linear = method(paint_type, "setLinearText", "(Z)V");
        const auto locale = method(paint_type, "setTextLocale", "(Ljava/util/Locale;)V");
        const auto features = method(paint_type, "setFontFeatureSettings", "(Ljava/lang/String;)V");
        advances_ = method(paint_type, "getTextRunAdvances", "([CIIIIZ[FI)F");
        if (!ctor || !typeface || !size || !subpixel || !linear || !locale || !features ||
            !advances_)
            return false;

        const auto locale_type = env_->FindClass("java/util/Locale");
        if (!locale_type)
            return false;
        const auto locale_tag = env_->GetStaticMethodID(locale_type, "forLanguageTag",
                                                        "(Ljava/lang/String;)Ljava/util/Locale;");
        if (!locale_tag)
            return false;
        const auto glyph_type = env_->FindClass("android/graphics/text/PositionedGlyphs");
        count_ = method(glyph_type, "glyphCount", "()I");
        advance_ = method(glyph_type, "getAdvance", "()F");
        get_font_ = method(glyph_type, "getFont", "(I)Landroid/graphics/fonts/Font;");
        glyph_ = method(glyph_type, "getGlyphId", "(I)I");
        glyph_x_ = method(glyph_type, "getGlyphX", "(I)F");
        glyph_y_ = method(glyph_type, "getGlyphY", "(I)F");
        if (!count_ || !advance_ || !get_font_ || !glyph_ || !glyph_x_ || !glyph_y_)
            return false;
        const auto font_type = env_->GetObjectClass(font_);
        equals_ = method(font_type, "equals", "(Ljava/lang/Object;)Z");
        if (!equals_)
            return false;
        shaper_ = env_->FindClass("android/graphics/text/TextRunShaper");
        if (!shaper_)
            return false;
        shape_ = env_->GetStaticMethodID(
            shaper_, "shapeTextRun",
            "([CIIIIFFZLandroid/graphics/Paint;)Landroid/graphics/text/PositionedGlyphs;");
        if (!shape_)
            return false;

        paint_ = env_->NewObject(paint_type, ctor);
        if (!paint_)
            return false;
        env_->CallObjectMethod(paint_, typeface, face.java_typeface());
        if (env_->ExceptionCheck())
            return false;
        env_->CallVoidMethod(paint_, size, jfloat(font.size));
        if (env_->ExceptionCheck())
            return false;
        env_->CallVoidMethod(paint_, subpixel, JNI_TRUE);
        if (env_->ExceptionCheck())
            return false;
        // Minikin truncates the requested size unless linear metrics are enabled.
        env_->CallVoidMethod(paint_, linear, JNI_TRUE);
        if (env_->ExceptionCheck())
            return false;
        Vec<char> tag;
        tag.reserve(language->len() + usize(1));
        for (auto byte : language->as_bytes()) {
            if (byte.to_primitive() >= 128)
                return false;
            tag.push(static_cast<char>(byte.to_primitive()));
        }
        tag.push('\0');
        const auto language_tag = env_->NewStringUTF(tag.as_slice().as_raw_ptr());
        if (!language_tag)
            return false;
        const auto preferred_locale =
            env_->CallStaticObjectMethod(locale_type, locale_tag, language_tag);
        if (!preferred_locale || env_->ExceptionCheck())
            return false;
        env_->CallVoidMethod(paint_, locale, preferred_locale);
        if (env_->ExceptionCheck())
            return false;
        if (!ligatures || !overrides.is_empty()) {
            Vec<char> values;
            const auto append = [&](const char *text) {
                for (; *text; ++text)
                    values.push(char(*text));
            };
            if (!ligatures)
                append("'liga' 0, 'clig' 0");
            for (const auto &feature : overrides) {
                if (!values.is_empty())
                    append(", ");
                values.push('\'');
                for (int shift = 24; shift >= 0; shift -= 8) {
                    const auto ch = (feature.tag >> shift) & 255;
                    if (ch < 32 || ch > 126 || ch == '\'')
                        return false;
                    values.push(char(ch));
                }
                append("' ");
                const auto value = rstd::format("{}", feature.value);
                for (auto byte : value.as_str()->as_bytes())
                    values.push(char(byte.to_primitive()));
            }
            values.push('\0');
            const auto settings = env_->NewStringUTF(values.as_slice().as_raw_ptr());
            if (!settings)
                return false;
            env_->CallVoidMethod(paint_, features, settings);
            if (env_->ExceptionCheck())
                return false;
        }
        length_ = jint(text.len().to_primitive());
        text_ = env_->NewCharArray(length_);
        if (!text_)
            return false;
        env_->SetCharArrayRegion(text_, 0, length_, text.as_raw_ptr());
        return !env_->ExceptionCheck();
    }

    auto measure() -> Result<Vec<jfloat>, TextError> {
        const auto result = env_->NewFloatArray(length_);
        if (!result)
            return Err(TextError::Font);
        env_->CallFloatMethod(paint_, advances_, text_, 0, length_, 0, length_, JNI_FALSE, result,
                              0);
        if (env_->ExceptionCheck())
            return Err(TextError::Font);
        Vec<jfloat> values;
        values.resize(usize(length_), 0.0f);
        env_->GetFloatArrayRegion(result, 0, length_, values.as_mut_slice().as_raw_ptr());
        if (env_->ExceptionCheck())
            return Err(TextError::Font);
        return Ok(rstd::move(values));
    }

    auto shape(jint begin, jint end, Index limit, bool read_positions = false)
        -> Result<Vec<AndroidPositionedGlyph>, TextError> {
        android::LocalFrame frame(env_, 8);
        if (!frame)
            return Err(TextError::Font);
        const auto shaped = env_->CallStaticObjectMethod(shaper_, shape_, text_, begin, end - begin,
                                                         0, length_, 0.0, 0.0, JNI_FALSE, paint_);
        if (!shaped || env_->ExceptionCheck())
            return Err(TextError::Font);
        const auto count = env_->CallIntMethod(shaped, count_);
        if (count < 0 || env_->ExceptionCheck())
            return Err(TextError::Font);
        if (Index(count) > limit)
            return Err(TextError::Limit);
        if (read_positions) {
            const auto advance = env_->CallFloatMethod(shaped, advance_);
            if (!finite(advance) || advance < 0 || env_->ExceptionCheck())
                return Err(TextError::Font);
        }
        Vec<AndroidPositionedGlyph> glyphs;
        glyphs.reserve(usize(count));
        jobject previous_font{};
        for (jint i{}; i < count; ++i) {
            const auto actual_font = env_->CallObjectMethod(shaped, get_font_, i);
            if (!actual_font || env_->ExceptionCheck())
                return Err(TextError::Font);
            if (previous_font && env_->IsSameObject(previous_font, actual_font)) {
                env_->DeleteLocalRef(actual_font);
            } else {
                if (!env_->IsSameObject(font_, actual_font) &&
                    !env_->CallBooleanMethod(font_, equals_, actual_font))
                    return Err(TextError::Unsupported);
                if (env_->ExceptionCheck())
                    return Err(TextError::Font);
                if (previous_font)
                    env_->DeleteLocalRef(previous_font);
                previous_font = actual_font;
            }
            const auto glyph = env_->CallIntMethod(shaped, glyph_, i);
            if (glyph <= 0 || env_->ExceptionCheck())
                return Err(TextError::Unsupported);
            Point position;
            if (read_positions) {
                position.x = env_->CallFloatMethod(shaped, glyph_x_, i);
                if (env_->ExceptionCheck())
                    return Err(TextError::Font);
                position.y = env_->CallFloatMethod(shaped, glyph_y_, i);
                if (!finite(position.x) || !finite(position.y) || env_->ExceptionCheck())
                    return Err(TextError::Font);
            }
            glyphs.push({Index(glyph), position});
        }
        return Ok(rstd::move(glyphs));
    }
};

auto match_glyphs(slice<AndroidPositionedGlyph> whole, usize offset,
                  slice<AndroidPositionedGlyph> part) -> bool {
    if (part.is_empty() || offset + part.len() > whole.len())
        return false;
    for (usize i{}; i < part.len(); ++i)
        if (part[i].glyph != whole[offset + i].glyph)
            return false;
    return true;
}

auto nominal_sequence(slice<AndroidShapeRange> ranges, slice<AndroidPositionedGlyph> sequence)
    -> bool {
    if (ranges.len() != sequence.len())
        return false;
    for (usize i{}; i < ranges.len(); ++i)
        if (ranges[i].advance <= 0 || ranges[i].nominal_glyph != sequence[i].glyph)
            return false;
    return true;
}

auto map_glyphs(AndroidShaper &shaper, slice<AndroidShapeRange> ranges,
                slice<AndroidPositionedGlyph> whole, jint length, Index limit)
    -> Result<Vec<usize>, TextError> {
    Vec<usize> counts;
    if (nominal_sequence(ranges, whole)) {
        counts.resize(ranges.len(), usize(1));
        return Ok(rstd::move(counts));
    }
    auto end_offset = [&](usize end) { return end < ranges.len() ? ranges[end].first : length; };
    usize matched{};
    for (usize first{}; first < ranges.len();) {
        auto end = first + usize(1);
        if (ranges[first].nominal_glyph)
            while (end < ranges.len() && ranges[end].nominal_glyph)
                ++end;
        if (end > first + usize(1)) {
            const auto part = rstd_try(shaper.shape(ranges[first].first, end_offset(end), limit));
            const auto span = slice<AndroidShapeRange>::from_raw_parts(
                ranges.as_raw_ptr() + first.to_primitive(), end - first);
            if (match_glyphs(whole, matched, part.as_slice()) &&
                nominal_sequence(span, part.as_slice())) {
                for (auto i = first; i < end; ++i)
                    counts.push(usize(1));
                matched += part.len();
                first = end;
                continue;
            }
        }
        // A ligature or mark can replace several source scalars. Attribute glyphs only
        // when the specified source range reproduces that part of the full run.
        for (; first < end; ++first) {
            const auto part =
                rstd_try(shaper.shape(ranges[first].first, end_offset(first + usize(1)), limit));
            if (!match_glyphs(whole, matched, part.as_slice()))
                return Err(TextError::Unsupported);
            matched += part.len();
            counts.push(part.len());
        }
    }
    if (matched != whole.len())
        return Err(TextError::Unsupported);
    return Ok(rstd::move(counts));
}

} // namespace

auto shape_latin(const Font &font, slice<AndroidShapeCharacter> characters,
                 const TextRequest &request, bool ligatures, slice<FontFeature> features)
    -> Result<TextBuffer<ShapedGlyph>, TextError> {
    TextBuffer<ShapedGlyph> result(font.allocator.clone());
    if (characters.is_empty() || !font.size)
        return Ok(rstd::move(result));
    auto state = font.native.lock().unwrap();
    android::Environment context;
    if (!context)
        return Err(TextError::Font);
    android::LocalFrame frame(context.env, 24);
    if (!frame)
        return Err(TextError::Font);

    TextBuffer<jchar> text(font.allocator.clone());
    TextBuffer<AndroidShapeRange> graphemes(font.allocator.clone());
    bool begins = true;
    for (const auto &character : characters) {
        if (begins)
            graphemes.push({jint(text.len().to_primitive()), character.byte,
                            character.grapheme_end ? character.nominal_glyph : Index{}});
        begins = character.grapheme_end;
        auto code = character.code;
        if (code <= 0xffff) {
            text.push(jchar(code));
        } else {
            code -= 0x10000;
            text.push(jchar(0xd800 + (code >> 10)));
            text.push(jchar(0xdc00 + (code & 0x3ff)));
        }
    }
    const auto length = jint(text.len().to_primitive());
    AndroidShaper shaper(context.env, state->face);
    if (!shaper.prepare(font, state->face, text.as_slice(), request.language, ligatures, features))
        return Err(TextError::Font);
    const auto values = rstd_try(shaper.measure());
    TextBuffer<AndroidShapeRange> ranges(font.allocator.clone());
    for (usize i{}; i < graphemes.len(); ++i) {
        auto grapheme = graphemes[i];
        const auto end = i + usize(1) < graphemes.len() ? graphemes[i + usize(1)].first : length;
        for (jint unit = grapheme.first; unit < end; ++unit)
            grapheme.advance += values[usize(unit)];
        if (!finite(grapheme.advance) || grapheme.advance < 0)
            return Err(TextError::Unsupported);
        // Android assigns a conjunct's width to its first UTF-16 position.
        if (!grapheme.advance && !ranges.is_empty())
            ranges[ranges.len() - usize(1)].nominal_glyph = 0;
        else
            ranges.push(rstd::move(grapheme));
    }
    const auto whole = rstd_try(shaper.shape(0, length, font.limits.glyphs, true));
    const auto counts = rstd_try(
        map_glyphs(shaper, ranges.as_slice(), whole.as_slice(), length, font.limits.glyphs));
    result.reserve(whole.len());
    usize at{};
    Scalar pen{};
    for (usize i{}; i < ranges.len(); ++i) {
        const auto &range = ranges[i];
        const auto count = counts[i];
        auto advance = range.advance;
        if (advance > 0)
            advance += font.bold_advance(request);
        for (usize j{}; j < count; ++j) {
            const auto &glyph = whole[at + j];
            result.push({glyph.glyph,
                         range.byte,
                         j + usize(1) == count ? advance : 0.0,
                         {glyph.position.x - pen, glyph.position.y},
                         i != usize()});
        }
        at += count;
        pen += range.advance;
    }
    return Ok(rstd::move(result));
}
} // namespace vectext
