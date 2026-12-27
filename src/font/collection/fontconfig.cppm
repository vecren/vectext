module;
#include <rstd/macro.hpp>
module vectext:font.collection.fontconfig;
import :font.state;
import :font.collection.common;
import :platform.common;
import :types;
import vectext.ffi.fontconfig;
import rstd.log;
using namespace rstd::prelude;
using namespace rstd::literals;
namespace vectext {
namespace fc = ffi::fontconfig;
constexpr auto fontconfig_log = rstd::log::Target{"vectext.fontconfig"_str};
auto pattern_supports(fc::FcPattern *pattern, Index cp) -> bool {
    fc::FcCharSet *charset{};
    return fc::FcPatternGetCharSet(pattern, fc::FC_CHARSET, 0, &charset) != fc::FcResultMatch ||
           fc::FcCharSetHasChar(charset, cp);
}

struct FileFace {
    ref<str> path;
    int index;
    auto operator==(const FileFace &) const -> bool = default;
};
auto file_face(fc::FcPattern *pattern) -> FileFace {
    fc::FcChar8 *file{};
    int index{};
    auto path = fc::FcPatternGetString(pattern, fc::FC_FILE, 0, &file) == fc::FcResultMatch && file
                    ? string_view(reinterpret_cast<const char *>(file))
                    : ""_str;
    if (fc::FcPatternGetInteger(pattern, fc::FC_INDEX, 0, &index) != fc::FcResultMatch)
        index = -1;
    return {path, index};
}

auto same_face(fc::FcPattern *a, fc::FcPattern *b) -> bool {
    int a_index{}, b_index{};
    const bool a_application =
        fc::FcPatternGetInteger(a, "vectext-source", 0, &a_index) == fc::FcResultMatch;
    const bool b_application =
        fc::FcPatternGetInteger(b, "vectext-source", 0, &b_index) == fc::FcResultMatch;
    if (a_application || b_application)
        return a_application && b_application && a_index == b_index;

    return file_face(a) == file_face(b);
}

auto font_sets(Collection &c, const FontconfigMatch &match, fc::FcFontSet *(&sets)[3]) -> int {
    sets[0] = match.application.get();
    int count = 1;
    const decltype(fc::FcSetSystem) kinds[]{fc::FcSetSystem, fc::FcSetApplication};
    for (auto kind : kinds)
        if (auto *set = fc::FcConfigGetFonts(c.config.get(), kind))
            sets[count++] = set;
    return count;
}

auto primary_pattern(Collection &c, const FontconfigMatch &match) -> fc::FcPattern * {
    if (!match.primary) {
        fc::FcFontSet *sets[3];
        const auto count = font_sets(c, match, sets);
        fc::FcResult status;
        match.primary.reset(
            fc::FcFontSetMatch(c.config.get(), sets, count, match.request->get(), &status));
    }
    return match.primary.get();
}

auto load_candidate_font(Collection &c, Candidate &candidate, Scalar size, Option<unsigned> weight,
                         DesignCoordinates variations) -> Result<empty, TextError>;

struct FontconfigCandidates {
    struct Cached {
        int index;
        Candidate candidate;
    };

    Arc<FontconfigMatch> match;
    Vec<Cached> cached;
    Option<Candidate> selected_primary;
    int explicit_index{-1};
    DesignCoordinates coordinates;

    auto make_candidate(fc::FcPattern *pattern, Option<Arc<Source>> source,
                        bool prepared = false) const -> Result<Candidate, TextError> {
        fc::Pattern copy(fc::FcPatternDuplicate(pattern));
        if (!copy)
            return Err(TextError::Font);
        Candidate candidate{.pattern = rstd::move(copy), .source = rstd::move(source)};
#if __is_target_os(linux) && !__is_target_environment(android)
        if (!prepared)
            candidate.render_request = Some(match->request.clone());
#else
        (void)prepared;
#endif
        return Ok(rstd::move(candidate));
    }

    auto matched_candidate(Collection &c, fc::FcPattern *pattern, bool &limited,
                           bool prepared = false) const -> Result<Option<Candidate>, TextError> {
        int app{};
        Option<Arc<Source>> source;
        if (fc::FcPatternGetInteger(pattern, "vectext-source", 0, &app) == fc::FcResultMatch) {
            if (app < 0 || usize(app) >= c.sources.len())
                return Err(TextError::Font);
            source = Some(c.sources[usize(app)].clone());
        }
        auto candidate = rstd_try(make_candidate(pattern, rstd::move(source), prepared));
        auto loaded = load_candidate_font(c, candidate, match->size, match->weight, coordinates);
        if (loaded.is_err()) {
            const auto error = loaded.unwrap_err();
            if (error == TextError::Limit) {
                limited = true;
                return Ok(None());
            }
            if (error == TextError::Font || error == TextError::Unsupported)
                return Ok(None());
            return Err(error);
        }
        return Ok(Some(rstd::move(candidate)));
    }

    auto sorted(Collection &c) const -> Result<fc::FcFontSet *, TextError> {
        if (!match->fallback) {
            fc::FcFontSet *sets[3];
            const auto count = font_sets(c, *match, sets);
            fc::FcResult status;
            match->fallback.reset(fc::FcFontSetSort(
                c.config.get(), sets, count, match->request->get(), fc::FcFalse, nullptr, &status));
            if (!match->fallback)
                return Err(TextError::Font);
        }
        return Ok(match->fallback.get());
    }

    auto primary(Collection &c) -> Result<Candidate *, TextError> {
        if (selected_primary)
            return Ok(&*selected_primary);
        // A live layout can pin the preferred face's budget. Keep that choice request-local.
        bool limited{};
        if (auto *pattern = primary_pattern(c, *match)) {
            selected_primary = rstd_try(matched_candidate(c, pattern, limited, true));
            if (selected_primary)
                return Ok(&*selected_primary);
        }

        // An incomplete cache entry can win FcFontSetMatch without a usable face index.
        auto *fonts = rstd_try(sorted(c));
        for (int i = 0; i < fonts->nfont; ++i) {
            if (match->is_rejected(i))
                continue;
            if (match->primary && same_face(match->primary.get(), fonts->fonts[i])) {
                if (!limited)
                    match->reject(i);
                continue;
            }
            fc::Pattern prepared(
                fc::FcFontRenderPrepare(c.config.get(), match->request->get(), fonts->fonts[i]));
            if (!prepared) {
                rstd::log::debug(fontconfig_log, "failed to prepare primary family={} candidate={}",
                                 match->family.as_str(), i);
                match->reject(i);
                continue;
            }
            selected_primary = rstd_try(matched_candidate(c, prepared.get(), limited, true));
            if (!selected_primary) {
                if (!limited)
                    match->reject(i);
                continue;
            }
            if (!limited)
                match->primary = rstd::move(prepared);
            rstd::log::debug(fontconfig_log, "replaced primary family={} size={} with {}",
                             match->family.as_str(), match->size,
                             (*selected_primary->font)->source->data.name.as_str());
            return Ok(&*selected_primary);
        }
        rstd::log::debug(fontconfig_log, "no usable font for family={} size={}",
                         match->family.as_str(), match->size);
        return Err(limited ? TextError::Limit : TextError::Font);
    }

    auto is_primary(fc::FcPattern *pattern) const -> bool {
        if (explicit_index < 0)
            return same_face(selected_primary->pattern.get(), pattern);
        int app{};
        return fc::FcPatternGetInteger(pattern, "vectext-source", 0, &app) == fc::FcResultMatch &&
               app == explicit_index;
    }

    auto next_fallback(Collection &c, int &cursor, Index cp) -> Result<Candidate *, TextError> {
        auto *fonts = rstd_try(sorted(c));
        bool limited{};
        // Only usable faces covering the glyph count against its fallback budget.
        while (cursor < fonts->nfont) {
            const auto index = cursor++;
            auto *pattern = fonts->fonts[index];
            if (match->is_rejected(index) || !pattern_supports(pattern, cp) || is_primary(pattern))
                continue;
            for (auto &entry : cached)
                if (entry.index == index)
                    return Ok(&entry.candidate);
            auto candidate = rstd_try(matched_candidate(c, pattern, limited));
            if (!candidate) {
                if (!limited)
                    match->reject(index);
                continue;
            }
            cached.push(Cached{index, rstd::move(candidate).unwrap()});
            return Ok(&cached[cached.len() - usize(1)].candidate);
        }
        if (limited)
            return Err(TextError::Limit);
        return Ok(static_cast<Candidate *>(nullptr));
    }
};

auto matches_family(const FontconfigMatch &single, fc::FcPattern *face) -> bool {
    const auto family = single.family.as_str();
    if (same_family(family, "system-ui"_str) || same_family(family, "sans-serif"_str) ||
        same_family(family, "serif"_str) || same_family(family, "monospace"_str) ||
        same_family(family, "cursive"_str) || same_family(family, "fantasy"_str))
        return true;
    // Weak substitutions can match a system default even for an absent family.
    fc::FcValue value;
    fc::FcValueBinding binding;
    for (int i = 0; fc::FcPatternGetWithBinding(single.request->get(), fc::FC_FAMILY, i, &value,
                                                &binding) == fc::FcResultMatch;
         ++i) {
        if (binding != fc::FcValueBindingStrong || value.type != fc::FcTypeString)
            continue;
        const auto name = string_view(reinterpret_cast<const char *>(value.u.s));
        fc::FcChar8 *actual{};
        for (int j = 0;
             fc::FcPatternGetString(face, fc::FC_FAMILY, j, &actual) == fc::FcResultMatch; ++j)
            if (same_family(name, string_view(reinterpret_cast<const char *>(actual))))
                return true;
    }
    return false;
}

auto fontconfig_match(Collection &c, const TextRequest &request)
    -> Result<Arc<FontconfigMatch>, TextError> {
    auto &cache = c.fontconfig_matches;
    for (auto i = cache.len(); i > usize();) {
        --i;
        if (!cache[i]->matches(request))
            continue;
        if (i + usize(1) != cache.len()) {
            auto recent = cache.remove(i);
            cache.push(rstd::move(recent));
        }
        return Ok(cache[cache.len() - usize(1)].clone());
    }

    fc::Pattern pattern(fc::FcPatternCreate());
    auto add_string = [&](const char *key, ref<str> value) {
        auto buffer = terminated(value);
        return fc::FcPatternAddString(
            pattern.get(), key,
            reinterpret_cast<const fc::FcChar8 *>(buffer.as_slice().as_raw_ptr()));
    };
    auto add_family = [&](ref<str> family) {
        if (c.system && same_family(family, "system-ui"_str)) {
            // A weak generic can lose to a later named fallback. Bind the default UI family first.
            auto base = fontconfig_match(c, {.family = "sans"_str, .language = request.language});
            auto *face = base ? primary_pattern(c, **base) : nullptr;
            fc::FcChar8 *name{};
            if (face && fc::FcPatternGetString(face, fc::FC_FAMILY, 0, &name) == fc::FcResultMatch)
                return fc::FcPatternAddString(pattern.get(), fc::FC_FAMILY, name);
        }
        return add_string(fc::FC_FAMILY, family);
    };
    // A literal "und" can override the locale's preferred face in Fontconfig.
    const bool has_language = !request.language->is_empty() && request.language != "und"_str;
    if (!pattern || !add_family(request.family))
        return Err(TextError::Font);
    for (const auto &name : request.fallback_families)
        if (!add_family(name.as_str()))
            return Err(TextError::Font);
    if ((has_language && !add_string(fc::FC_LANG, request.language)) ||
        !fc::FcPatternAddDouble(pattern.get(), fc::FC_WEIGHT,
                                fc::FcWeightFromOpenTypeDouble(request.resolved_weight())) ||
        !fc::FcPatternAddInteger(pattern.get(), fc::FC_SLANT,
                                 request.italic ? fc::FC_SLANT_ITALIC : fc::FC_SLANT_ROMAN) ||
        !fc::FcPatternAddDouble(pattern.get(), fc::FC_PIXEL_SIZE, request.size) ||
        !fc::FcPatternAddBool(pattern.get(), fc::FC_SCALABLE, fc::FcTrue) ||
        !fc::FcConfigSubstitute(c.config.get(), pattern.get(), fc::FcMatchPattern))
        return Err(TextError::Font);
    // The default substitution otherwise prefers every static face over a variable one.
    fc::FcBool variable{};
    if (fc::FcPatternGetBool(pattern.get(), fc::FC_VARIABLE, 0, &variable) != fc::FcResultMatch &&
        !fc::FcPatternAddBool(pattern.get(), fc::FC_VARIABLE, fc::FcDontCare))
        return Err(TextError::Font);
    fc::FcDefaultSubstitute(pattern.get());
    fc::FontSet memory(fc::FcFontSetCreate());
    if (!memory)
        return Err(TextError::Font);
    for (usize i{}; i < c.sources.len(); ++i) {
        auto &source = c.sources[i];
        if (!source->available_by_name())
            continue;
        fc::Pattern copy(fc::FcPatternDuplicate(source->data.pattern.get()));
        if (!copy)
            return Err(TextError::Font);
        // FcFreeTypeQueryFace describes only one instance of a registered font.
        if (auto axis = source->weight_axis()) {
            fc::FcPatternDel(copy.get(), fc::FC_WEIGHT);
            if (!fc::FcPatternAddDouble(
                    copy.get(), fc::FC_WEIGHT,
                    fc::FcWeightFromOpenTypeDouble(axis_weight(*axis, request.resolved_weight()))))
                return Err(TextError::Font);
        }
        if (!fc::FcPatternAddInteger(copy.get(), "vectext-source",
                                     static_cast<int>(i.to_primitive())) ||
            !fc::FcFontSetAdd(memory.get(), copy.get()))
            return Err(TextError::Font);
        copy.release();
    }
    auto match = Arc<FontconfigMatch>::make(FontconfigMatch{
        .family = String::make(request.family),
        .language = String::make(request.language),
        .fallbacks = Vec<String>::from(request.fallback_families),
        .size = request.size,
        .weight = request.requested_weight(),
        .italic = request.italic,
        .ordered_families = request.ordered_families,
        .request = Arc<fc::Pattern>::make(rstd::move(pattern)),
        .application = rstd::move(memory),
        .rejected = TextBuffer<bool>(c.allocator.clone()),
    });
    if (c.system && request.ordered_families && !request.fallback_families.is_empty()) {
        // Keep the full pattern for missing glyphs. Its substitutions can change language
        // and color preference for the whole list, including otherwise ordinary spaces.
        auto single = request;
        single.fallback_families = {};
        single.ordered_families = false;
        for (usize i{}; i <= request.fallback_families.len(); ++i) {
            if (i != usize())
                single.family = request.fallback_families[i - usize(1)].as_str();
            auto base = rstd_try(fontconfig_match(c, single));
            auto *face = primary_pattern(c, *base);
            if (!face || !matches_family(*base, face))
                continue;
            match->primary.reset(fc::FcPatternDuplicate(face));
            if (!match->primary)
                return Err(TextError::Font);
            break;
        }
    }
    constexpr usize match_capacity{32};
    if (cache.len() == match_capacity)
        cache.remove(usize());
    cache.push(match.clone());
    return Ok(rstd::move(match));
}

auto candidates(Collection &c, TextRequest request) -> Result<FontconfigCandidates, TextError> {
    auto matched = fontconfig_match(c, request);
    if (matched.is_err())
        return Err(matched.unwrap_err());
    FontconfigCandidates output{.match = matched.unwrap(),
                                .coordinates = DesignCoordinates::fallback(request)};
    if (request.source.is_some()) {
        if (request.source->collection != c.id)
            return Err(TextError::InvalidValue);
        for (usize i{}; i < c.sources.len(); ++i) {
            auto &source = c.sources[i];
            if (source->id != request.source->source)
                continue;
            auto candidate =
                output.make_candidate(source->data.pattern.get(), Some(source.clone()));
            if (candidate.is_err())
                return Err(candidate.unwrap_err());
            output.selected_primary = Some(rstd::move(candidate).unwrap());
            output.explicit_index = static_cast<int>(i.to_primitive());
            break;
        }
        if (!output.selected_primary)
            return Err(TextError::InvalidValue);
    }
    return Ok(rstd::move(output));
}
#if __is_target_os(linux) && !__is_target_environment(android)
auto matched_raster_options(Collection &collection, const Candidate &candidate)
    -> Result<GlyphRasterOptions, TextError> {
    auto *pattern = candidate.pattern.get();
    fc::Pattern rendered;
    if (candidate.render_request) {
        rendered.reset(fc::FcFontRenderPrepare(collection.config.get(),
                                               (*candidate.render_request)->get(), pattern));
        if (!rendered)
            return Err(TextError::Font);
        pattern = rendered.get();
    }
    int hint_style = fc::FC_HINT_FULL;
    fc::FcPatternGetInteger(pattern, fc::FC_HINT_STYLE, 0, &hint_style);
    auto hinting = GlyphHinting::Full;
    switch (hint_style) {
    case fc::FC_HINT_NONE:
        hinting = GlyphHinting::None;
        break;
    case fc::FC_HINT_SLIGHT:
        hinting = GlyphHinting::Light;
        break;
    case fc::FC_HINT_MEDIUM:
        hinting = GlyphHinting::Medium;
        break;
    }
    fc::FcBool autohint{};
    fc::FcPatternGetBool(pattern, fc::FC_AUTOHINT, 0, &autohint);
    return Ok(GlyphRasterOptions{.hinting = hinting, .autohint = autohint != fc::FcFalse});
}
#endif
auto load_file_source(Collection &c, ref<str> path, Index index) -> Result<Arc<Source>, TextError> {
    const auto revision = c.counters.revision;
    for (const auto &weak : c.all_sources) {
        auto source = weak.upgrade();
        if (source && source->revision == revision && source->data.file &&
            (*source->data.file)->path.as_str() == path && source->data.index == index)
            return Ok(rstd::move(source));
    }
    Option<Arc<platform::FontFile>> file;
    for (const auto &weak : c.font_files) {
        auto existing = weak.upgrade();
        if (existing && existing->revision == revision && existing->path.as_str() == path) {
            file = Some(rstd::move(existing));
            break;
        }
    }
    const bool new_file = file.is_none();
    if (new_file) {
        const auto available = c.limits.font_bytes - c.source_bytes();
        auto opened = platform::FontFile::open(path, revision, available, c.allocator);
        if (!opened && opened.unwrap_err() == TextError::Limit && !c.font_files.is_empty()) {
            c.clear_cached_fonts();
            const auto reclaimed = c.limits.font_bytes - c.source_bytes();
            if (reclaimed > available)
                opened = platform::FontFile::open(path, revision, reclaimed, c.allocator);
        }
        if (opened.is_err()) {
            rstd::log::debug(fontconfig_log, "failed to open file={} index={} error={}", path,
                             index, unsigned(opened.unwrap_err()));
            return Err(opened.unwrap_err());
        }
        file = Some(rstd::move(opened).unwrap());
    }
    auto parsed = platform::parse_file_source(file->clone(), index);
    if (parsed.is_err()) {
        rstd::log::debug(fontconfig_log, "failed to parse file={} index={} error={}", path, index,
                         unsigned(parsed.unwrap_err()));
        return Err(parsed.unwrap_err());
    }
    if (new_file)
        c.font_files.push(file->downgrade());
    return Ok(retain_source(c, rstd::move(parsed).unwrap(), String(), false));
}

auto load_candidate_font(Collection &c, Candidate &candidate, Scalar size, Option<unsigned> weight,
                         DesignCoordinates variations) -> Result<empty, TextError> {
    Option<Arc<Source>> source;
    if (candidate.source.is_some())
        source = Some(candidate.source->clone());
    else {
        const auto [path, index] = file_face(candidate.pattern.get());
        if (path->is_empty() || index < 0) {
            rstd::log::debug(fontconfig_log, "incomplete font pattern file={} index={}", path,
                             index);
            return Err(TextError::Font);
        }
        source = Some(rstd_try(load_file_source(c, path, static_cast<Index>(index))));
    }
#if __is_target_os(linux) && !__is_target_environment(android)
    auto matched_options = matched_raster_options(c, candidate);
    if (matched_options.is_err())
        return Err(matched_options.unwrap_err());
    const auto raster_defaults = matched_options.unwrap();
#else
    const GlyphRasterOptions raster_defaults;
#endif
    auto loaded = c.font(source->clone(), size, weight, variations, raster_defaults);
    if (loaded.is_err()) {
        rstd::log::debug(fontconfig_log, "failed to initialize font={} size={} error={}",
                         (*source)->data.name.as_str(), size, unsigned(loaded.unwrap_err()));
        return Err(loaded.unwrap_err());
    }
    candidate.font = Some(rstd::move(loaded).unwrap());
    return Ok(empty{});
}

auto candidate_font(Collection &c, Candidate &candidate, Scalar size, Option<unsigned> weight = {},
                    DesignCoordinates variations = {}) -> Result<Arc<Font>, TextError> {
    if (!candidate.font)
        rstd_try(load_candidate_font(c, candidate, size, weight, variations));
    return Ok(candidate.font->clone());
}

auto candidate_supports(const Candidate &candidate, Index cp) -> bool {
    return pattern_supports(candidate.pattern.get(), cp);
}
} // namespace vectext
