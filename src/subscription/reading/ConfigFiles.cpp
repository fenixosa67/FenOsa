// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/reading/Importers.h"

#include "include/configs/outbounds/openconnect.h"
#include "include/configs/outbounds/openvpn.h"
#include "include/configs/outbounds/wireguard.h"
#include "include/configs/files/VpnFiles.h"
#include "include/database/ProfilesRepo.h"
#include "include/subscription/DocumentText.h"
#include "include/subscription/reading/Labels.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace Subscription::Reading {
namespace {
    // "# Peer 1" or "# ----" says nothing about the server, "# Amsterdam" does.
    bool isTelling(const QString &comment) {
        static const QSet<QString> commonWords{"client", "config", "configuration", "interface", "peer", "server", "wg", "wireguard"};
        static const QRegularExpression gaps(QStringLiteral(R"([\s_\-.:]+)"), QRegularExpression::UseUnicodePropertiesOption);
        const auto isLetterOrNumber = [](QChar c) { return c.isLetterOrNumber(); };
        if (std::none_of(comment.begin(), comment.end(), isLetterOrNumber)) return false;
        const auto words = comment.toLower().split(gaps, Qt::SkipEmptyParts);
        return std::any_of(words.begin(), words.end(), [](const QString &word) {
            const auto end = std::find_if_not(word.rbegin(), word.rend(), [](QChar c) { return c.isDigit(); });
            const auto letters = word.left(word.size() - (end - word.rbegin()));
            return !letters.isEmpty() && !commonWords.contains(letters);
        });
    }

    // WireGuard files have no field for a name, so people write it into a comment: "# Name = …" anywhere,
    // or on the line right above [Peer].
    QString nameInComments(std::string_view text) {
        static const QRegularExpression marks(QStringLiteral(R"(^[#;\s]+)"), QRegularExpression::UseUnicodePropertiesOption);
        static const QRegularExpression named(QStringLiteral(R"(^(?:name|remarks?)\s*[:=]\s*(.+)$)"), QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression option(QStringLiteral(R"(^\w+\s*=)"));
        QString nameOfPeer;
        QString lineAbove;
        Text::Lines lines(text);
        while (const auto raw = lines.next()) {
            const auto line = Text::trimmed(*raw);
            if (line.empty() || (line.front() != '#' && line.front() != ';')) {
                // With several peers the last one counts, as for the address.
                if (Text::startsWith(line, "[peer]")) nameOfPeer = lineAbove;
                lineAbove.clear();
                continue;
            }
            const auto comment = AsText(line).remove(marks).trimmed();
            if (const auto found = named.match(comment); found.hasMatch()) {
                if (const auto name = found.captured(1).trimmed(); !name.isEmpty()) return name;
            }
            lineAbove = !option.match(comment).hasMatch() && isTelling(comment) ? comment : QString();
        }
        return nameOfPeer;
    }

    Validation::Issues missingKeys(const Configs::wireguard &server) {
        Validation::Issues issues;
        if (server.private_key.trimmed().isEmpty()) {
            issues << ErrorNote(QCoreApplication::translate("Validation", "The [Interface] section has no PrivateKey."), QStringLiteral("PrivateKey"));
        }
        if (server.peer.public_key.trimmed().isEmpty()) {
            issues << ErrorNote(QCoreApplication::translate("Validation", "The [Peer] section has no PublicKey."), QStringLiteral("PublicKey"));
        }
        return issues;
    }

    // Reads a file by a reader that writes its remarks into a list. After a failure the last of them is the reason.
    bool readFile(Validation::Issues &issues, const std::function<bool(QStringList &)> &read) {
        QStringList remarks;
        const bool done = ReadNoting(issues, [&] { return read(remarks); });
        for (const auto &remark : std::as_const(remarks)) issues << WarningNote(remark);
        if (!done && !remarks.isEmpty()) issues.last().severity = Validation::Severity::Error;
        return done;
    }

    QString openConnectKind() {
        return QCoreApplication::translate("Validation", "OpenConnect profile");
    }
}

    void ImportWireGuard(std::string_view text, const QString &name, Collector &collector) {
        Candidate candidate{Configs::ProfilesRepo::NewProfile(QStringLiteral("wireguard"))};
        auto &server = *candidate.server->Wireguard();
        candidate.isReadable = ReadNoting(candidate.issues, [&] { return server.readFile(AsText(text)); });
        QString shown = name;
        if (candidate.isReadable) {
            NameServer(*candidate.server, name.trimmed().isEmpty() ? nameInComments(text) : name);
            shown = server.name;
        } else if (!Validation::HasError(candidate.issues)) {
            candidate.issues << missingKeys(server);
        }
        collector.add(std::move(candidate), [&] { return FileLabel(QCoreApplication::translate("Validation", "WireGuard config"), shown); });
    }

    void ImportOpenVpn(std::string_view text, const QString &name, Collector &collector) {
        Candidate candidate{Configs::ProfilesRepo::NewProfile(QStringLiteral("openvpn"))};
        const auto server = candidate.server;
        // Before reading: a name inside the file replaces it, the address of the server does not.
        server->outbound->name = name;
        candidate.isReadable = readFile(candidate.issues, [&](QStringList &remarks) {
            return Configs::ParseOvpnConfig(AsText(text), *server->OpenVPN(), &remarks);
        });
        collector.add(std::move(candidate), [&] { return FileLabel(QCoreApplication::translate("Validation", "OpenVPN config"), server->outbound->name); });
    }

    void ImportOpenConnect(std::string_view text, const QString &name, Collector &collector) {
        Candidate candidate{Configs::ProfilesRepo::NewProfile(QStringLiteral("openconnect"))};
        const auto server = candidate.server;
        server->outbound->name = name;
        candidate.isReadable = readFile(candidate.issues, [&](QStringList &remarks) {
            return Configs::ParseOpenConnectProfile(AsText(text), *server->OpenConnect(), &remarks);
        });
        collector.add(std::move(candidate), [&] { return FileLabel(openConnectKind(), server->outbound->name); });
    }

    void ImportAnyConnectXml(std::string_view text, Collector &collector) {
        QList<std::shared_ptr<Configs::openconnect>> hosts;
        Validation::Issues issues;
        const bool isReadable = readFile(issues, [&](QStringList &remarks) { return Configs::ParseAnyConnectXml(AsText(text), hosts, &remarks); });
        if (!isReadable && !Validation::HasError(issues)) issues << ErrorNote(QCoreApplication::translate("Validation", "Could not be parsed."));
        if (!issues.isEmpty()) collector.remark(openConnectKind(), std::move(issues));
        if (!isReadable) return;
        for (const auto &host : std::as_const(hosts)) {
            Candidate candidate{Configs::ProfilesRepo::NewProfile(QStringLiteral("openconnect"))};
            candidate.server->outbound = host;
            collector.add(std::move(candidate), [&] { return FileLabel(openConnectKind(), host->name); });
        }
    }
}
