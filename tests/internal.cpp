module;
#include <rstd/test/gtest.hpp>
module vectext;
import :font.raster;
import :layout.build;
import :font.synthesis;
import :font.collection.common;
#if !__is_target_environment(android) && !__is_target_os(macos) && !__is_target_os(windows)
import :font.collection.fontconfig;
#endif
#if !__is_target_os(macos) && !__is_target_os(windows)
import vectext.ffi.freetype;
import :platform.freetype;
#endif
import rstd.test;
using namespace vectext;
using namespace rstd::prelude;

TEST(VectextInternal, PrivateWeightMatchingOrder) {
    EXPECT_LT(weight_rank(300, 100), weight_rank(300, 350));
    EXPECT_LT(weight_rank(400, 500), weight_rank(400, 399));
    EXPECT_LT(weight_rank(450, 500), weight_rank(450, 400));
    EXPECT_LT(weight_rank(500, 400), weight_rank(500, 600));
    EXPECT_LT(weight_rank(501, 600), weight_rank(501, 500));
    EXPECT_LT(weight_rank(700, 900), weight_rank(700, 600));
}

#if !__is_target_environment(android) && !__is_target_os(macos) && !__is_target_os(windows)
TEST(VectextInternal, FontconfigSortsOnlyOnFallback) {
    using namespace rstd::literals;
    auto directory = rstd::path::PathBuf::from(__FILE__ ""_str);
    auto data = rstd::path::PathBuf::from(directory.as_path().parent().unwrap());
    data.push(rstd::path::PathBuf::from("data"_str).as_path());
    Collection collection(false, String(), {}, {});
    collection.config = collection.make_config().unwrap();
    const ref<str> names[]{"DejaVuSans.ttf"_str, "NotoSansCJK-subset.ttf"_str};
    for (auto name : names) {
        auto path = rstd::path::PathBuf::from(data.as_path());
        path.push(rstd::path::PathBuf::from(name).as_path());
        auto bytes = rstd::fs::read(path.as_path()).unwrap();
        auto owned = TextBuffer<u8>::with_capacity_in(bytes.len(), collection.allocator.clone());
        owned.extend_from_slice(bytes.as_slice());
        ASSERT_TRUE(add_source(collection, rstd::move(owned), 0, String(), true).is_ok());
    }

    TextRequest request{.text = "Latin"_str, .family = "DejaVu Sans"_str};
    ASSERT_TRUE(build_layout(collection, request).is_ok());
    ASSERT_EQ(collection.fontconfig_matches.len(), usize(1));
    const auto match = collection.fontconfig_matches[usize()].clone();
    ASSERT_TRUE(bool(match->primary));
    EXPECT_FALSE(bool(match->fallback));
    const auto primary = match->primary.get();

    request.text = "A中"_str;
    EXPECT_EQ(build_layout(collection, request).unwrap().data.missing_glyphs, 0u);
    ASSERT_TRUE(bool(match->fallback));
    const auto fallback = match->fallback.get();
    request.text = "中B"_str;
    EXPECT_EQ(build_layout(collection, request).unwrap().data.missing_glyphs, 0u);
    ASSERT_EQ(collection.fontconfig_matches.len(), usize(1));
    const auto &reused = collection.fontconfig_matches[usize()];
    EXPECT_EQ(reused->primary.get(), primary);
    EXPECT_EQ(reused->fallback.get(), fallback);

    collection.clear_cache();
    EXPECT_TRUE(collection.fontconfig_matches.is_empty());
    request.text = "Latin"_str;
    request.source = Some(FontSource{collection.id, collection.sources[usize()]->id});
    ASSERT_TRUE(build_layout(collection, request).is_ok());
    ASSERT_EQ(collection.fontconfig_matches.len(), usize(1));
    EXPECT_FALSE(bool(collection.fontconfig_matches[usize()]->primary));
    EXPECT_FALSE(bool(collection.fontconfig_matches[usize()]->fallback));
    request.text = "A中"_str;
    EXPECT_EQ(build_layout(collection, request).unwrap().data.missing_glyphs, 0u);
    ASSERT_EQ(collection.fontconfig_matches.len(), usize(1));
    const auto &explicit_match = collection.fontconfig_matches[usize()];
    EXPECT_FALSE(bool(explicit_match->primary));
    EXPECT_TRUE(bool(explicit_match->fallback));
}

TEST(VectextFreeType, NativeAllocationsFollowSourceAllocator) {
    using namespace rstd::literals;
    auto tracker =
        rstd::alloc::SharedTrackingAllocator<rstd::alloc::VirtualMemoryAllocator>::make();
    auto allocator = TextAllocator::make(tracker.clone());
    auto source_path = rstd::path::PathBuf::from(__FILE__ ""_str);
    auto path = rstd::path::PathBuf::from(source_path.as_path().parent().unwrap());
    path.push(rstd::path::PathBuf::from("data/DejaVuFaces.ttc"_str).as_path());

    {
        auto file = platform::FontFile::open(path.as_path().to_str().unwrap(), 1,
                                             TextLimits{}.font_bytes, allocator)
                        .unwrap();
        auto before_parse = tracker.snapshot();
        auto source = platform::parse_file_source(file.clone(), 0).unwrap();
        EXPECT_TRUE(tracker.snapshot().allocations > before_parse.allocations);
        EXPECT_EQ(tracker.snapshot().live_bytes, before_parse.live_bytes);

        {
            platform::Face face;
            ASSERT_TRUE(platform::initialize(face, source, 16, {}, {}).is_ok());
            EXPECT_TRUE(tracker.snapshot().live_bytes > before_parse.live_bytes);
            EXPECT_TRUE(face.measure(face.glyph('A')).is_ok());
        }
        EXPECT_EQ(tracker.snapshot().live_bytes, before_parse.live_bytes);
    }
    EXPECT_EQ(tracker.snapshot().live_bytes, u64());
}

TEST(VectextInternal, FontconfigSharesMappedCollectionFaces) {
    using namespace rstd::literals;
    auto source_path = rstd::path::PathBuf::from(__FILE__ ""_str);
    auto path = rstd::path::PathBuf::from(source_path.as_path().parent().unwrap());
    path.push(rstd::path::PathBuf::from("data/DejaVuFaces.ttc"_str).as_path());
    auto name = path.as_path().to_str().unwrap();
    auto file = rstd::fs::File::open(path.as_path()).unwrap();
    const auto length = file.metadata().unwrap().len().to_primitive();
    TextLimits limits;
    limits.font_bytes = length;
    Collection collection(false, String(), limits, {});

    {
        auto regular = collection.font(load_file_source(collection, name, 0).unwrap(), 16).unwrap();
        auto bold = collection.font(load_file_source(collection, name, 1).unwrap(), 16).unwrap();
        EXPECT_NE(regular->id, bold->id);
        EXPECT_TRUE(bold->source->data.name.as_str()->contains("Bold"_str));
        ASSERT_TRUE(regular->source->data.file.is_some());
        ASSERT_TRUE(bold->source->data.file.is_some());
        const auto &backing = *regular->source->data.file;
        EXPECT_TRUE(backing->mapping != nullptr);
        EXPECT_TRUE(backing->owned.is_empty());
        EXPECT_TRUE(rstd::sync::Arc<platform::FontFile>::ptr_eq(backing, *bold->source->data.file));
        EXPECT_EQ(collection.source_bytes(), length);

        collection.clear_cache();
        EXPECT_EQ(collection.source_bytes(), length);
        EXPECT_TRUE(regular->rasterize(regular->glyph('A'), 1).is_ok());
        EXPECT_TRUE(bold->rasterize(bold->glyph('A'), 1).is_ok());
    }
    EXPECT_EQ(collection.source_bytes(), 0u);
}
#endif
TEST(VectextInternal, SyntheticBoldCoverageAndLimits) {
    GlyphBitmap input{2, 1, {}, 1, {}};
    input.coverage.push(100);
    input.coverage.push(200);
    auto output = embolden_bitmap(rstd::move(input), .5, {}).unwrap();
    EXPECT_EQ(output.width, 3u);
    EXPECT_EQ(output.height, 2u);
    unsigned char expected[]{100, 200, 100, 50, 100, 50};
    for (usize i{}; i < usize(6); ++i)
        EXPECT_EQ(output.coverage[i], expected[i.to_primitive()]);
    GlyphBitmap limited{2, 1, {}, 1, {}};
    limited.coverage.push(100);
    limited.coverage.push(200);
    TextLimits limits;
    limits.bitmap_bytes = 5;
    EXPECT_EQ(embolden_bitmap(rstd::move(limited), .5, limits).unwrap_err(), TextError::Limit);
}
TEST(VectextInternal, SyntheticBoldMatchesCoverageEnvelope) {
    Scalar amounts[]{.25, 1, 1.75, 4};
    for (auto amount : amounts) {
        GlyphBitmap input{3, 4, {}, 1, {}};
        for (unsigned i{}; i < 12; ++i)
            input.coverage.push(static_cast<unsigned char>((i * 71 + 31) % 256));
        auto original = Vec<unsigned char>::from(input.coverage.as_slice());
        auto output = embolden_bitmap(rstd::move(input), amount, {}).unwrap();
        for (Index y{}; y < output.height; ++y)
            for (Index x{}; x < output.width; ++x) {
                unsigned expected{};
                for (Index py{}; py < 4; ++py)
                    for (Index px{}; px < 3; ++px) {
                        if (x < px || y < py || x - px > __builtin_ceil(amount) ||
                            y - py > __builtin_ceil(amount))
                            continue;
                        auto coverage = unsigned(original[usize(py * 3 + px)]);
                        if (x - px > __builtin_floor(amount))
                            coverage = static_cast<unsigned>(
                                coverage * (amount - __builtin_floor(amount)) + .5);
                        if (y - py > __builtin_floor(amount))
                            coverage = static_cast<unsigned>(
                                coverage * (amount - __builtin_floor(amount)) + .5);
                        if (coverage > expected)
                            expected = coverage;
                    }
                EXPECT_EQ(output.coverage[usize(y * output.width + x)], expected);
            }
    }
}
#if !__is_target_os(macos) && !__is_target_os(windows)
namespace ft = vectext::ffi::freetype;
using vectext::freetype::bitmap_coverage;
TEST(VectextInternal, BitmapConversion) {
    unsigned char data[]{0, 1, 2, 3};
    ft::FT_Bitmap bitmap{};
    bitmap.width = 2;
    bitmap.rows = 2;
    bitmap.pitch = -2;
    bitmap.buffer = data;
    bitmap.pixel_mode = ft::FT_PIXEL_MODE_GRAY;
    bitmap.num_grays = 4;
    auto pixels = bitmap_coverage(bitmap, {}).unwrap();
    EXPECT_EQ(pixels[usize()], 170);
    EXPECT_EQ(pixels[usize(1)], 255);
    EXPECT_EQ(pixels[usize(2)], 0);
    bitmap.pitch = 2;
    EXPECT_EQ(bitmap_coverage(bitmap, {}).unwrap()[usize(1)], 85);
    unsigned char mono[]{0x80, 0x40};
    bitmap.buffer = mono;
    bitmap.pixel_mode = ft::FT_PIXEL_MODE_MONO;
    bitmap.pitch = 1;
    auto bits = bitmap_coverage(bitmap, {}).unwrap();
    EXPECT_EQ(bits[usize()], 255);
    EXPECT_EQ(bits[usize(1)], 0);
    EXPECT_EQ(bits[usize(3)], 255);
    bitmap.pixel_mode = ft::FT_PIXEL_MODE_BGRA;
    EXPECT_EQ(bitmap_coverage(bitmap, {}).unwrap_err(), TextError::Unsupported);
    bitmap.pixel_mode = ft::FT_PIXEL_MODE_GRAY;
    EXPECT_EQ(bitmap_coverage(bitmap, {}).unwrap_err(), TextError::Raster);
    TextLimits limits;
    limits.bitmap_bytes = 3;
    EXPECT_EQ(bitmap_coverage(bitmap, limits).unwrap_err(), TextError::Limit);
}
#endif
TEST(VectextInternal, RejectInvalidUtf8) {
    const unsigned char invalid[][4]{
        {0xc0, 0xaf, 0, 0}, {0xed, 0xa0, 0x80, 0}, {0xf4, 0x90, 0x80, 0x80}, {0xe4, 0xb8, 0, 0}};
    const unsigned lengths[]{2, 3, 4, 2};
    for (unsigned i = 0; i < 4; ++i) {
        auto bytes = slice<u8>::from_raw_parts(reinterpret_cast<const rstd::byte *>(invalid[i]),
                                               usize(lengths[i]));
        EXPECT_EQ(validate_text(bytes).unwrap_err(), TextError::InvalidUtf8);
    }
}

#if __is_target_os(windows)
TEST(VectextDirectWriteInternal, FallbackScaleAndCache) {
    using namespace rstd::literals;
    Collection collection(true, String(), {}, {});
    collection.config = collection.make_config().unwrap();
    TextRequest request{.family = "Segoe UI"_str, .size = 32};
    auto choices = candidates(collection, request).unwrap();
    auto normal = candidate_font(collection, choices[usize()], request.size).unwrap();
    Candidate scaled{directwrite::dw::retain(choices[usize()].pattern.get()), {}, {}, 1.5};
    auto large = candidate_font(collection, scaled, request.size).unwrap();
    EXPECT_TRUE(normal->id != large->id);
    EXPECT_EQ(large->size, 48.0);
    EXPECT_TRUE(__builtin_fabs(large->ascent / normal->ascent - 1.5) < .0001);
    auto glyph = normal->glyph('F');
    auto a = normal->measure(glyph).unwrap(), b = large->measure(glyph).unwrap();
    EXPECT_TRUE(__builtin_fabs(b.advance / a.advance - 1.5) < .0001);
    EXPECT_TRUE(__builtin_fabs(b.ink.height / a.ink.height - 1.5) < .0001);
    auto small_bitmap = normal->rasterize(glyph, 1).unwrap();
    auto large_bitmap = large->rasterize(glyph, 1).unwrap();
    EXPECT_TRUE(large_bitmap.height > small_bitmap.height);
    EXPECT_TRUE(large_bitmap.width > small_bitmap.width);
    Candidate again{directwrite::dw::retain(choices[usize()].pattern.get()), {}, {}, 1.5};
    EXPECT_EQ(candidate_font(collection, again, request.size).unwrap()->id, large->id);
}
#endif
