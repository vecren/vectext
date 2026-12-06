module vectext:font.collection.common;
import :font.state;
import :platform;
import :types;
using namespace rstd::prelude;
namespace vectext {
auto add_source(Collection &c, TextBuffer<u8> bytes, Index index, String path, bool application)
    -> Result<Arc<Source>, TextError> {
    if (bytes.is_empty())
        return Err(TextError::Font);
    if (bytes.len().to_primitive() > c.limits.font_bytes - c.source_bytes())
        return Err(TextError::Limit);
    auto parsed = platform::parse_source(c.config, rstd::move(bytes), index, path.as_str());
    if (parsed.is_err())
        return Err(parsed.unwrap_err());
    auto source = Arc<Source>::make_in(c.allocator.clone(), rstd::move(parsed).unwrap(),
                                       rstd::move(path), application);
    source->revision = c.counters.revision;
    c.all_sources.push(source.downgrade());
    c.sources.push(source.clone());
    return Ok(rstd::move(source));
}
} // namespace vectext
