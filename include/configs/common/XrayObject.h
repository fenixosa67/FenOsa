// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

// Xray reads its configuration the way Go does: a key counts in any case, and when an object has several spellings of it, they are
// merged in the order in which they stand. What is changed in a foreign configuration has to be changed in all of them.
namespace Configs {
    // Lower case as in Go, for comparing with ASCII names: Qt makes two characters of U+0130, Go an 'i'.
    QString XrayLower(const QString &text);

    // The keys of the object that Xray takes for this name.
    QStringList XrayKeys(const QJsonObject &object, const QString &name);
    bool RemoveXrayKeys(QJsonObject &object, const QString &name);

    // Runs over the objects under every spelling of the name, or over the objects in the lists there. `at` is the path for
    // remarks, empty or with a dot at the end. True when one of them was changed, which `edit` tells.
    using XrayEdit = std::function<bool(QJsonObject &object, const QString &at)>;
    bool EditXrayObjects(QJsonObject &in, const QString &name, const XrayEdit &edit, const QString &at = {});
    bool EditXrayItems(QJsonObject &in, const QString &name, const XrayEdit &edit, const QString &at = {});

    // One object of Xray, which may be spread over several spellings.
    class XrayObject {
    public:
        explicit XrayObject(QJsonObject &whole, const QString &at = {}) : pieces{{&whole, at}} {}
        explicit XrayObject(QList<QJsonObject> &spellings);

        // The value that counts, and its path. A null undoes what stood before it where Go has a pointer, a list or raw JSON
        // (`pointer`), and does nothing where it has a plain text, number or switch (`plain`).
        [[nodiscard]] QJsonValue pointer(const QString &name, QString *at = nullptr) const { return last(name, true, at); }
        [[nodiscard]] QJsonValue plain(const QString &name, QString *at = nullptr) const { return last(name, false, at); }
        [[nodiscard]] bool has(const QString &name) const;

        // Works on the object under this name; what a null has undone goes first. False when there is none and none was asked for.
        using Work = std::function<void(XrayObject &)>;
        bool inside(const QString &name, const Work &work, bool create = false);
        // For what Go keeps as raw JSON: there the last spelling replaces all others.
        void insideLast(const QString &name, const Work &work);

        // Leaves a single spelling.
        void set(const QString &name, const QJsonValue &value);

        // The path of the last spelling, and all of them.
        [[nodiscard]] const QString &path() const { return pieces.last().at; }
        [[nodiscard]] QList<QJsonObject> spellings() const;

    private:
        struct Piece {
            QJsonObject *object;
            QString at;
        };
        struct Place {
            Piece piece;
            QString key;
        };

        XrayObject() = default;
        [[nodiscard]] QJsonValue last(const QString &name, bool isPointer, QString *at) const;
        [[nodiscard]] QList<Place> places(const QString &name) const;
        static void work(const QList<Place> &places, const Work &work);

        QList<Piece> pieces;
    };

    // The same for an object that is only read.
    QJsonValue XrayPointer(const QJsonObject &object, const QString &name);
    QJsonValue XrayPlain(const QJsonObject &object, const QString &name);

    inline bool IsNothing(const QJsonValue &value) { return value.isUndefined() || value.isNull(); }
}
