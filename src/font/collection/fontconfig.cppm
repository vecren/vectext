module vectext:font.collection.fontconfig;
import :font.state;
import :font.collection.common;
import :platform.common;
import vectext.ffi.fontconfig;
using namespace rstd::prelude;
namespace vectext {
namespace fc = ffi::fontconfig;
auto pattern_supports(fc::FcPattern *pattern, Index cp) -> bool {
    fc::FcCharSet *charset{};
    return fc::FcPatternGetCharSet(pattern, fc::FC_CHARSET, 0, &charset) != fc::FcResultMatch ||
           fc::FcCharSetHasChar(charset, cp);
}

struct FontconfigCandidates {
    struct Cached {
        int index;
        Candidate candidate;
    };

    Arc<FontconfigMatch> match;
    Vec<Cached> cached;
    Option<Candidate> explicit_source;
    int explicit_index{-1};

    auto make_candidate(fc::FcPattern *pattern, Option<Arc<Source>> source) const
        -> Result<Candidate, TextError> {
        fc::Pattern copy(fc::FcPatternDuplicate(pattern));
        if (!copy)
            return Err(TextError::Font);
        return Ok(Candidate{.pattern = rstd::move(copy), .source = rstd::move(source),
#if __is_target_os(linux) && !__is_target_environment(android)
                            .render_request = match->request.clone(),
#endif
        });
    }

    auto at(Collection &c, int index) -> Result<Candidate *, TextError> {
        for (auto &entry : cached)
            if (entry.index == index)
                return Ok(&entry.candidate);
        auto *pattern = match->sorted->fonts[index];
        int app{};
        Option<Arc<Source>> source;
        if (fc::FcPatternGetInteger(pattern, "vectext-source", 0, &app) == fc::FcResultMatch) {
            if (app < 0 || usize(app) >= c.sources.len())
                return Err(TextError::Font);
            source = Some(c.sources[usize(app)].clone());
        }
        auto candidate = make_candidate(pattern, rstd::move(source));
        if (candidate.is_err())
            return Err(candidate.unwrap_err());
        cached.push(Cached{index, rstd::move(candidate).unwrap()});
        return Ok(&cached[cached.len() - usize(1)].candidate);
    }

    auto primary(Collection &c) -> Result<Candidate *, TextError> {
        if (explicit_source)
            return Ok(&*explicit_source);
        return at(c, 0);
    }

    auto first_fallback() const -> int { return explicit_source ? 0 : 1; }

    auto next_fallback(Collection &c, int &cursor, Index cp) -> Result<Candidate *, TextError> {
        // Unrelated faces (including named instances) must not spend the glyph's fallback budget.
        while (cursor < match->sorted->nfont) {
            const auto index = cursor++;
            auto *pattern = match->sorted->fonts[index];
            if (!pattern_supports(pattern, cp))
                continue;
            int app{};
            if (explicit_source &&
                fc::FcPatternGetInteger(pattern, "vectext-source", 0, &app) == fc::FcResultMatch &&
                app == explicit_index)
                continue;
            return at(c, index);
        }
        return Ok(static_cast<Candidate *>(nullptr));
    }
};

auto fontconfig_match(Collection &c, const TextRequest &request) -> Result<Arc<FontconfigMatch>, TextError> {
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
    auto family = terminated(request.family), language = terminated(request.language);
    if (!pattern ||
        !fc::FcPatternAddString(
            pattern.get(), fc::FC_FAMILY,
            reinterpret_cast<const fc::FcChar8 *>(family.as_slice().as_raw_ptr())) ||
        !fc::FcPatternAddString(
            pattern.get(), fc::FC_LANG,
            reinterpret_cast<const fc::FcChar8 *>(language.as_slice().as_raw_ptr())) ||
        !fc::FcPatternAddInteger(pattern.get(), fc::FC_WEIGHT,
                                 request.bold ? fc::FC_WEIGHT_BOLD : fc::FC_WEIGHT_REGULAR) ||
        !fc::FcPatternAddInteger(pattern.get(), fc::FC_SLANT,
                                 request.italic ? fc::FC_SLANT_ITALIC : fc::FC_SLANT_ROMAN) ||
        !fc::FcPatternAddDouble(pattern.get(), fc::FC_PIXEL_SIZE, request.size) ||
        !fc::FcPatternAddBool(pattern.get(), fc::FC_SCALABLE, fc::FcTrue) ||
        !fc::FcConfigSubstitute(c.config.get(), pattern.get(), fc::FcMatchPattern))
        return Err(TextError::Font);
    fc::FcDefaultSubstitute(pattern.get());
    fc::FontSet memory(fc::FcFontSetCreate());
    if (!memory)
        return Err(TextError::Font);
    for (usize i{}; i < c.sources.len(); ++i) {
        auto &source = c.sources[i];
        if (!source->application)
            continue;
        fc::Pattern copy(fc::FcPatternDuplicate(source->data.pattern.get()));
        if (!copy ||
            !fc::FcPatternAddInteger(copy.get(), "vectext-source",
                                     static_cast<int>(i.to_primitive())) ||
            !fc::FcFontSetAdd(memory.get(), copy.get()))
            return Err(TextError::Font);
        copy.release();
    }
    fc::FcFontSet *sets[3]{memory.get()};
    int count = 1;
    const decltype(fc::FcSetSystem) kinds[]{fc::FcSetSystem, fc::FcSetApplication};
    for (auto kind : kinds) {
        auto *set = fc::FcConfigGetFonts(c.config.get(), kind);
        if (set)
            sets[count++] = set;
    }
    fc::FcResult status;
    fc::FontSet sorted(fc::FcFontSetSort(c.config.get(), sets, count, pattern.get(), fc::FcFalse,
                                         nullptr, &status));
    if (!sorted || !sorted->nfont)
        return Err(TextError::Font);
    auto match = Arc<FontconfigMatch>::make(FontconfigMatch{
        String::make(request.family), String::make(request.language), request.size, request.bold, request.italic,
        rstd::move(sorted), Arc<fc::Pattern>::make(rstd::move(pattern)),
    });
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
    FontconfigCandidates output{.match = matched.unwrap()};
    if (request.source.is_some()) {
        if (request.source->collection != c.id)
            return Err(TextError::InvalidValue);
        for (usize i{}; i < c.sources.len(); ++i) {
            auto &source = c.sources[i];
            if (source->id != request.source->source)
                continue;
            auto candidate = output.make_candidate(source->data.pattern.get(), Some(source.clone()));
            if (candidate.is_err())
                return Err(candidate.unwrap_err());
            output.explicit_source = Some(rstd::move(candidate).unwrap());
            output.explicit_index = static_cast<int>(i.to_primitive());
            break;
        }
        if (!output.explicit_source)
            return Err(TextError::InvalidValue);
    }
    return Ok(rstd::move(output));
}
#if __is_target_os(linux) && !__is_target_environment(android)
auto matched_raster_options(Collection &collection, const Candidate &candidate)
    -> Result<GlyphRasterOptions, TextError> {
    fc::Pattern rendered(fc::FcFontRenderPrepare(collection.config.get(), candidate.render_request->get(),
                                                 candidate.pattern.get()));
    if (!rendered)
        return Err(TextError::Font);
    int hint_style = fc::FC_HINT_FULL;
    fc::FcPatternGetInteger(rendered.get(), fc::FC_HINT_STYLE, 0, &hint_style);
    auto hinting = GlyphHinting::Full;
    switch (hint_style) {
    case fc::FC_HINT_NONE: hinting = GlyphHinting::None; break;
    case fc::FC_HINT_SLIGHT: hinting = GlyphHinting::Light; break;
    case fc::FC_HINT_MEDIUM: hinting = GlyphHinting::Medium; break;
    }
    fc::FcBool autohint{};
    fc::FcPatternGetBool(rendered.get(), fc::FC_AUTOHINT, 0, &autohint);
    return Ok(GlyphRasterOptions{.hinting = hinting, .autohint = autohint != fc::FcFalse});
}
#endif
auto candidate_font(Collection &c, Candidate &candidate, Scalar size, bool bold = false,
                    slice<FontVariation> variations = {}) -> Result<Arc<Font>, TextError> {
    if (candidate.font.is_some())
        return Ok(candidate.font->clone());
    Option<Arc<Source>> source;
    if (candidate.source.is_some())
        source = Some(candidate.source->clone());
    else {
        fc::FcChar8 *file{};
        int index{};
        if (fc::FcPatternGetString(candidate.pattern.get(), fc::FC_FILE, 0, &file) !=
                fc::FcResultMatch ||
            fc::FcPatternGetInteger(candidate.pattern.get(), fc::FC_INDEX, 0, &index) !=
                fc::FcResultMatch ||
            index < 0)
            return Err(TextError::Font);
        auto path = string_view(reinterpret_cast<const char *>(file));
        for (auto &weak : c.all_sources) {
            auto entry = weak.upgrade();
            if (entry && entry->revision == c.counters.revision && entry->path.as_str() == path &&
                entry->data.index == static_cast<Index>(index)) {
                source = Some(rstd::move(entry));
                break;
            }
        }
        if (source.is_none()) {
            auto pathname = rstd::path::PathBuf::from(path);
            auto opened = rstd::fs::File::open(pathname.as_path());
            if (opened.is_err())
                return Err(TextError::Font);
            auto input = rstd::move(opened).unwrap();
            auto metadata = input.metadata();
            if (metadata.is_err())
                return Err(TextError::Font);
            auto length = metadata.unwrap().len().to_primitive();
            if (length > c.limits.font_bytes - c.source_bytes())
                return Err(TextError::Limit);
            Vec<u8> bytes;
            bytes.resize(usize(length), u8());
            if (input.read_exact_at(bytes.as_mut_slice().as_mut_ref(), u64()).is_err())
                return Err(TextError::Font);
            auto loaded = add_source(c, rstd::move(bytes), static_cast<Index>(index),
                                     String::make(path), false);
            if (loaded.is_err())
                return Err(loaded.unwrap_err());
            source = Some(rstd::move(loaded).unwrap());
        }
    }
#if __is_target_os(linux) && !__is_target_environment(android)
    auto matched_options = matched_raster_options(c, candidate);
    if (matched_options.is_err())
        return Err(matched_options.unwrap_err());
    const auto raster_defaults = matched_options.unwrap();
#else
    const GlyphRasterOptions raster_defaults;
#endif
    auto loaded = c.font(source->clone(), size, bold && !platform::source_bold((*source)->data),
                         variations, raster_defaults);
    if (loaded.is_err())
        return Err(loaded.unwrap_err());
    candidate.font = Some(rstd::move(loaded).unwrap());
    return Ok(candidate.font->clone());
}

auto candidate_supports(const Candidate &candidate, Index cp) -> bool {
    return pattern_supports(candidate.pattern.get(), cp);
}
} // namespace vectext
