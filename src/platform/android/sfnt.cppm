module vectext:platform.android.sfnt;
import :layout;
import :types;

using namespace rstd::prelude;
using namespace rstd::literals;

namespace vectext::android {
namespace sfnt {
struct Bytes {
    slice<u8> value;
    auto size() const -> Serial { return value.len().to_primitive(); }
    auto contains(Serial offset, Serial count) const -> bool {
        return offset <= size() && count <= size() - offset;
    }
    auto sub(Serial offset, Serial count) const -> Bytes {
        return {slice<u8>::from_raw_parts(value.as_raw_ptr() + offset, usize(count))};
    }
    auto word(Serial offset) const -> Index {
        return (Index(value[usize(offset)].to_primitive()) << 8) |
               value[usize(offset + 1)].to_primitive();
    }
    auto dword(Serial offset) const -> Index { return (word(offset) << 16) | word(offset + 2); }
};

auto fixed(Index value) -> Scalar {
    return Scalar(value < 0x80000000 ? rstd::int64_t(value)
                                     : rstd::int64_t(value) - 0x100000000LL) /
           65536;
}

auto name_string(Bytes value) -> String {
    String name;
    if (value.size() & 1)
        return name;
    for (Serial i{}; i < value.size(); i += 2) {
        auto cp = value.word(i);
        if (cp >= 0xd800 && cp <= 0xdbff) {
            if (!value.contains(i + 2, 2))
                return {};
            auto low = value.word(i + 2);
            if (low < 0xdc00 || low > 0xdfff)
                return {};
            cp = 0x10000 + ((cp - 0xd800) << 10) + low - 0xdc00;
            i += 2;
        }
        if (!cp || (cp >= 0xdc00 && cp <= 0xdfff))
            return {};
        name.push(rstd::Char::from_u32_unchecked(u32(cp)));
    }
    return name;
}

auto name(Bytes table, Index legacy, Index typographic) -> String {
    if (!table.contains(0, 6))
        return {};
    auto count = table.word(2), strings = table.word(4);
    if (!table.contains(6, Serial(count) * 12))
        return {};
    String result;
    Index best{};
    for (Serial i{}; i < count; ++i) {
        const auto p = 6 + 12 * i;
        auto platform = table.word(p), encoding = table.word(p + 2), language = table.word(p + 4);
        auto id = table.word(p + 6);
        if ((id != legacy && id != typographic) ||
            (platform != 0 && (platform != 3 || (encoding != 1 && encoding != 10))))
            continue;
        auto length = table.word(p + 8);
        auto offset = Serial(strings) + table.word(p + 10);
        auto priority = (id == typographic ? 4u : 1u) + (language == 0x409 ? 2u : 0u);
        if (priority <= best || !table.contains(offset, length))
            continue;
        auto decoded = name_string(table.sub(offset, length));
        if (!decoded.is_empty()) {
            result = rstd::move(decoded);
            best = priority;
        }
    }
    return result;
}

auto cmap_length(Bytes cmap, Serial offset, Index format) -> Serial {
    if (format == 4 && cmap.contains(offset, 14)) {
        auto length = cmap.word(offset + 2);
        auto segment_bytes = cmap.word(offset + 6);
        if (segment_bytes && !(segment_bytes & 1) && length >= 16 + 4 * segment_bytes &&
            cmap.contains(offset, length))
            return length;
    } else if ((format == 12 || format == 13) && cmap.contains(offset, 16)) {
        auto length = cmap.dword(offset + 4);
        auto groups = cmap.dword(offset + 12);
        if (groups && length >= 16 + Serial(groups) * 12 && cmap.contains(offset, length))
            return length;
    }
    return 0;
}
} // namespace sfnt

struct Sfnt {
    String family, name;
    rstd::uint16_t weight{400};
    bool italic{}, color_capable{};
    Index glyph_count{};
    Vec<FontAxis> axes;
    Serial cmap_offset{}, cmap_length{};

    auto glyph(slice<u8> source, Index cp) const -> Index {
        sfnt::Bytes bytes{source};
        if (!bytes.contains(cmap_offset, cmap_length) || !cmap_length)
            return 0;
        const auto cmap = bytes.sub(cmap_offset, cmap_length);
        auto format = cmap.word(0);
        Index result{};
        if (format == 4) {
            if (cp > 0xffff)
                return 0;
            auto segment = Serial(cmap.word(6)) / 2;
            Serial first{}, last = segment;
            while (first < last) {
                auto middle = first + (last - first) / 2;
                if (cmap.word(14 + 2 * middle) < cp)
                    first = middle + 1;
                else
                    last = middle;
            }
            if (first == segment)
                return 0;
            auto start = cmap.word(16 + 2 * (segment + first));
            if (cp < start)
                return 0;
            auto delta = cmap.word(16 + 2 * (2 * segment + first));
            auto range = 16 + 2 * (3 * segment + first);
            auto offset = cmap.word(range);
            if (!offset) {
                result = (cp + delta) & 0xffff;
            } else {
                auto address = range + offset + 2 * (cp - start);
                if (cmap.contains(address, 2)) {
                    auto id = cmap.word(address);
                    if (id)
                        result = (id + delta) & 0xffff;
                }
            }
        } else {
            Serial first{}, last = cmap.dword(12);
            while (first < last) {
                auto middle = first + (last - first) / 2;
                auto group = 16 + 12 * middle;
                auto start = cmap.dword(group), end = cmap.dword(group + 4);
                if (cp < start)
                    last = middle;
                else if (cp > end)
                    first = middle + 1;
                else {
                    auto id = Serial(cmap.dword(group + 8)) + (format == 12 ? cp - start : 0);
                    return id < glyph_count ? Index(id) : 0;
                }
            }
        }
        return result < glyph_count ? result : 0;
    }
};

inline auto read_sfnt(slice<u8> data, Index face) -> Result<Sfnt, TextError> {
    const sfnt::Bytes bytes{data};
    if (!bytes.contains(0, 12))
        return Err(TextError::Font);
    Serial directory{};
    if (bytes.dword(0) == font_axis_tag('t', 't', 'c', 'f')) {
        auto faces = bytes.dword(8);
        if (face >= faces || !bytes.contains(12, Serial(faces) * 4))
            return Err(TextError::Font);
        directory = bytes.dword(12 + Serial(face) * 4);
    } else if (face) {
        return Err(TextError::Font);
    }
    if (!bytes.contains(directory, 12))
        return Err(TextError::Font);
    const auto version = bytes.dword(directory);
    if (version != 0x00010000 && version != font_axis_tag('O', 'T', 'T', 'O') &&
        version != font_axis_tag('t', 'r', 'u', 'e'))
        return Err(TextError::Unsupported);
    const auto count = bytes.word(directory + 4);
    if (!bytes.contains(directory + 12, Serial(count) * 16))
        return Err(TextError::Font);

    auto table = [&](Index tag) -> sfnt::Bytes {
        for (Serial i{}; i < count; ++i) {
            auto entry = directory + 12 + 16 * i;
            if (bytes.dword(entry) == tag) {
                auto offset = bytes.dword(entry + 8), length = bytes.dword(entry + 12);
                if (bytes.contains(offset, length))
                    return bytes.sub(offset, length);
                break;
            }
        }
        return {};
    };
    const auto head = table(font_axis_tag('h', 'e', 'a', 'd'));
    const auto maxp = table(font_axis_tag('m', 'a', 'x', 'p'));
    const auto cmap = table(font_axis_tag('c', 'm', 'a', 'p'));
    if (!head.contains(0, 46) || !maxp.contains(0, 6) || !cmap.contains(0, 4))
        return Err(TextError::Font);
    Sfnt result;
    result.color_capable = table(font_axis_tag('C', 'O', 'L', 'R')).size() ||
                           table(font_axis_tag('C', 'B', 'D', 'T')).size() ||
                           table(font_axis_tag('s', 'b', 'i', 'x')).size() ||
                           table(font_axis_tag('S', 'V', 'G', ' ')).size();
    result.glyph_count = maxp.word(4);
    if (!result.glyph_count || !cmap.contains(4, Serial(cmap.word(2)) * 8))
        return Err(TextError::Font);
    const auto os2 = table(font_axis_tag('O', 'S', '/', '2'));
    const auto weight = os2.contains(4, 2) ? os2.word(4) : 0;
    if (weight >= 1 && weight <= 1000)
        result.weight = rstd::uint16_t(weight);
    else if (head.word(44) & 1)
        result.weight = 700;
    result.italic = (head.word(44) & 2) != 0;
    Index best{};
    Serial chosen{};
    for (Serial i{}; i < cmap.word(2); ++i) {
        const auto record = 4 + 8 * i;
        const auto platform = cmap.word(record), encoding = cmap.word(record + 2);
        const auto offset = cmap.dword(record + 4);
        if ((platform != 0 && (platform != 3 || (encoding != 1 && encoding != 10))) ||
            !cmap.contains(offset, 2))
            continue;
        auto format = cmap.word(offset);
        auto length = sfnt::cmap_length(cmap, offset, format);
        auto priority = format == 12 ? 3u : format == 4 ? 2u : 1u;
        if (length && priority > best) {
            best = priority;
            chosen = offset;
            result.cmap_length = length;
        }
    }
    if (!best)
        return Err(TextError::Unsupported);
    result.cmap_offset = Serial(cmap.value.as_raw_ptr() - data.as_raw_ptr()) + chosen;

    const auto names = table(font_axis_tag('n', 'a', 'm', 'e'));
    result.family = sfnt::name(names, 1, 16);
    if (result.family.is_empty())
        result.family = String::make("Unknown"_str);
    result.name = sfnt::name(names, 4, 4);
    if (result.name.is_empty())
        result.name = String::make(result.family.as_str());

    const auto fvar = table(font_axis_tag('f', 'v', 'a', 'r'));
    if (fvar.size()) {
        if (!fvar.contains(0, 16) || fvar.word(0) != 1)
            return Err(TextError::Font);
        auto start = fvar.word(4), axes = fvar.word(8), stride = fvar.word(10);
        if (axes > 4096 || stride < 20 || start < 16 ||
            !fvar.contains(start, Serial(axes) * stride))
            return Err(TextError::Font);
        result.axes.reserve(usize(axes));
        for (Serial i{}; i < axes; ++i) {
            auto offset = start + stride * i;
            auto minimum = sfnt::fixed(fvar.dword(offset + 4));
            auto def = sfnt::fixed(fvar.dword(offset + 8));
            auto maximum = sfnt::fixed(fvar.dword(offset + 12));
            if (minimum > def || def > maximum)
                return Err(TextError::Font);
            result.axes.push({fvar.dword(offset), minimum, def, maximum});
        }
    }
    return Ok(rstd::move(result));
}
} // namespace vectext::android
