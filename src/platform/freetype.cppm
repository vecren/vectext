module vectext:platform.freetype;
import :font;
import :layout;
import :types;
import :ffi.harfbuzz;
import :platform.colr;
import :platform.common;
import vectext.ffi.freetype;
import rstd.sys.libc;
using namespace rstd::prelude;
namespace vectext::freetype {
namespace ft = ffi::freetype;
namespace hb = ffi::harfbuzz;
class Library {
    using Layout = rstd::alloc::Layout;
    struct alignas(rstd::sys::libc::max_align_t) Block {
        Layout layout;
    };

    TextAllocator allocator_;
    ft::FT_MemoryRec_ memory_{this, allocate, release, reallocate};
    ft::CustomLibrary native_;

    static auto block_layout(long bytes) noexcept -> Option<Layout> {
        if (bytes <= 0)
            return None();
        auto size = usize(static_cast<rstd::size_t>(bytes)).checked_add(usize(sizeof(Block)));
        return size ? Layout::from_size_align(*size, usize(alignof(Block))) : None();
    }

    static auto block(void *payload) noexcept -> Block * {
        return reinterpret_cast<Block *>(static_cast<char *>(payload) - sizeof(Block));
    }

    static auto payload(void *storage, Layout layout) noexcept -> void * {
        return rstd::construct_at(static_cast<Block *>(storage), Block{layout}) + 1;
    }

    static auto allocator(ft::FT_Memory memory) noexcept -> const TextAllocator & {
        return static_cast<const Library *>(memory->user)->allocator_;
    }

    static auto allocate(ft::FT_Memory memory, long bytes) noexcept -> void * {
        auto layout = block_layout(bytes);
        if (!layout)
            return nullptr;
        auto allocation = allocator(memory).allocate(*layout);
        return allocation ? payload(allocation->pointer, *layout) : nullptr;
    }

    static void release(ft::FT_Memory memory, void *address) noexcept {
        if (address) {
            auto *storage = block(address);
            allocator(memory).deallocate(storage, storage->layout);
        }
    }

    static auto reallocate(ft::FT_Memory memory, long, long bytes, void *address) noexcept
        -> void * {
        if (bytes == 0) {
            release(memory, address);
            return nullptr;
        }
        if (!address)
            return allocate(memory, bytes);
        auto layout = block_layout(bytes);
        if (!layout)
            return nullptr;
        auto *storage = block(address);
        auto old = storage->layout;
        const auto &owner = allocator(memory);
        auto allocation = layout->size() >= old.size() ? owner.grow(storage, old, *layout)
                                                       : owner.shrink(storage, old, *layout);
        return allocation ? payload(allocation->pointer, *layout) : nullptr;
    }

  public:
    Library() = default;
    Library(const Library &) = delete;
    auto operator=(const Library &) -> Library & = delete;

    auto initialize(const TextAllocator &allocator) -> bool {
        if (native_)
            return true;
        allocator_ = allocator.clone();
        if (ft::FT_New_Library(&memory_, native_.put()))
            return false;
        ft::FT_Add_Default_Modules(native_.get());
        ft::FT_Set_Default_Properties(native_.get());
        return true;
    }

    auto get() const -> ft::FT_Library { return native_.get(); }
};
struct VariationDescription {
    ft::FT_Library library;
    ft::FT_MM_Var *data{};
    explicit VariationDescription(ft::FT_Library library) : library(library) {}
    VariationDescription(const VariationDescription &) = delete;
    auto operator=(const VariationDescription &) -> VariationDescription & = delete;
    ~VariationDescription() {
        if (data)
            ft::FT_Done_MM_Var(library, data);
    }
    auto resolve(ft::FT_Face face) -> Result<Vec<ft::FT_Fixed>, TextError> {
        if (ft::FT_Get_MM_Var(face, &data) || !data)
            return Err(TextError::Font);
        if (data->num_axis > 4096)
            return Err(TextError::Limit);
        Vec<ft::FT_Fixed> values;
        values.resize(usize(data->num_axis), ft::FT_Fixed{});
        if (ft::FT_Get_Var_Design_Coordinates(face, data->num_axis,
                                              values.as_mut_slice().as_raw_ptr()))
            return Err(TextError::Font);
        return Ok(rstd::move(values));
    }
};

auto open_face(Library &library, ft::Face &face, slice<u8> bytes, Index index,
               const TextAllocator &allocator, bool allow_unmapped = false)
    -> Result<empty, TextError> {
    if (!library.initialize(allocator) ||
        ft::FT_New_Memory_Face(library.get(),
                               reinterpret_cast<const unsigned char *>(bytes.as_raw_ptr()),
                               bytes.len().to_primitive(), index, face.put()) ||
        (!ft::is_scalable(face.get()) && !(ft::has_color(face.get()) && face->num_fixed_sizes)) ||
        (ft::FT_Select_Charmap(face.get(), ft::FT_ENCODING_UNICODE) && !allow_unmapped))
        return Err(TextError::Font);
    return Ok(empty{});
}

auto axes(slice<u8> bytes, Index index, const TextAllocator &allocator)
    -> Result<Vec<FontAxis>, TextError> {
    Library library;
    ft::Face face;
    auto opened = open_face(library, face, bytes, index, allocator);
    if (opened.is_err())
        return Err(opened.unwrap_err());
    Vec<FontAxis> result;
    if (!ft::has_variations(face.get()))
        return Ok(rstd::move(result));
    VariationDescription variation(library.get());
    auto defaults = variation.resolve(face.get());
    if (defaults.is_err())
        return Err(defaults.unwrap_err());
    for (unsigned i{}; i < variation.data->num_axis; ++i) {
        const auto &axis = variation.data->axis[i];
        result.push({Index(axis.tag), axis.minimum / 65536.0, (*defaults)[usize(i)] / 65536.0,
                     axis.maximum / 65536.0});
    }
    return Ok(rstd::move(result));
}

auto apply_variations(ft::FT_Library library, ft::FT_Face face, slice<FontVariation> requested)
    -> Result<empty, TextError> {
    if (requested.is_empty())
        return Ok(empty{});
    VariationDescription variation(library);
    auto loaded = variation.resolve(face);
    if (loaded.is_err())
        return Err(loaded.unwrap_err());
    auto values = rstd::move(loaded).unwrap();
    for (unsigned i{}; i < variation.data->num_axis; ++i) {
        const auto &axis = variation.data->axis[i];
        for (auto coordinate : requested) {
            if (coordinate.tag != axis.tag)
                continue;
            const auto fixed = coordinate.value * 65536;
            if (!finite(fixed) || fixed < Scalar(axis.minimum) || fixed > Scalar(axis.maximum))
                return Err(TextError::Font);
            values[usize(i)] = static_cast<ft::FT_Fixed>(fixed);
        }
    }
    if (ft::FT_Set_Var_Design_Coordinates(face, variation.data->num_axis,
                                          values.as_mut_slice().as_raw_ptr()))
        return Err(TextError::Font);
    return Ok(empty{});
}

auto outline_point(const ft::FT_Vector *point) -> Point {
    return {point->x / 64.0, -(point->y / 64.0)};
}
auto bitmap_coverage(const ft::FT_Bitmap &bitmap, TextLimits limits,
                     const TextAllocator &allocator = {})
    -> Result<TextBuffer<unsigned char>, TextError> {
    if (bitmap.width > limits.bitmap_extent || bitmap.rows > limits.bitmap_extent ||
        Serial(bitmap.width) * bitmap.rows > limits.bitmap_bytes)
        return Err(TextError::Limit);
    TextBuffer<unsigned char> pixels(allocator.clone());
    if (!bitmap.width || !bitmap.rows)
        return Ok(rstd::move(pixels));
    if (bitmap.pixel_mode != ft::FT_PIXEL_MODE_GRAY && bitmap.pixel_mode != ft::FT_PIXEL_MODE_MONO)
        return Err(TextError::Unsupported);
    auto pitch = bitmap.pitch < 0 ? -static_cast<rstd::int64_t>(bitmap.pitch) : bitmap.pitch;
    auto row_bytes =
        bitmap.pixel_mode == ft::FT_PIXEL_MODE_MONO ? (Serial(bitmap.width) + 7) / 8 : bitmap.width;
    if (!bitmap.buffer || static_cast<Serial>(pitch) < row_bytes ||
        (bitmap.pixel_mode == ft::FT_PIXEL_MODE_GRAY &&
         (bitmap.num_grays < 2 || bitmap.num_grays > 256)))
        return Err(TextError::Raster);
    pixels.reserve(usize(bitmap.width) * usize(bitmap.rows));
    for (Index y = 0; y < bitmap.rows; ++y) {
        auto row = bitmap.buffer + (bitmap.pitch < 0 ? bitmap.rows - 1 - y : y) * pitch;
        for (Index x = 0; x < bitmap.width; ++x) {
            unsigned value;
            if (bitmap.pixel_mode == ft::FT_PIXEL_MODE_MONO)
                value = (row[x / 8] & (0x80 >> (x % 8))) ? 255 : 0;
            else {
                if (row[x] >= bitmap.num_grays)
                    return Err(TextError::Raster);
                value =
                    (unsigned(row[x]) * 255 + (bitmap.num_grays - 1) / 2) / (bitmap.num_grays - 1);
            }
            pixels.push(static_cast<unsigned char>(value));
        }
    }
    return Ok(rstd::move(pixels));
}

auto resize_strike(ColorGlyphBitmap bitmap, Scalar ratio, Scalar phase, TextLimits limits)
    -> Result<ColorGlyphBitmap, TextError> {
    if ((ratio == 1 && phase == 0) || !bitmap.width || !bitmap.height)
        return Ok(rstd::move(bitmap));
    if (ratio <= 0)
        return Ok(ColorGlyphBitmap{0, 0, {}, bitmap.scale, {}});
    const Scalar x0 = bitmap.origin.x * ratio + phase, y0 = bitmap.origin.y * ratio;
    const Scalar left = __builtin_floor(x0), top = __builtin_floor(y0);
    const Scalar width = __builtin_ceil(x0 + bitmap.width * ratio) - left;
    const Scalar height = __builtin_ceil(y0 + bitmap.height * ratio) - top;
    if (width > limits.bitmap_extent || height > limits.bitmap_extent ||
        width * height * 4 > limits.bitmap_bytes)
        return Err(TextError::Limit);
    ColorGlyphBitmap output{Index(width),
                            Index(height),
                            {left, top},
                            bitmap.scale,
                            TextBuffer<unsigned char>(bitmap.rgba.allocator().clone())};
    output.rgba.reserve(usize(Serial(output.width) * output.height * 4));
    auto sample = [&](int x, int y, unsigned channel) -> Scalar {
        if (x < 0 || y < 0 || Index(x) >= bitmap.width || Index(y) >= bitmap.height)
            return 0;
        return bitmap.rgba[usize((Serial(y) * bitmap.width + x) * 4 + channel)];
    };
    for (Index y{}; y < output.height; ++y) {
        const auto v =
            __builtin_fmin(bitmap.height, __builtin_fmax(-1., (top + y + .5 - y0) / ratio - .5));
        const auto iy = static_cast<int>(__builtin_floor(v));
        const auto fy = v - iy;
        for (Index x{}; x < output.width; ++x) {
            const auto u = __builtin_fmin(bitmap.width,
                                          __builtin_fmax(-1., (left + x + .5 - x0) / ratio - .5));
            const auto ix = static_cast<int>(__builtin_floor(u));
            const auto fx = u - ix;
            for (unsigned channel{}; channel < 4; ++channel) {
                const auto a =
                    sample(ix, iy, channel) * (1 - fx) + sample(ix + 1, iy, channel) * fx;
                const auto b =
                    sample(ix, iy + 1, channel) * (1 - fx) + sample(ix + 1, iy + 1, channel) * fx;
                output.rgba.push(static_cast<unsigned char>(a * (1 - fy) + b * fy + .5));
            }
        }
    }
    return Ok(rstd::move(output));
}

struct Face {
    Library library;
    ft::Face face;
    Scalar size{}, ascent{}, descent{}, height{};
    TextLimits limits;
    enum class ColorKind { Monochrome, Layers, Bitmap, Paint, Unsupported };
    struct ColorGlyph {
        Index glyph{};
        ColorKind kind{};
        int strike{-1};
        GlyphMetrics strike_metrics;
        auto hash() const -> u64 { return u64(glyph); }
    };
    rstd::collections::HashTable<ColorGlyph> color_glyphs;
    bool color_capable{}, scalable{};
    auto initialize(slice<u8> bytes, Index index, Scalar pixel_size, TextLimits budget,
                    slice<FontVariation> variations, const TextAllocator &allocator,
                    bool allow_unmapped = false) -> Result<empty, TextError> {
        size = pixel_size;
        limits = budget;
        auto opened = open_face(library, face, bytes, index, allocator, allow_unmapped);
        if (opened.is_err())
            return opened;
        color_capable = ft::has_color(face.get());
        scalable = ft::is_scalable(face.get());
        auto varied = apply_variations(library.get(), face.get(), variations);
        if (varied.is_err())
            return varied;
        auto status = set_size(1);
        if (status.is_err())
            return status;
        return refresh_metrics();
    }
    auto design_metrics() const -> Option<FontMetrics> {
        if (!scalable || !face->units_per_EM)
            return None();
        const auto scale = 1. / face->units_per_EM;
        const FontMetrics metrics{face->ascender * scale, -face->descender * scale,
                                  face->height * scale};
        return metrics.valid() ? Some(FontMetrics(metrics)) : None<FontMetrics>();
    }
    auto character_widths() const -> FontWidths {
        if (!scalable || !face->units_per_EM)
            return {};
        const auto scale = size / face->units_per_EM;
        const auto *os2 =
            static_cast<const ft::TT_OS2 *>(ft::FT_Get_Sfnt_Table(face.get(), ft::FT_SFNT_OS2));
        const auto average = os2 && os2->xAvgCharWidth > 0 ? os2->xAvgCharWidth * scale : 0.;
        return {average, (Scalar(face->bbox.xMax) - face->bbox.xMin) * scale};
    }
    auto refresh_metrics() -> Result<empty, TextError> {
        const auto per_unit = scalable ? 1 / 64.0 : size / face->size->metrics.y_ppem / 64.0;
        ascent = face->size->metrics.ascender * per_unit;
        descent = -face->size->metrics.descender * per_unit;
        height = face->size->metrics.height * per_unit;
        if (height <= 0)
            return Err(TextError::Font);
        return Ok(empty{});
    }
    auto set_size(Scalar scale) -> Result<empty, TextError> {
        if (!scalable) {
            const auto strike = nearest_strike(scale);
            if (strike < 0 || ft::FT_Select_Size(face.get(), strike) || !face->size->metrics.y_ppem)
                return Err(TextError::Font);
            return Ok(empty{});
        }
        if (ft::FT_Set_Char_Size(face.get(), 0, static_cast<ft::FT_F26Dot6>(size * scale * 64 + .5),
                                 72, 72))
            return Err(TextError::Font);
        return Ok(empty{});
    }

    auto strike_ppem(int strike) const -> Scalar {
        return face->available_sizes[strike].y_ppem / 64.0;
    }
    auto nearest_strike(Scalar scale) const -> int {
        int best{-1};
        Scalar distance{};
        for (int i{}; i < face->num_fixed_sizes; ++i) {
            const auto ppem = strike_ppem(i);
            const auto delta = __builtin_fabs(ppem - size * scale);
            if (ppem > 0 && (best < 0 || delta < distance)) {
                best = i;
                distance = delta;
            }
        }
        return best;
    }

    auto has_color_glyphs() const -> bool { return color_capable; }
    auto lookup_color(Index glyph) -> ColorGlyph {
        if (!color_capable || glyph >= static_cast<Serial>(face->num_glyphs))
            return {glyph};
        if (auto hit = color_glyphs.find(u64(glyph),
                                         [&](const auto &entry) { return entry.glyph == glyph; }))
            return **hit;
        auto value = inspect_color(glyph);
        if (color_glyphs.len() < usize(limits.glyphs)) {
            auto slot = color_glyphs.entry(
                u64(glyph), [&](const auto &entry) { return entry.glyph == glyph; },
                [](const auto &entry) { return entry.hash(); });
            rstd::move(slot.as_Vacant().value).insert(ColorGlyph(value));
        }
        return value;
    }
    auto glyph_color(Index glyph) -> GlyphColor {
        switch (lookup_color(glyph).kind) {
        case ColorKind::Layers:
        case ColorKind::Bitmap:
        case ColorKind::Paint:
            return GlyphColor::Color;
        case ColorKind::Unsupported:
            return GlyphColor::Unsupported;
        case ColorKind::Monochrome:
            return GlyphColor::Monochrome;
        }
        return GlyphColor::Unsupported;
    }
    auto has_colr_paint(Index glyph) -> bool {
        return lookup_color(glyph).kind == ColorKind::Paint;
    }
    auto inspect_color(Index glyph) -> ColorGlyph {
        auto native = face.get();
        auto bitmap_at = [&](int strike) -> Option<ColorGlyph> {
            if (strike < 0 || strike_ppem(strike) <= 0 || ft::FT_Select_Size(native, strike) ||
                ft::FT_Load_Glyph(native, glyph,
                                  ft::FT_LOAD_COLOR | ft::FT_LOAD_BITMAP_METRICS_ONLY |
                                      ft::FT_LOAD_SBITS_ONLY | ft::FT_LOAD_NO_HINTING) ||
                native->glyph->format != ft::FT_GLYPH_FORMAT_BITMAP ||
                native->glyph->bitmap.pixel_mode != ft::FT_PIXEL_MODE_BGRA)
                return None();
            const auto &slot = *native->glyph;
            const auto &m = slot.metrics;
            if (ft::has_sbix_overlay(native))
                return Some(ColorGlyph{glyph, ColorKind::Unsupported});
            return Some(ColorGlyph{glyph,
                                   ColorKind::Bitmap,
                                   strike,
                                   {slot.advance.x / 64.0,
                                    {m.horiBearingX / 64.0, -m.horiBearingY / 64.0, m.width / 64.0,
                                     m.height / 64.0}}});
        };
        const auto strike = nearest_strike(1);
        if (auto bitmap = bitmap_at(strike))
            return *bitmap;
        for (int i{}; i < native->num_fixed_sizes; ++i)
            if (i != strike)
                if (auto bitmap = bitmap_at(i))
                    return *bitmap;

        ft::FT_OpaquePaint paint{};
        if (ft::FT_Get_Color_Glyph_Paint(native, glyph, ft::FT_COLOR_NO_ROOT_TRANSFORM, &paint))
            return {glyph, colr::available() ? ColorKind::Paint : ColorKind::Unsupported};
        ft::FT_LayerIterator iterator{};
        ft::FT_UInt layer{}, color{};
        if (ft::FT_Get_Color_Glyph_Layer(native, glyph, &layer, &color, &iterator))
            return {glyph, ColorKind::Layers};
        if (ft::has_svg(native) && set_size(1).is_ok() &&
            !ft::FT_Load_Glyph(native, glyph,
                               ft::FT_LOAD_COLOR | ft::FT_LOAD_NO_BITMAP |
                                   ft::FT_LOAD_NO_HINTING) &&
            native->glyph->format == ft::FT_GLYPH_FORMAT_SVG)
            return {glyph, ColorKind::Unsupported};
        return {glyph};
    }

    auto glyph(Index codepoint) -> Index { return ft::FT_Get_Char_Index(face.get(), codepoint); }
    auto font_table(Index tag) -> Result<Vec<unsigned char>, TextError> {
        unsigned long size{};
        if (ft::FT_Load_Sfnt_Table(face.get(), tag, 0, nullptr, &size) || !size)
            return Ok(Vec<unsigned char>{});
        if (size > limits.font_bytes || size > ~Index{})
            return Err(TextError::Limit);
        Vec<unsigned char> bytes;
        bytes.resize(usize(size), 0);
        if (ft::FT_Load_Sfnt_Table(face.get(), tag, 0, bytes.as_mut_slice().as_raw_ptr(), &size) ||
            size != bytes.len().to_primitive())
            return Err(TextError::Font);
        return Ok(rstd::move(bytes));
    }
    auto current_variations() -> Result<Vec<FontVariation>, TextError> {
        Vec<FontVariation> result;
        if (!ft::has_variations(face.get()))
            return Ok(rstd::move(result));
        VariationDescription variation(library.get());
        auto loaded = variation.resolve(face.get());
        if (loaded.is_err())
            return Err(loaded.unwrap_err());
        auto values = rstd::move(loaded).unwrap();
        result.reserve(values.len());
        for (unsigned i{}; i < variation.data->num_axis; ++i)
            result.push({Index(variation.data->axis[i].tag), values[usize(i)] / 65536.0});
        return Ok(rstd::move(result));
    }
    auto measure_outline(Index glyph) -> Result<GlyphMetrics, TextError> {
        auto status = set_size(1);
        if (status.is_err())
            return Err(status.unwrap_err());
        if (ft::FT_Load_Glyph(face.get(), glyph, ft::FT_LOAD_NO_HINTING | ft::FT_LOAD_NO_BITMAP))
            return Err(TextError::Font);
        auto &m = face->glyph->metrics;
        return Ok(GlyphMetrics{
            face->glyph->advance.x / 64.0,
            {m.horiBearingX / 64.0, -m.horiBearingY / 64.0, m.width / 64.0, m.height / 64.0}});
    }
    auto measure(Index glyph, ColorGlyph color) -> Result<GlyphMetrics, TextError> {
        if (color.kind == ColorKind::Bitmap) {
            const auto ratio = size / strike_ppem(color.strike);
            const auto &m = color.strike_metrics;
            return Ok(GlyphMetrics{
                m.advance * ratio,
                {m.ink.x * ratio, m.ink.y * ratio, m.ink.width * ratio, m.ink.height * ratio}});
        }
        return measure_outline(glyph);
    }
    auto measure(Index glyph) -> Result<GlyphMetrics, TextError> {
        if (glyph >= static_cast<Serial>(face->num_glyphs))
            return Err(TextError::InvalidIndex);
        return measure(glyph, lookup_color(glyph));
    }
    auto layer_bounds(Index glyph, long flags) -> Result<Rect, TextError> {
        ft::FT_LayerIterator iterator{};
        ft::FT_UInt layer{}, color{};
        Rect ink{};
        while (ft::FT_Get_Color_Glyph_Layer(face.get(), glyph, &layer, &color, &iterator)) {
            if (ft::FT_Load_Glyph(face.get(), layer, flags))
                return Err(TextError::Raster);
            const auto &m = face->glyph->metrics;
            if (m.width < 0 || m.height < 0)
                return Err(TextError::Raster);
            if (!m.width || !m.height)
                continue;
            const Rect next{m.horiBearingX / 64.0, -m.horiBearingY / 64.0, m.width / 64.0,
                            m.height / 64.0};
            if (!ink.width || !ink.height)
                ink = next;
            else {
                const auto x = rstd::cmp::min(ink.x, next.x);
                const auto y = rstd::cmp::min(ink.y, next.y);
                ink = {x, y, rstd::cmp::max(ink.x + ink.width, next.x + next.width) - x,
                       rstd::cmp::max(ink.y + ink.height, next.y + next.height) - y};
            }
        }
        return Ok(ink);
    }
    auto layout_metrics(Index glyph, hb::hb_font_t *design = nullptr)
        -> Result<GlyphMetrics, TextError> {
        if (glyph >= static_cast<Serial>(face->num_glyphs))
            return Err(TextError::InvalidIndex);
        const auto color = lookup_color(glyph);
        auto value = measure(glyph, color);
        if (value.is_err() || color.kind == ColorKind::Bitmap)
            return value;
        if (color.kind == ColorKind::Paint && design) {
            if (const auto ink = colr::bounds(design, glyph))
                value->ink = *ink;
        } else if (color.kind == ColorKind::Layers) {
            auto ink = layer_bounds(glyph, ft::FT_LOAD_NO_BITMAP | ft::FT_LOAD_NO_HINTING);
            if (ink.is_err())
                return Err(ink.unwrap_err());
            value->ink = ink.unwrap();
        } else if (face->glyph->format != ft::FT_GLYPH_FORMAT_OUTLINE ||
                   (color.kind == ColorKind::Unsupported && !face->glyph->outline.n_points)) {
            return Err(TextError::Unsupported);
        }
        return value;
    }
    auto outline(Index glyph, const TextAllocator &allocator) -> Result<GlyphOutline, TextError> {
        auto native = face.get();
        if (glyph >= static_cast<Serial>(native->num_glyphs))
            return Err(TextError::InvalidIndex);
        auto status = set_size(1);
        if (status.is_err())
            return Err(status.unwrap_err());
        if (ft::FT_Load_Glyph(native, glyph, ft::FT_LOAD_NO_BITMAP | ft::FT_LOAD_NO_HINTING))
            return Err(TextError::Font);
        if (native->glyph->format != ft::FT_GLYPH_FORMAT_OUTLINE ||
            (!native->glyph->outline.n_points && glyph_color(glyph) != GlyphColor::Monochrome))
            return Err(TextError::Unsupported);
        GlyphOutlineBuilder builder(allocator);
        const ft::FT_Outline_Funcs callbacks{
            [](const ft::FT_Vector *to, void *data) -> int {
                static_cast<GlyphOutlineBuilder *>(data)->move(outline_point(to));
                return 0;
            },
            [](const ft::FT_Vector *to, void *data) -> int {
                static_cast<GlyphOutlineBuilder *>(data)->line(outline_point(to));
                return 0;
            },
            [](const ft::FT_Vector *control, const ft::FT_Vector *to, void *data) -> int {
                static_cast<GlyphOutlineBuilder *>(data)->quadratic(outline_point(control),
                                                                    outline_point(to));
                return 0;
            },
            [](const ft::FT_Vector *first, const ft::FT_Vector *second, const ft::FT_Vector *to,
               void *data) -> int {
                static_cast<GlyphOutlineBuilder *>(data)->cubic(
                    outline_point(first), outline_point(second), outline_point(to));
                return 0;
            },
            0,
            0};
        if (ft::FT_Outline_Decompose(&native->glyph->outline, &callbacks, &builder))
            return Err(TextError::Font);
        return builder.finish();
    }
    static auto raster_flags(GlyphRasterOptions options) -> long {
        const auto hinting = options.hinting == GlyphHinting::None    ? ft::FT_LOAD_NO_HINTING
                             : options.hinting == GlyphHinting::Light ? ft::FT_LOAD_TARGET_LIGHT
                                                                      : ft::FT_LOAD_TARGET_NORMAL;
        return hinting | (options.autohint ? ft::FT_LOAD_FORCE_AUTOHINT : 0);
    }
    auto rasterize_color(Index glyph, Scalar scale, GlyphRasterOptions options,
                         const TextAllocator &allocator, hb::hb_font_t *design = nullptr,
                         GlyphForeground foreground = {})
        -> Result<Option<ColorGlyphBitmap>, TextError> {
        auto native = face.get();
        if (glyph >= static_cast<Serial>(native->num_glyphs))
            return Err(TextError::InvalidIndex);
        const auto color = lookup_color(glyph);
        if (color.kind == ColorKind::Paint)
            return colr::rasterize(design, glyph, scale, options, foreground, limits, allocator);
        if (color.kind == ColorKind::Layers) {
            auto status = set_size(scale);
            if (status.is_err())
                return Err(status.unwrap_err());
            const auto flags = ft::FT_LOAD_NO_BITMAP | raster_flags(options);
            auto bounds = layer_bounds(glyph, flags);
            if (bounds.is_err())
                return Err(bounds.unwrap_err());
            if (!bounds->width || !bounds->height)
                return Ok(Some(ColorGlyphBitmap{0, 0, {}, scale, {}}));
            const auto width = __builtin_ceil(bounds->width),
                       height = __builtin_ceil(bounds->height);
            if (width > limits.bitmap_extent || height > limits.bitmap_extent ||
                width * height * 4 > limits.bitmap_bytes)
                return Err(TextError::Limit);
            ft::FT_Vector offset{static_cast<long>(options.x_phase) * 16, 0};
            if (options.x_phase)
                ft::FT_Set_Transform(native, nullptr, &offset);
            const auto loaded = ft::FT_Load_Glyph(native, glyph, flags | ft::FT_LOAD_COLOR);
            const auto rendered =
                loaded ? loaded
                       : ft::FT_Render_Glyph(native->glyph, options.hinting == GlyphHinting::Light
                                                                ? ft::FT_RENDER_MODE_LIGHT
                                                                : ft::FT_RENDER_MODE_NORMAL);
            if (options.x_phase)
                ft::FT_Set_Transform(native, nullptr, nullptr);
            if (rendered)
                return Err(TextError::Raster);
        } else if (color.kind == ColorKind::Bitmap) {
            if (ft::FT_Select_Size(native, color.strike))
                return Err(TextError::Font);
            const auto &ink = color.strike_metrics.ink;
            if (ink.width > limits.bitmap_extent || ink.height > limits.bitmap_extent ||
                ink.width * ink.height * 4 > limits.bitmap_bytes)
                return Err(TextError::Limit);
            if (ft::FT_Load_Glyph(native, glyph,
                                  ft::FT_LOAD_COLOR | ft::FT_LOAD_SBITS_ONLY |
                                      ft::FT_LOAD_NO_HINTING))
                return Ok(None());
        } else {
            return Ok(None());
        }
        const auto &slot = *native->glyph;
        if (slot.format != ft::FT_GLYPH_FORMAT_BITMAP ||
            slot.bitmap.pixel_mode != ft::FT_PIXEL_MODE_BGRA)
            return Ok(None());
        auto rgba = bitmap_color(slot.bitmap.width, slot.bitmap.rows, slot.bitmap.buffer,
                                 slot.bitmap.pitch, limits, allocator);
        if (rgba.is_err())
            return Err(rgba.unwrap_err());
        ColorGlyphBitmap bitmap{slot.bitmap.width,
                                slot.bitmap.rows,
                                {Scalar(slot.bitmap_left), -Scalar(slot.bitmap_top)},
                                scale,
                                rstd::move(rgba).unwrap()};
        if (color.kind == ColorKind::Bitmap) {
            auto resized =
                resize_strike(rstd::move(bitmap), size * scale / strike_ppem(color.strike),
                              options.x_phase / 4.0, limits);
            if (resized.is_err())
                return Err(resized.unwrap_err());
            return Ok(Some(rstd::move(resized).unwrap()));
        }
        return Ok(Some(rstd::move(bitmap)));
    }
    auto color_coverage(Result<Option<ColorGlyphBitmap>, TextError> result,
                        const TextAllocator &allocator) -> Result<Option<GlyphBitmap>, TextError> {
        if (result.is_err())
            return Err(result.unwrap_err());
        auto bitmap = rstd::move(result).unwrap();
        if (!bitmap)
            return Ok(None());
        GlyphBitmap coverage{bitmap->width, bitmap->height, bitmap->origin, bitmap->scale,
                             TextBuffer<unsigned char>(allocator.clone())};
        coverage.coverage.reserve(bitmap->rgba.len() / usize(4));
        for (usize i{3}; i < bitmap->rgba.len(); i += usize(4))
            coverage.coverage.push(static_cast<unsigned char>(bitmap->rgba[i]));
        return Ok(Some(rstd::move(coverage)));
    }
    auto rasterize(Index glyph, Scalar scale, GlyphRasterOptions options,
                   const TextAllocator &allocator, hb::hb_font_t *design = nullptr)
        -> Result<GlyphBitmap, TextError> {
        auto face = this->face.get();
        if (glyph >= static_cast<Serial>(face->num_glyphs))
            return Err(TextError::InvalidIndex);
        if (!scalable || design) {
            auto coverage = color_coverage(
                rasterize_color(glyph, scale, options, allocator, design), allocator);
            if (coverage.is_err())
                return Err(coverage.unwrap_err());
            if (auto bitmap = rstd::move(coverage).unwrap())
                return Ok(rstd::move(*bitmap));
            if (!scalable)
                return Err(TextError::Unsupported);
        }
        auto size = set_size(scale);
        if (size.is_err())
            return Err(size.unwrap_err());
        const auto light = options.hinting == GlyphHinting::Light;
        const auto flags = ft::FT_LOAD_NO_BITMAP | raster_flags(options);
        ft::FT_Vector offset{static_cast<long>(options.x_phase) * 16, 0};
        if (options.x_phase)
            ft::FT_Set_Transform(face, nullptr, &offset);
        const auto loaded = ft::FT_Load_Glyph(face, glyph, flags);
        if (options.x_phase)
            ft::FT_Set_Transform(face, nullptr, nullptr);
        if (loaded)
            return Err(TextError::Raster);
        if (face->glyph->format != ft::FT_GLYPH_FORMAT_OUTLINE)
            return Err(TextError::Unsupported);
        if (color_capable && !face->glyph->outline.n_points) {
            const auto kind = glyph_color(glyph);
            if (kind == GlyphColor::Color) {
                auto coverage =
                    color_coverage(rasterize_color(glyph, scale, options, allocator), allocator);
                if (coverage.is_err())
                    return Err(coverage.unwrap_err());
                if (auto bitmap = rstd::move(coverage).unwrap())
                    return Ok(rstd::move(*bitmap));
                return Err(TextError::Unsupported);
            }
            if (kind == GlyphColor::Unsupported)
                return Err(TextError::Unsupported);
            // A first metadata lookup may have replaced the loaded outline.
            return Ok(GlyphBitmap{0, 0, {}, scale, {}});
        }
        const auto &metrics = face->glyph->metrics;
        auto width = static_cast<Serial>((metrics.width + 63) / 64 + 2);
        auto height = static_cast<Serial>((metrics.height + 63) / 64 + 2);
        if (metrics.width < 0 || metrics.height < 0 || width > limits.bitmap_extent + Serial(2) ||
            height > limits.bitmap_extent + Serial(2) ||
            (width > 2 && height > 2 && (width - 2) * (height - 2) > limits.bitmap_bytes))
            return Err(TextError::Limit);
        if (ft::FT_Render_Glyph(face->glyph,
                                light ? ft::FT_RENDER_MODE_LIGHT : ft::FT_RENDER_MODE_NORMAL))
            return Err(TextError::Raster);
        auto coverage = bitmap_coverage(face->glyph->bitmap, limits, allocator);
        if (coverage.is_err())
            return Err(coverage.unwrap_err());
        return Ok(GlyphBitmap{face->glyph->bitmap.width,
                              face->glyph->bitmap.rows,
                              {Scalar(face->glyph->bitmap_left), -Scalar(face->glyph->bitmap_top)},
                              scale,
                              rstd::move(coverage).unwrap()});
    }
};
} // namespace vectext::freetype
