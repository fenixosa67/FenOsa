// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// The values of a Clash (mihomo) proxy entry. YAML lets a provider write anything under any key, so a value of the wrong kind
// is remembered with the field instead of refusing the entry, and is reported when a protocol first reads that field: what
// the protocol does not use stays silent.
namespace clash {
    enum class Wanted { TrueOrFalse, WholeNumber, Text };

    // What the document holds in place of a readable value.
    struct Fault {
        std::string key; // as the document spells it
        std::string text;
        Wanted wanted = Wanted::Text;
    };

    // The faults of one field, shared by the copies of the field, so that they are told once.
    class Faults {
    public:
        explicit Faults(std::vector<Fault> found) : list(std::move(found)) {}
        // Does nothing outside an import (no Configs::ParseDiag scope).
        void tell();

    private:
        std::vector<Fault> list;
        bool told = false;
    };

    template <typename T>
    class Value {
    public:
        Value() = default;
        Value(T start) : held(std::move(start)) {}
        Value(T readable, std::vector<Fault> found)
            : held(std::move(readable)), faults(found.empty() ? nullptr : std::make_shared<Faults>(std::move(found))) {}

        const T &get() const {
            if (faults) faults->tell();
            return held;
        }
        operator const T &() const { return get(); }
        // Without telling anything.
        bool isFaulty() const { return faults != nullptr; }

    private:
        T held{};
        std::shared_ptr<Faults> faults;
    };

    using Flag = Value<bool>;
    using Number = Value<int>;

    // A list or a table of texts reads like the container inside it.
    template <typename Container>
    class Values : public Value<Container> {
    public:
        using Value<Container>::Value;

        auto begin() const { return this->get().begin(); }
        auto end() const { return this->get().end(); }
        bool empty() const { return this->get().empty(); }
        std::size_t size() const { return this->get().size(); }
        const auto &front() const { return this->get().front(); }
        const auto &operator[](std::size_t index) const { return this->get()[index]; }
        template <typename Key> auto find(const Key &key) const { return this->get().find(key); }
        template <typename Key> bool contains(const Key &key) const { return this->get().contains(key); }
        template <typename Key> const auto &at(const Key &key) const { return this->get().at(key); }
    };

    using Texts = Values<std::vector<std::string>>;
    using TextTable = Values<std::map<std::string, std::string>>;
    using TextListTable = Values<std::map<std::string, std::vector<std::string>>>;

    // WireGuard's reserved bytes: a list of numbers, or base64 as mihomo reads a string. What is neither is kept as text.
    struct Reserved {
        std::vector<int> value;
        std::string text;
    };
} // namespace clash
