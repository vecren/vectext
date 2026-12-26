module vectext:platform.fontconfig;
import :font;
import :platform.common;
import :platform.freetype;
import :types;
import vectext.ffi.fontconfig;
import vectext.ffi.freetype;
import rstd.sys.libc;
using namespace rstd::prelude;
using rstd::sync::Arc;
namespace vectext::fontconfig {
namespace fc = ffi::fontconfig;
namespace ft = ffi::freetype;
namespace libc = rstd::sys::libc;
using Config = fc::Config;
using Pattern = fc::Pattern;
using FontSet = fc::FontSet;
using Face = freetype::Face;
struct FontFile {
    String path;
    Serial revision;
    TextBuffer<u8> owned;
    void *mapping{};
    usize length;

    FontFile(ref<str> path, Serial revision, const TextAllocator &allocator, usize length)
        : path(String::make(path)), revision(revision), owned(allocator.clone()), length(length) {}
    FontFile(const FontFile &) = delete;
    auto operator=(const FontFile &) -> FontFile & = delete;
    ~FontFile() {
        if (mapping)
            libc::munmap(mapping, length.to_primitive());
    }

    auto bytes() const -> slice<u8> {
        if (mapping)
            return slice<u8>::from_raw_parts(static_cast<const rstd::byte *>(mapping), length);
        return owned.as_slice();
    }

    static auto open(ref<str> path, Serial revision, Serial available,
                     const TextAllocator &allocator) -> Result<Arc<FontFile>, TextError> {
        auto pathname = rstd::path::PathBuf::from(path);
        auto opened = rstd::fs::File::open(pathname.as_path());
        if (opened.is_err())
            return Err(TextError::Font);
        auto file = rstd::move(opened).unwrap();
        auto metadata = file.metadata();
        if (metadata.is_err() || !metadata->is_file() || metadata->len() == u64())
            return Err(TextError::Font);
        const auto length = metadata->len().to_primitive();
        if (length > available)
            return Err(TextError::Limit);

        auto source =
            Arc<FontFile>::make_in(allocator.clone(), path, revision, allocator, usize(length));
        {
            auto backing = source.get_mut().unwrap();
            auto *mapped = libc::mmap(nullptr, length, libc::PROT_READ, libc::MAP_PRIVATE,
                                      file.as_raw_fd(), 0);
            // Font files must stay intact while the mapping is in use.
            if (mapped != libc::MAP_FAILED)
                backing->mapping = mapped;
            else {
                backing->owned.resize(usize(length), u8());
                if (file.read_exact_at(backing->owned.as_mut_slice().as_mut_ref(), u64()).is_err())
                    return Err(TextError::Font);
            }
        }
        return Ok(rstd::move(source));
    }
};
struct SourceData {
    TextBuffer<u8> owned;
    Option<Arc<FontFile>> file;
    Index index{};
    String name, family;
    Pattern pattern;
    bool variable{}, allow_unmapped{};

    auto bytes() const -> slice<u8> { return file ? (*file)->bytes() : owned.as_slice(); }
    auto allocator() const -> const TextAllocator & {
        return file ? (*file)->owned.allocator() : owned.allocator();
    }
};
auto make_config(bool system, ref<str> path_text) -> Result<Config, TextError> {
    fc::Config result;
    if (path_text->is_empty())
        result.reset(system ? fc::FcInitLoadConfigAndFonts() : fc::FcConfigCreate());
    else {
        result.reset(fc::FcConfigCreate());
        auto path = terminated(path_text);
        if (!result ||
            !fc::FcConfigParseAndLoad(
                result.get(), reinterpret_cast<const fc::FcChar8 *>(path.as_slice().as_raw_ptr()),
                fc::FcTrue) ||
            !fc::FcConfigBuildFonts(result.get()))
            return Err(TextError::Font);
    }
    if (!result)
        return Err(TextError::Font);
    return Ok(rstd::move(result));
}

auto parse_source(SourceData source, ref<str> path) -> Result<SourceData, TextError> {
    freetype::Library library;
    ft::Face face;
    auto opened = freetype::open_face(library, face, source.bytes(), source.index,
                                      source.allocator(), source.allow_unmapped);
    if (opened.is_err())
        return Err(opened.unwrap_err());
    if (face->family_name)
        source.family = String::make(string_view(face->family_name));
    auto name = face->family_name ? source.family.clone() : String::make(string_view("Unknown"));
    if (face->style_name) {
        name.push_ascii(' ');
        name.push_str(string_view(face->style_name));
    }
    auto filename = terminated(path);
    Pattern pattern(fc::FcFreeTypeQueryFace(
        face.get(), reinterpret_cast<const fc::FcChar8 *>(filename.as_slice().as_raw_ptr()),
        source.index, nullptr));
    if (!pattern)
        return Err(TextError::Font);
    source.variable = ft::has_variations(face.get());
    source.name = rstd::move(name);
    source.pattern = rstd::move(pattern);
    return Ok(rstd::move(source));
}
auto parse_source(Config &, TextBuffer<u8> bytes, Index index, ref<str> path,
                  bool allow_unmapped = false) -> Result<SourceData, TextError> {
    return parse_source(
        SourceData{.owned = rstd::move(bytes), .index = index, .allow_unmapped = allow_unmapped},
        path);
}
auto parse_file_source(Arc<FontFile> file, Index index) -> Result<SourceData, TextError> {
    auto path = file->path.as_str();
    return parse_source(SourceData{.file = Some(rstd::move(file)), .index = index}, path);
}
auto source_bytes(const SourceData &source) -> Serial { return source.owned.len().to_primitive(); }
auto source_weight(const SourceData &source) -> unsigned {
    double weight{};
    if (fc::FcPatternGetDouble(source.pattern.get(), fc::FC_WEIGHT, 0, &weight) !=
        fc::FcResultMatch)
        return 400;
    const auto value = fc::FcWeightToOpenTypeDouble(weight);
    return value >= 1 && value <= 1000 ? static_cast<unsigned>(__builtin_round(value)) : 400;
}
auto source_axes(const SourceData &source) -> Result<Vec<FontAxis>, TextError> {
    if (!source.variable)
        return Ok(Vec<FontAxis>{});
    return freetype::axes(source.bytes(), source.index, source.allocator());
}
auto initialize(Face &face, const SourceData &source, Scalar size, TextLimits limits,
                slice<FontVariation> variations) -> Result<empty, TextError> {
    return face.initialize(source.bytes(), source.index, size, limits, variations,
                           source.allocator(), source.allow_unmapped);
}
} // namespace vectext::fontconfig
