module vectext:font.collection.common;
import :font.state;
import :platform;
import :types;
using namespace rstd::prelude;
namespace vectext {
auto same_family(ref<str> a, ref<str> b) -> bool {
    if (a->len() != b->len())
        return false;
    auto lower = [](u8 value) {
        auto scalar = value.to_primitive();
        return scalar >= 'A' && scalar <= 'Z' ? scalar + ('a' - 'A') : scalar;
    };
    for (usize i{}; i < a->len(); ++i)
        if (lower(a->as_bytes()[i]) != lower(b->as_bytes()[i]))
            return false;
    return true;
}

// CSS Fonts 4 searches the preferred side first, with a special order from 400 to 500.
constexpr auto weight_rank(unsigned requested, unsigned available) -> unsigned {
    if (requested < 400)
        return available <= requested ? requested - available : available - 1;
    if (requested > 500)
        return available >= requested ? available - requested : 1000 - available;
    if (available < requested)
        return 500 - available;
    return available <= 500 ? available - requested : available - 1;
}
auto style_rank(const TextRequest &request, const Source &source, bool italic) -> unsigned {
    const auto requested = request.resolved_weight();
    const auto axis = source.weight_axis();
    const auto weight = axis ? axis_weight(*axis, requested) : platform::source_weight(source.data);
    const auto available = rstd::cmp::max(1.0, rstd::cmp::min(1000.0, weight));
    const auto style = request.italic == italic ? 0u : 1000u;
    return style + weight_rank(requested, static_cast<unsigned>(__builtin_round(available)));
}
struct RankedSource {
    bool family_match;
    unsigned rank;
    Arc<Source> source;
};
auto rank_source(Vec<RankedSource> &memory, const TextRequest &request, const Arc<Source> &source,
                 bool family_match, bool italic) -> void {
    const auto rank = style_rank(request, *source, italic);
    usize position{};
    for (auto &entry : memory) {
        if (entry.family_match != family_match ? family_match : entry.rank > rank)
            break;
        ++position;
    }
    memory.insert(position, RankedSource{family_match, rank, source.clone()});
}
auto retain_source(Collection &c, platform::SourceData data, String path, bool application,
                   Option<FontMetrics> metrics = {}, FontAccess access = FontAccess::Collection)
    -> Arc<Source> {
    auto source = Arc<Source>::make_in(c.allocator.clone(), rstd::move(data), rstd::move(path),
                                       application, c.counters.revision, metrics, access);
    c.all_sources.push(source.downgrade());
    c.sources.push(source.clone());
    return source;
}
auto add_source(Collection &c, TextBuffer<u8> bytes, Index index, String path, bool application,
                Option<FontMetrics> metrics = {}, FontAccess access = FontAccess::Collection)
    -> Result<Arc<Source>, TextError> {
    if (bytes.is_empty())
        return Err(TextError::Font);
    if (bytes.len().to_primitive() > c.limits.font_bytes - c.source_bytes())
        return Err(TextError::Limit);
#if __is_target_os(linux) && !__is_target_environment(android)
    auto parsed = platform::parse_source(c.config, rstd::move(bytes), index, path.as_str(),
                                         access == FontAccess::GlyphIndices);
#else
    auto parsed = platform::parse_source(c.config, rstd::move(bytes), index, path.as_str());
#endif
    if (parsed.is_err())
        return Err(parsed.unwrap_err());
    return Ok(retain_source(c, rstd::move(parsed).unwrap(), rstd::move(path), application, metrics,
                            access));
}
} // namespace vectext
