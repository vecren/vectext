module;
#include <android/bitmap.h>
#include <jni.h>
#include <string.h>

module vectext;
import :types;
import :platform.android;
import :platform.android_runtime;
import :platform.android.sfnt;

namespace vectext::android {
using namespace rstd::prelude;

namespace {
struct Api {
    GlobalRef byte_buffer, font_builder, axis, family_builder, fallback_builder, paint, rect,
        metrics, bitmap, canvas;
    GlobalRef alpha8;
    jmethodID allocate_buffer{}, new_font_builder{}, set_index{}, set_axes{}, build_font{},
        new_axis{}, font_style{};
    jmethodID new_family_builder{}, build_family{}, new_fallback_builder{}, set_style{},
        build_typeface{};
    jmethodID new_paint{}, set_hinting{}, set_size{}, new_rect{}, new_metrics{}, glyph_bounds{},
        font_metrics{};
    jmethodID create_bitmap{}, new_canvas{}, draw_glyphs{}, recycle_bitmap{};
    jfieldID left{}, top{}, right{}, bottom{}, ascent{}, descent{}, leading{};
    bool ready{};

    explicit Api(JNIEnv *env) {
        LocalFrame frame(env, 24);
        if (!frame)
            return;
        auto load_class = [&](const char *name) {
            return GlobalRef(env, env->ExceptionCheck() ? nullptr : env->FindClass(name));
        };
        auto method = [&](const GlobalRef &type, const char *name,
                          const char *signature) -> jmethodID {
            return type && !env->ExceptionCheck()
                       ? env->GetMethodID(static_cast<jclass>(type.get()), name, signature)
                       : nullptr;
        };
        auto static_method = [&](const GlobalRef &type, const char *name,
                                 const char *signature) -> jmethodID {
            return type && !env->ExceptionCheck()
                       ? env->GetStaticMethodID(static_cast<jclass>(type.get()), name, signature)
                       : nullptr;
        };
        auto field = [&](const GlobalRef &type, const char *name) -> jfieldID {
            return type && !env->ExceptionCheck()
                       ? env->GetFieldID(static_cast<jclass>(type.get()), name, "F")
                       : nullptr;
        };

        byte_buffer = load_class("java/nio/ByteBuffer");
        auto font = load_class("android/graphics/fonts/Font");
        font_builder = load_class("android/graphics/fonts/Font$Builder");
        axis = load_class("android/graphics/fonts/FontVariationAxis");
        family_builder = load_class("android/graphics/fonts/FontFamily$Builder");
        fallback_builder = load_class("android/graphics/Typeface$CustomFallbackBuilder");
        paint = load_class("android/graphics/Paint");
        rect = load_class("android/graphics/RectF");
        metrics = load_class("android/graphics/Paint$FontMetrics");
        bitmap = load_class("android/graphics/Bitmap");
        canvas = load_class("android/graphics/Canvas");
        auto mode = load_class("android/graphics/Bitmap$Config");

        allocate_buffer = static_method(byte_buffer, "allocateDirect", "(I)Ljava/nio/ByteBuffer;");
        new_font_builder = method(font_builder, "<init>", "(Ljava/nio/ByteBuffer;)V");
        set_index = method(font_builder, "setTtcIndex", "(I)Landroid/graphics/fonts/Font$Builder;");
        set_axes = method(
            font_builder, "setFontVariationSettings",
            "([Landroid/graphics/fonts/FontVariationAxis;)Landroid/graphics/fonts/Font$Builder;");
        build_font = method(font_builder, "build", "()Landroid/graphics/fonts/Font;");
        new_axis = method(axis, "<init>", "(Ljava/lang/String;F)V");
        font_style = method(font, "getStyle", "()Landroid/graphics/fonts/FontStyle;");
        new_family_builder = method(family_builder, "<init>", "(Landroid/graphics/fonts/Font;)V");
        build_family = method(family_builder, "build", "()Landroid/graphics/fonts/FontFamily;");
        new_fallback_builder =
            method(fallback_builder, "<init>", "(Landroid/graphics/fonts/FontFamily;)V");
        set_style = method(fallback_builder, "setStyle",
                           "(Landroid/graphics/fonts/FontStyle;)Landroid/graphics/"
                           "Typeface$CustomFallbackBuilder;");
        build_typeface = method(fallback_builder, "build", "()Landroid/graphics/Typeface;");

        new_paint = method(paint, "<init>", "(I)V");
        set_hinting = method(paint, "setHinting", "(I)V");
        set_size = method(paint, "setTextSize", "(F)V");
        new_rect = method(rect, "<init>", "()V");
        new_metrics = method(metrics, "<init>", "()V");
        glyph_bounds =
            method(font, "getGlyphBounds", "(ILandroid/graphics/Paint;Landroid/graphics/RectF;)F");
        font_metrics = method(font, "getMetrics",
                              "(Landroid/graphics/Paint;Landroid/graphics/Paint$FontMetrics;)V");
        left = field(rect, "left");
        top = field(rect, "top");
        right = field(rect, "right");
        bottom = field(rect, "bottom");
        ascent = field(metrics, "ascent");
        descent = field(metrics, "descent");
        leading = field(metrics, "leading");

        create_bitmap =
            static_method(bitmap, "createBitmap",
                          "(IILandroid/graphics/Bitmap$Config;)Landroid/graphics/Bitmap;");
        recycle_bitmap = method(bitmap, "recycle", "()V");
        new_canvas = method(canvas, "<init>", "(Landroid/graphics/Bitmap;)V");
        draw_glyphs = method(canvas, "drawGlyphs",
                             "([II[FIILandroid/graphics/fonts/Font;Landroid/graphics/Paint;)V");
        if (!mode || env->ExceptionCheck())
            return;
        auto config_class = static_cast<jclass>(mode.get());
        auto alpha =
            env->GetStaticFieldID(config_class, "ALPHA_8", "Landroid/graphics/Bitmap$Config;");
        if (!alpha)
            return;
        auto value = env->GetStaticObjectField(config_class, alpha);
        if (value && !env->ExceptionCheck())
            alpha8 = GlobalRef(env, value);
        ready = bool(alpha8) && !env->ExceptionCheck();
    }
};

auto android_api(JNIEnv *env) -> const Api * {
    static const Api api(env);
    return api.ready ? &api : nullptr;
}

auto build_font(JNIEnv *env, const Api &api, jobject buffer, Index index,
                slice<FontVariation> variations) -> jobject {
    auto builder =
        env->NewObject(static_cast<jclass>(api.font_builder.get()), api.new_font_builder, buffer);
    if (!builder || env->ExceptionCheck())
        return nullptr;
    env->CallObjectMethod(builder, api.set_index, jint(index));
    if (env->ExceptionCheck())
        return nullptr;
    if (!variations.is_empty()) {
        auto axis_class = static_cast<jclass>(api.axis.get());
        auto axes =
            env->NewObjectArray(jsize(variations.len().to_primitive()), axis_class, nullptr);
        if (!axes || env->ExceptionCheck())
            return nullptr;
        jsize at{};
        for (auto variation : variations) {
            const char tag[]{char(variation.tag >> 24), char(variation.tag >> 16),
                             char(variation.tag >> 8), char(variation.tag), 0};
            for (unsigned i{}; i < 4; ++i)
                if (tag[i] < ' ' || tag[i] > '~')
                    return nullptr;
            auto name = env->NewStringUTF(tag);
            if (!name || env->ExceptionCheck())
                return nullptr;
            auto axis = env->NewObject(axis_class, api.new_axis, name, jfloat(variation.value));
            env->DeleteLocalRef(name);
            if (!axis || env->ExceptionCheck())
                return nullptr;
            env->SetObjectArrayElement(axes, at++, axis);
            env->DeleteLocalRef(axis);
            if (env->ExceptionCheck())
                return nullptr;
        }
        env->CallObjectMethod(builder, api.set_axes, axes);
        if (env->ExceptionCheck())
            return nullptr;
    }
    return env->CallObjectMethod(builder, api.build_font);
}

auto build_typeface(JNIEnv *env, const Api &api, jobject font) -> jobject {
    auto family_builder =
        env->NewObject(static_cast<jclass>(api.family_builder.get()), api.new_family_builder, font);
    if (!family_builder || env->ExceptionCheck())
        return nullptr;
    auto family = env->CallObjectMethod(family_builder, api.build_family);
    if (!family || env->ExceptionCheck())
        return nullptr;
    auto style = env->CallObjectMethod(font, api.font_style);
    if (!style || env->ExceptionCheck())
        return nullptr;
    auto builder = env->NewObject(static_cast<jclass>(api.fallback_builder.get()),
                                  api.new_fallback_builder, family);
    if (!builder || env->ExceptionCheck())
        return nullptr;
    env->CallObjectMethod(builder, api.set_style, style);
    if (env->ExceptionCheck())
        return nullptr;
    return env->CallObjectMethod(builder, api.build_typeface);
}
} // namespace

auto parse_source(Config &, TextBuffer<u8> bytes, Index index, ref<str> path)
    -> Result<SourceData, TextError> {
    if (index > 0x7fff'ffff || bytes.len().to_primitive() > 0x7fff'ffff)
        return Err(TextError::Limit);
    auto parsed = read_sfnt(bytes.as_slice(), index);
    if (parsed.is_err())
        return Err(parsed.unwrap_err());
    auto metadata = rstd::move(parsed).unwrap();
    Environment current;
    auto *env = current.env;
    LocalFrame frame(env, 12);
    if (!frame)
        return Err(TextError::Font);
    auto *api = android_api(env);
    if (!api)
        return Err(TextError::Font);
    auto buffer =
        env->CallStaticObjectMethod(static_cast<jclass>(api->byte_buffer.get()),
                                    api->allocate_buffer, jint(bytes.len().to_primitive()));
    if (!buffer || env->ExceptionCheck())
        return Err(TextError::Font);
    auto *data = static_cast<rstd::byte *>(env->GetDirectBufferAddress(buffer));
    if (!data || env->ExceptionCheck())
        return Err(TextError::Font);
    // Java owns the storage because the platform can retain the typeface after a native source is
    // released.
    memcpy(data, bytes.as_slice().as_raw_ptr(), bytes.len().to_primitive());
    auto font = build_font(env, *api, buffer, index, {});
    if (!font || env->ExceptionCheck())
        return Err(TextError::Font);
    GlobalRef retained_buffer(env, buffer);
    if (!retained_buffer || env->ExceptionCheck())
        return Err(TextError::Font);
    GlobalRef retained_font(env, font);
    if (!retained_font || env->ExceptionCheck())
        return Err(TextError::Font);
    auto view = slice<u8>::from_raw_parts(data, bytes.len());
    const bool bold = metadata.bold, italic = metadata.italic;
    Pattern pattern{String::make(path), index, rstd::uint16_t(bold ? 700 : 400), italic};
    auto name = rstd::move(metadata.name);
    auto family = rstd::move(metadata.family);
    return Ok(SourceData{rstd::move(retained_buffer), rstd::move(retained_font), view,
                         rstd::move(metadata), index, rstd::move(name), rstd::move(family), bold,
                         italic, rstd::move(pattern)});
}

auto Face::configure(const SourceData &source, Scalar size, TextLimits limits,
                     slice<FontVariation> variations) -> Result<empty, TextError> {
    Environment current;
    auto *env = current.env;
    LocalFrame frame(env, 32);
    if (!frame)
        return Err(TextError::Font);
    auto *api = android_api(env);
    if (!api)
        return Err(TextError::Font);
    auto font = variations.is_empty()
                    ? source.base_font.get()
                    : build_font(env, *api, source.buffer.get(), source.index, variations);
    if (!font || env->ExceptionCheck())
        return Err(TextError::Font);
    auto typeface = build_typeface(env, *api, font);
    if (!typeface || env->ExceptionCheck())
        return Err(TextError::Font);

    constexpr jint anti_alias_flag = 1;
    constexpr jint hinting_off = 0;
    auto paint =
        env->NewObject(static_cast<jclass>(api->paint.get()), api->new_paint, anti_alias_flag);
    if (!paint || env->ExceptionCheck())
        return Err(TextError::Font);
    env->CallVoidMethod(paint, api->set_size, jfloat(size));
    if (env->ExceptionCheck())
        return Err(TextError::Font);
    env->CallVoidMethod(paint, api->set_hinting, hinting_off);
    if (env->ExceptionCheck())
        return Err(TextError::Font);
    auto rect = env->NewObject(static_cast<jclass>(api->rect.get()), api->new_rect);
    if (!rect || env->ExceptionCheck())
        return Err(TextError::Font);
    auto metrics = env->NewObject(static_cast<jclass>(api->metrics.get()), api->new_metrics);
    if (!metrics || env->ExceptionCheck())
        return Err(TextError::Font);
    env->CallVoidMethod(font, api->font_metrics, paint, metrics);
    if (env->ExceptionCheck())
        return Err(TextError::Font);
    ascent = -env->GetFloatField(metrics, api->ascent);
    descent = env->GetFloatField(metrics, api->descent);
    height = ascent + descent + env->GetFloatField(metrics, api->leading);

    font_ = GlobalRef(env, font);
    if (!font_ || env->ExceptionCheck())
        return Err(TextError::Font);
    typeface_ = GlobalRef(env, typeface);
    if (!typeface_ || env->ExceptionCheck())
        return Err(TextError::Font);
    paint_ = GlobalRef(env, paint);
    if (!paint_ || env->ExceptionCheck())
        return Err(TextError::Font);
    bounds_ = GlobalRef(env, rect);
    if (!bounds_ || env->ExceptionCheck())
        return Err(TextError::Font);
    source_ = &source;
    paint_size_ = size;
    size_ = size;
    limits_ = limits;
    return Ok(empty{});
}

auto Face::glyph(Index codepoint) const -> Index {
    return source_->metadata.glyph(source_->bytes, codepoint);
}

auto Face::measure_at(JNIEnv *env, Index glyph, Scalar size) -> Result<GlyphMetrics, TextError> {
    if (glyph >= source_->metadata.glyph_count)
        return Err(TextError::InvalidIndex);
    const auto &api = *android_api(env);
    if (paint_size_ != size) {
        env->CallVoidMethod(paint_.get(), api.set_size, jfloat(size));
        if (env->ExceptionCheck())
            return Err(TextError::Font);
        paint_size_ = size;
    }
    auto bounds = bounds_.get();
    const auto advance =
        env->CallFloatMethod(font_.get(), api.glyph_bounds, jint(glyph), paint_.get(), bounds);
    if (env->ExceptionCheck())
        return Err(TextError::Font);
    const Scalar left = env->GetFloatField(bounds, api.left);
    const Scalar top = env->GetFloatField(bounds, api.top);
    const Scalar right = env->GetFloatField(bounds, api.right);
    const Scalar bottom = env->GetFloatField(bounds, api.bottom);
    Rect ink{left, top, right - left, bottom - top};
    if (!ink.valid() || !finite(advance))
        return Err(TextError::Font);
    return Ok(GlyphMetrics{advance, ink});
}

auto Face::measure(Index glyph) -> Result<GlyphMetrics, TextError> {
    Environment current;
    if (!current)
        return Err(TextError::Font);
    auto result = measure_at(current.env, glyph, size_);
    if (current.env->ExceptionCheck())
        current.env->ExceptionClear();
    return result;
}

auto Face::outline(Index glyph, const TextAllocator &) const -> Result<GlyphOutline, TextError> {
    return Err(glyph < source_->metadata.glyph_count ? TextError::Unsupported
                                                     : TextError::InvalidIndex);
}

auto Face::rasterize(Index glyph, Scalar scale, const TextAllocator &allocator)
    -> Result<GlyphBitmap, TextError> {
    const auto size = size_ * scale;
    if (!finite(size) || size <= 0 || size > __FLT_MAX__)
        return Err(TextError::Limit);
    Environment current;
    auto *env = current.env;
    LocalFrame frame(env, 12);
    if (!frame)
        return Err(TextError::Raster);
    auto measured = measure_at(env, glyph, size);
    if (measured.is_err())
        return Err(measured.unwrap_err());
    const auto ink = measured->ink;
    if (!ink.width || !ink.height)
        return Ok(GlyphBitmap{0, 0, {}, scale, {}});
    const auto left = __builtin_floor(ink.x) - 1;
    const auto top = __builtin_floor(ink.y) - 1;
    const auto width = __builtin_ceil(ink.x + ink.width) + 1 - left;
    const auto height = __builtin_ceil(ink.y + ink.height) + 1 - top;
    if (width <= 0 || height <= 0 || width > limits_.bitmap_extent ||
        height > limits_.bitmap_extent || width * height > limits_.bitmap_bytes)
        return Err(TextError::Limit);

    const auto &api = *android_api(env);
    auto bitmap =
        env->CallStaticObjectMethod(static_cast<jclass>(api.bitmap.get()), api.create_bitmap,
                                    jint(width), jint(height), api.alpha8.get());
    if (!bitmap || env->ExceptionCheck())
        return Err(TextError::Raster);
    auto canvas = env->NewObject(static_cast<jclass>(api.canvas.get()), api.new_canvas, bitmap);
    if (!canvas || env->ExceptionCheck())
        return Err(TextError::Raster);
    auto ids = env->NewIntArray(1);
    if (!ids || env->ExceptionCheck())
        return Err(TextError::Raster);
    const jint id = jint(glyph);
    env->SetIntArrayRegion(ids, 0, 1, &id);
    if (env->ExceptionCheck())
        return Err(TextError::Raster);
    auto positions = env->NewFloatArray(2);
    if (!positions || env->ExceptionCheck())
        return Err(TextError::Raster);
    const jfloat origin[]{jfloat(-left), jfloat(-top)};
    env->SetFloatArrayRegion(positions, 0, 2, origin);
    if (env->ExceptionCheck())
        return Err(TextError::Raster);
    env->CallVoidMethod(canvas, api.draw_glyphs, ids, 0, positions, 0, 1, font_.get(),
                        paint_.get());
    if (env->ExceptionCheck())
        return Err(TextError::Raster);

    AndroidBitmapInfo info{};
    if (AndroidBitmap_getInfo(env, bitmap, &info) != ANDROID_BITMAP_RESULT_SUCCESS ||
        info.format != ANDROID_BITMAP_FORMAT_A_8 || info.width != Index(width) ||
        info.height != Index(height) || info.stride < info.width)
        return Err(TextError::Raster);
    TextBuffer<unsigned char> coverage(allocator.clone());
    coverage.resize(usize(info.width) * usize(info.height), 0);
    void *pixels{};
    if (AndroidBitmap_lockPixels(env, bitmap, &pixels) != ANDROID_BITMAP_RESULT_SUCCESS)
        return Err(TextError::Raster);
    if (pixels)
        for (Index row{}; row < info.height; ++row)
            memcpy(coverage.as_mut_slice().as_raw_ptr() + usize(row * info.width).to_primitive(),
                   static_cast<const unsigned char *>(pixels) +
                       usize(row).to_primitive() * info.stride,
                   info.width);
    if (AndroidBitmap_unlockPixels(env, bitmap) != ANDROID_BITMAP_RESULT_SUCCESS || !pixels)
        return Err(TextError::Raster);
    env->CallVoidMethod(bitmap, api.recycle_bitmap);
    if (env->ExceptionCheck())
        return Err(TextError::Raster);
    return Ok(GlyphBitmap{info.width, info.height, {left, top}, scale, rstd::move(coverage)});
}
} // namespace vectext::android
