module vectext:font.cache;
import :font.types;
import :types;
import rstd;
using namespace rstd::prelude;

namespace vectext {
template <class T> class FontCache {
    using Handle = rstd::sync::Arc<T>;
    TextBuffer<rstd::sync::Weak<T>> instances_;
    TextBuffer<Handle> retained_;

  public:
    explicit FontCache(const TextAllocator &allocator)
        : instances_(allocator.clone()), retained_(allocator.clone()) {}
    void clear() { retained_.clear(); }
    auto alive() const -> Serial {
        Serial count{};
        for (const auto &weak : instances_)
            if (!weak.expired())
                ++count;
        return count;
    }
    template <class Match, class Create>
    auto resolve(const TextLimits &limits, FontStats &stats, Match matches, Create create)
        -> Result<Handle, TextError> {
        for (usize i{}; i < instances_.len();) {
            auto instance = instances_[i].upgrade();
            if (!instance) {
                instances_.remove(i);
                continue;
            }
            if (instance->revision == stats.revision && matches(instance)) {
                ++stats.font_hits;
                return Ok(rstd::move(instance));
            }
            ++i;
        }
        if (instances_.len() >= usize(limits.font_instances)) {
            clear();
            // Layouts can keep instances alive after collection eviction.
            if (alive() >= limits.font_instances)
                return Err(TextError::Limit);
        }
        auto result = create();
        auto status = result.get_mut().unwrap()->initialize();
        if (status.is_err())
            return Err(status.unwrap_err());
        instances_.push(result.downgrade());
        retained_.push(result.clone());
        ++stats.font_loads;
        return Ok(rstd::move(result));
    }
};
} // namespace vectext
