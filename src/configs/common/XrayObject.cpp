// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/XrayObject.h"

#include <QJsonArray>

namespace Configs {
    using namespace Qt::StringLiterals;

    QString XrayLower(const QString &text) {
        auto lower = text;
        for (auto &letter : lower) {
            const auto code = letter.unicode();
            if (code >= u'A' && code <= u'Z') letter = QChar(code + 32);
            else if (code == 0x0130) letter = u'i';
            else if (code == 0x212A) letter = u'k';
        }
        return lower;
    }

    QStringList XrayKeys(const QJsonObject &object, const QString &name) {
        auto keys = object.keys();
        keys.removeIf([&](const QString &key) { return key.compare(name, Qt::CaseInsensitive) != 0; });
        return keys;
    }

    bool RemoveXrayKeys(QJsonObject &object, const QString &name) {
        const auto keys = XrayKeys(object, name);
        for (const auto &key : keys) object.remove(key);
        return !keys.isEmpty();
    }

    bool EditXrayObjects(QJsonObject &in, const QString &name, const XrayEdit &edit, const QString &at) {
        bool isChanged = false;
        for (const auto &key : XrayKeys(in, name)) {
            const auto value = in.value(key);
            auto object = value.toObject();
            if (!value.isObject() || !edit(object, at + key + u'.')) continue;
            in.insert(key, object);
            isChanged = true;
        }
        return isChanged;
    }

    bool EditXrayItems(QJsonObject &in, const QString &name, const XrayEdit &edit, const QString &at) {
        bool isChanged = false;
        for (const auto &key : XrayKeys(in, name)) {
            auto items = in.value(key).toArray();
            bool isListChanged = false;
            for (qsizetype i = 0; i < items.size(); ++i) {
                const auto value = items.at(i);
                auto item = value.toObject();
                if (!value.isObject() || !edit(item, u"%1%2[%3]."_s.arg(at, key).arg(i))) continue;
                items[i] = item;
                isListChanged = true;
            }
            if (isListChanged) in.insert(key, items);
            isChanged |= isListChanged;
        }
        return isChanged;
    }

    XrayObject::XrayObject(QList<QJsonObject> &spellings) {
        for (auto &spelling : spellings) pieces.append(Piece{&spelling, {}});
    }

    QList<XrayObject::Place> XrayObject::places(const QString &name) const {
        QList<Place> found;
        for (const auto &piece : pieces) {
            for (const auto &key : XrayKeys(*piece.object, name)) found.append({piece, key});
        }
        return found;
    }

    QJsonValue XrayObject::last(const QString &name, bool isPointer, QString *at) const {
        QJsonValue result(QJsonValue::Undefined);
        for (const auto &[piece, key] : places(name)) {
            const auto value = piece.object->value(key);
            if (value.isNull() && !isPointer) continue;
            result = value;
            if (at != nullptr) *at = piece.at + key;
        }
        return result;
    }

    bool XrayObject::has(const QString &name) const {
        return !places(name).isEmpty();
    }

    void XrayObject::work(const QList<Place> &places, const Work &work) {
        QList<QJsonObject> objects;
        for (const auto &place : places) objects << place.piece.object->value(place.key).toObject();
        XrayObject inner;
        for (qsizetype i = 0; i < places.size(); ++i) inner.pieces.append({&objects[i], places[i].piece.at + places[i].key + u'.'});
        work(inner);
        for (qsizetype i = 0; i < places.size(); ++i) places[i].piece.object->insert(places[i].key, objects[i]);
    }

    bool XrayObject::inside(const QString &name, const Work &work, bool create) {
        auto found = places(name);
        const auto valueAt = [](const Place &place) { return place.piece.object->value(place.key); };
        qsizetype undone = 0;
        for (qsizetype i = 0; i < found.size(); ++i) {
            if (valueAt(found[i]).isNull()) undone = i + 1;
        }
        for (qsizetype i = 0; i < undone; ++i) found[i].piece.object->remove(found[i].key);
        found.remove(0, undone);
        // Xray refuses the configuration for anything else.
        found.removeIf([&](const Place &place) { return !valueAt(place).isObject(); });
        if (found.isEmpty()) {
            if (!create) return false;
            found.append({pieces.last(), name});
        }
        XrayObject::work(found, work);
        return true;
    }

    void XrayObject::insideLast(const QString &name, const Work &work) {
        const auto found = places(name);
        if (!found.isEmpty() && found.last().piece.object->value(found.last().key).isObject()) XrayObject::work({found.last()}, work);
    }

    void XrayObject::set(const QString &name, const QJsonValue &value) {
        for (const auto &piece : pieces) RemoveXrayKeys(*piece.object, name);
        pieces.last().object->insert(name, value);
    }

    QList<QJsonObject> XrayObject::spellings() const {
        QList<QJsonObject> all;
        for (const auto &piece : pieces) all << *piece.object;
        return all;
    }

    QJsonValue XrayPointer(const QJsonObject &object, const QString &name) {
        auto copy = object;
        return XrayObject(copy).pointer(name);
    }

    QJsonValue XrayPlain(const QJsonObject &object, const QString &name) {
        auto copy = object;
        return XrayObject(copy).plain(name);
    }
}
