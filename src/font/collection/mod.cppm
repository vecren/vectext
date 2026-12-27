module;
#include <rstd/macro.hpp>

module vectext:font.collection;
import :font.collection.common;
#if __is_target_environment(android)
import :font.collection.android;
#elif __is_target_os(macos)
import :font.collection.coretext;
#elif __is_target_os(windows)
import :font.collection.directwrite;
#else
import :font.collection.fontconfig;
#endif
import :font.state;
using namespace rstd::prelude;
namespace vectext {
struct ResolvedGlyph {
    Arc<Font> font;
    Index glyph{};
    bool missing{};
    GlyphMetrics metrics;
};
#if __is_target_os(windows) || __is_target_os(macos) || __is_target_environment(android)
using FontCandidates = Vec<Candidate>;
auto primary_candidate(Collection &, FontCandidates &choices) -> Result<Candidate *, TextError> {
    return Ok(&choices[usize()]);
}
#else
using FontCandidates = FontconfigCandidates;
auto primary_candidate(Collection &collection, FontCandidates &choices)
    -> Result<Candidate *, TextError> {
    return choices.primary(collection);
}
#endif
struct FontResolver {
    FontCandidates choices;
    Arc<Font> primary;
    TextRequest request;
    auto probe(Collection &collection, Candidate &candidate, Index cp)
        -> Result<Option<ResolvedGlyph>, TextError> {
        auto font =
            rstd_try(candidate_font(collection, candidate, request.size, request.requested_weight(),
                                    DesignCoordinates::fallback(request)));
        auto glyph = font->glyph(cp);
        if (!glyph)
            return Ok(None());
        auto measured = font->layout_metrics(glyph, request);
        if (measured.is_err()) {
            auto error = measured.unwrap_err();
            if (error == TextError::Unsupported)
                return Ok(None());
            return Err(error);
        }
        return Ok(Some(ResolvedGlyph{rstd::move(font), glyph, false, measured.unwrap()}));
    }
    auto resolve(Collection &collection, Index cp) -> Result<ResolvedGlyph, TextError> {
#if __is_target_os(windows) || __is_target_os(macos) || __is_target_environment(android)
        for (auto &candidate : choices) {
            if (candidate_supports(candidate, cp)) {
                auto resolved = rstd_try(probe(collection, candidate, cp));
                if (resolved)
                    return Ok(rstd::move(resolved).unwrap());
            }
        }
#if __is_target_os(windows) || __is_target_environment(android)
        auto fallback = rstd_try(fallback_candidate(collection, choices, request, cp));
        if (fallback) {
            auto resolved = rstd_try(probe(collection, *fallback, cp));
            choices.push(rstd::move(fallback).unwrap());
            if (resolved)
                return Ok(rstd::move(resolved).unwrap());
        }
#endif
#else
        auto *first = rstd_try(choices.primary(collection));
        if (candidate_supports(*first, cp)) {
            auto resolved = rstd_try(probe(collection, *first, cp));
            if (resolved)
                return Ok(rstd::move(resolved).unwrap());
        }
        int cursor{};
        for (Index attempt = 1; attempt < collection.limits.fallback_attempts; ++attempt) {
            auto *candidate = rstd_try(choices.next_fallback(collection, cursor, cp));
            if (!candidate)
                break;
            auto resolved = rstd_try(probe(collection, *candidate, cp));
            if (resolved)
                return Ok(rstd::move(resolved).unwrap());
        }
#endif
        auto measured = primary->layout_metrics(0, request);
        if (measured.is_err())
            return Err(measured.unwrap_err());
        return Ok(ResolvedGlyph{primary.clone(), 0, true, measured.unwrap()});
    }
};
auto resolver(Collection &collection, TextRequest request) -> Result<FontResolver, TextError> {
    if (request.variation_mode == FontVariationMode::Exact && !request.variations.is_empty() &&
        (request.source.is_none() || collection.registered(*request.source).is_none()))
        return Err(TextError::InvalidValue);
    for (auto axis : request.variations)
        if (!finite(axis.value))
            return Err(TextError::InvalidValue);
    auto choices = rstd_try(candidates(collection, request));
    auto *first = rstd_try(primary_candidate(collection, choices));
    auto primary =
        rstd_try(candidate_font(collection, *first, request.size, request.requested_weight(),
                                {request.variations, request.variation_mode}));
    return Ok(FontResolver{rstd::move(choices), rstd::move(primary), request});
}
} // namespace vectext
