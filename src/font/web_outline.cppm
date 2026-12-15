module vectext:font.web_outline;
import :layout;
import :types;
import :platform.common;
import rstd;
using namespace rstd::prelude;

namespace vectext {
// Browser fonts expose coverage, not paths. Trace the half-coverage contour of
// the supersampled mask, preserving winding around holes.
auto web_outline(const GlyphBitmap &mask, const TextAllocator &allocator)
    -> Result<GlyphOutline, TextError> {
    struct Segment {
        Index next;
        Point start;
    };
    rstd::collections::BTreeMap<Index, Segment> edges;
    Vec<Index> starts;
    const auto stride = 2 * (mask.width + 2);
    auto sample = [&](Index x, Index y) -> int {
        if (!x || !y || x > mask.width || y > mask.height)
            return 0;
        return mask.coverage[usize((y - 1) * mask.width + x - 1)];
    };
    constexpr int dx[]{0, 1, 1, 0};
    constexpr int dy[]{0, 0, 1, 1};
    for (Index y{}; y <= mask.height; ++y) {
        for (Index x{}; x <= mask.width; ++x) {
            const int alpha[]{sample(x, y), sample(x + 1, y), sample(x + 1, y + 1),
                              sample(x, y + 1)};
            const auto base = y * stride + x * 2;
            // Even keys identify horizontal edges, odd keys vertical edges.
            const Index key[]{base, base + 3, base + stride, base + 1};
            for (int i = 0; i < 4; ++i) {
                const auto j = (i + 1) % 4;
                if (alpha[i] < 128 || alpha[j] >= 128)
                    continue;
                const auto t = (127.5 - alpha[i]) / (alpha[j] - alpha[i]);
                const auto u = mask.origin.x + x - .5 + dx[i] + (dx[j] - dx[i]) * t;
                const auto v = mask.origin.y + y - .5 + dy[i] + (dy[j] - dy[i]) * t;
                const auto opposite = (i + 2) % 4, previous = (i + 3) % 4;
                // Resolve diagonal saddles by the bilinear value at the center.
                const auto center = alpha[0] + alpha[1] + alpha[2] + alpha[3];
                const auto next = alpha[opposite] < 128
                                      ? (alpha[previous] < 128 ? previous : opposite)
                                  : alpha[previous] < 128 && center < 510 ? previous
                                                                          : j;
                if (starts.len() >= usize(65536))
                    return Err(TextError::Limit);
                edges.insert(key[i], Segment{key[next], {u / mask.scale, v / mask.scale}});
                starts.push(Index(key[i]));
            }
        }
    }
    GlyphOutlineBuilder path(allocator);
    for (auto key : starts) {
        auto first = edges.remove(key);
        if (!first)
            continue;
        path.move(first->start);
        for (auto next = first->next; next != key;) {
            auto segment = edges.remove(next);
            if (!segment)
                return Err(TextError::Raster);
            path.line(segment->start);
            next = segment->next;
        }
        path.close();
    }
    return path.finish();
}
} // namespace vectext
