// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/extracore.h"

#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // The core splits the arguments like a shell: every quote has to be closed, and a backslash needs a character after it.
        // A comment runs from a # between two arguments to the end of the line.
        QString programArgumentsProblem(const QString &text) {
            QChar quote;
            bool isEscaped = false, isInWord = false, isComment = false;
            for (const auto c : text) {
                if (isComment) {
                    isComment = c != u'\n';
                } else if (isEscaped) {
                    isEscaped = false;
                } else if (!quote.isNull()) {
                    if (c == quote) quote = {};
                    else isEscaped = c == u'\\' && quote == u'"';
                } else if (c.isSpace()) {
                    isInWord = false;
                } else {
                    isComment = c == u'#' && !isInWord;
                    isInWord = !isComment;
                    isEscaped = c == u'\\';
                    if (c == u'"' || c == u'\'') quote = c;
                }
            }
            if (!quote.isNull()) return ValidationText::tr("A quote is not closed; end it with the same quote mark.");
            return isEscaped ? ValidationText::tr("The arguments end with a backslash; remove it or add the character it escapes.") : QString();
        }
    }

    bool extracore::readSaved(const QJsonObject &object) {
        if (object.isEmpty()) return false;
        name = object.value("name"_L1).toString(name);
        socksAddress = object.value("socks_address"_L1).toString(socksAddress);
        socksPort = object.value("socks_port"_L1).toInt(socksPort);
        extraCorePath = object.value("extra_core_path"_L1).toString();
        extraCoreArgs = object.value("extra_core_args"_L1).toString();
        extraCoreConf = object.value("extra_core_conf"_L1).toString();
        noLogs = object.value("no_logs"_L1).toBool();
        return true;
    }

    QJsonObject extracore::saved() const {
        return {
            {u"type"_s, u"extracore"_s},
            {u"name"_s, name},
            {u"socks_address"_s, socksAddress},
            {u"socks_port"_s, socksPort},
            {u"extra_core_path"_s, extraCorePath},
            {u"extra_core_args"_s, extraCoreArgs},
            {u"extra_core_conf"_s, extraCoreConf},
            {u"no_logs"_s, noLogs},
        };
    }

    BuildResult extracore::build() const {
        return {{{u"type"_s, u"socks"_s}, {u"server"_s, socksAddress}, {u"server_port"_s, socksPort}}, {}};
    }

    QString extracore::typeName() const {
        return QObject::tr("Extra Core");
    }

    void extracore::check(Validation::Issues &into) const {
        const auto report = [&into](const QString &field, const QString &message, const QString &value = {}) {
            if (!message.isEmpty()) into.append({Validation::Severity::Error, field, message, value});
        };
        Server::check(into);
        const auto port = QString::number(socksPort);
        report(u"socks_address"_s, Validation::Host(socksAddress), socksAddress);
        report(u"socks_port"_s, Validation::Port(port), port);
        report(u"extra_core_path"_s, Validation::Required(extraCorePath));
        report(u"extra_core_args"_s, programArgumentsProblem(extraCoreArgs));
        if (!extraCoreConf.trimmed().isEmpty() && !extraCoreArgs.contains("%s"_L1)) {
            report(u"extra_core_conf"_s, ValidationText::tr("Add %s to the arguments where the config file path goes; without it the config is not used."));
        }
    }
} // namespace Configs
