// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "3rdparty/fkYAML/node.hpp"

#include <QHash>

#include <optional>
#include <string_view>

// Clash configs often take common settings from a template by "<<: *template". The YAML library leaves such keys as they are;
// this puts the settings in their place, as mihomo does.
namespace Subscription::Reading {
    class YamlMerge {
    public:
        // Thrown when a document would take too much work: a few lines of YAML can stand for millions of values.
        struct TooMuch {};

        explicit YamlMerge(std::string_view document);

        // The value of a key of the document itself, from a template if need be. Null when there is none.
        const fkyaml::node *valueOf(const fkyaml::node &document, const char *key);

        // The entry with its templates in place; nothing when it uses none and can be read as it is.
        std::optional<fkyaml::node> resolved(const fkyaml::node &entry);

    private:
        const bool isUsed;
        std::size_t entryWork = 0;
        std::size_t documentWork = 0;
        // Of the values that several entries share. Each is searched once.
        QHash<const void *, bool> known;

        void work();
        const fkyaml::node *find(const fkyaml::node &mapping, const fkyaml::node &key, int depth);
        bool usesTemplates(const fkyaml::node &value, int depth);
        bool searchedForTemplates(const fkyaml::node &value, int depth);
        fkyaml::node withTemplates(const fkyaml::node &value, int depth);
        void addMissing(fkyaml::node &mapping, const fkyaml::node &source, int depth);
        void addTemplates(fkyaml::node &mapping, const fkyaml::node &templates, int depth);
    };
}
