// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/reading/YamlMerge.h"

#include <algorithm>

namespace {
    constexpr int deepestTemplate = 32;
    constexpr std::size_t workPerEntry = 1 << 16;
    constexpr std::size_t workPerDocument = 1 << 22;

    bool isTemplateKey(const fkyaml::node &key) {
        return key.is_string() && key.as_str() == "<<";
    }

    bool isShared(const fkyaml::node &value) {
        return value.is_anchor() || value.is_alias();
    }

    // The mappings behind "<<", most important first. Anything else there has no meaning.
    std::vector<const fkyaml::node *> mappingsOf(const fkyaml::node &templates) {
        if (templates.is_mapping()) return {&templates};
        std::vector<const fkyaml::node *> found;
        if (!templates.is_sequence()) return found;
        for (const auto &item : templates.as_seq()) {
            if (!item.is_mapping()) return {};
            found.push_back(&item);
        }
        return found;
    }
}

namespace Subscription::Reading {
    YamlMerge::YamlMerge(std::string_view document) : isUsed(document.find("<<") != std::string_view::npos) {}

    void YamlMerge::work() {
        if (++entryWork > workPerEntry || ++documentWork > workPerDocument) throw TooMuch{};
    }

    const fkyaml::node *YamlMerge::valueOf(const fkyaml::node &document, const char *key) {
        entryWork = 0;
        return document.is_mapping() ? find(document, fkyaml::node(key), 0) : nullptr;
    }

    const fkyaml::node *YamlMerge::find(const fkyaml::node &mapping, const fkyaml::node &key, int depth) {
        if (depth > deepestTemplate) throw TooMuch{};
        work();
        const auto &entries = mapping.as_map();
        if (const auto own = entries.find(key); own != entries.end()) return &own->second;
        if (!isUsed) return nullptr;
        const auto templates = entries.find(fkyaml::node("<<"));
        if (templates == entries.end()) return nullptr;
        for (const auto *source : mappingsOf(templates->second)) {
            if (const auto *value = find(*source, key, depth + 1)) return value;
        }
        return nullptr;
    }

    std::optional<fkyaml::node> YamlMerge::resolved(const fkyaml::node &entry) {
        entryWork = 0;
        if (!isUsed || !usesTemplates(entry, 0)) return std::nullopt;
        return withTemplates(entry, 0);
    }

    bool YamlMerge::usesTemplates(const fkyaml::node &value, int depth) {
        if (depth > deepestTemplate) return false;
        work();
        if (!value.is_mapping() && !value.is_sequence()) return false;
        if (!isShared(value)) return searchedForTemplates(value, depth);
        const void *place = value.is_mapping() ? static_cast<const void *>(&value.as_map()) : static_cast<const void *>(&value.as_seq());
        if (const auto answer = known.constFind(place); answer != known.constEnd()) return *answer;
        const bool answer = searchedForTemplates(value, depth);
        known.insert(place, answer);
        return answer;
    }

    bool YamlMerge::searchedForTemplates(const fkyaml::node &value, int depth) {
        if (value.is_sequence()) {
            const auto &items = value.as_seq();
            return std::any_of(items.begin(), items.end(), [&](const fkyaml::node &item) { return usesTemplates(item, depth + 1); });
        }
        const auto &entries = value.as_map();
        return std::any_of(entries.begin(), entries.end(), [&](const auto &entry) {
            return isTemplateKey(entry.first) || usesTemplates(entry.second, depth + 1);
        });
    }

    fkyaml::node YamlMerge::withTemplates(const fkyaml::node &value, int depth) {
        if (depth > deepestTemplate) throw TooMuch{};
        work();
        // The library destroys an anchored value together with a copy of the anchor, so a copy refers to it by an alias.
        if (isShared(value) && !usesTemplates(value, depth)) return value.is_anchor() ? fkyaml::node::alias_of(value) : value;
        if (value.is_sequence()) {
            auto list = fkyaml::node::sequence();
            for (const auto &item : value.as_seq()) list.as_seq().push_back(withTemplates(item, depth + 1));
            return list;
        }
        if (!value.is_mapping()) return value;
        auto mapping = fkyaml::node::mapping();
        addMissing(mapping, value, depth);
        return mapping;
    }

    // What the mapping has already goes before the source, and the source before its own templates.
    void YamlMerge::addMissing(fkyaml::node &mapping, const fkyaml::node &source, int depth) {
        const fkyaml::node *templates = nullptr;
        for (const auto &[key, value] : source.as_map()) {
            work();
            if (isTemplateKey(key)) templates = &value;
            else if (!mapping.as_map().contains(key)) mapping.as_map().emplace(withTemplates(key, depth + 1), withTemplates(value, depth + 1));
        }
        if (templates != nullptr) addTemplates(mapping, *templates, depth + 1);
    }

    void YamlMerge::addTemplates(fkyaml::node &mapping, const fkyaml::node &templates, int depth) {
        if (depth > deepestTemplate) throw TooMuch{};
        for (const auto *source : mappingsOf(templates)) addMissing(mapping, *source, depth);
    }
}
