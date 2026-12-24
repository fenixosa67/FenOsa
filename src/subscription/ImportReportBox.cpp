// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/ImportReport.h"

#include "include/base/App.h"
#include "include/base/Dialogs.h"
#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/validation/ValidationText.h"

#include <QCoreApplication>
#include <QHash>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>

namespace Subscription {
    namespace {
        // Marks the report's own buttons: the one that unfolds the details has the same role.
        constexpr auto reportButton = "importReportAction";

        QMessageBox *openReportBox(const QString &title) {
            // Not a child of the active window: that may be a dialog about to close.
            QWidget *parent = mainwindow != nullptr && mainwindow->isVisible() ? mainwindow : nullptr;
            auto *box = new QMessageBox(QMessageBox::NoIcon, title, QString(), QMessageBox::Ok, parent);
            // Server names come from outside and must not be read as HTML.
            box->setTextFormat(Qt::PlainText);
            // Without this Esc and the window's cross do nothing once the report has its own buttons.
            box->setEscapeButton(QMessageBox::Ok);
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->setWindowModality(Qt::NonModal);
            return box;
        }

        void fillReportBox(QMessageBox *box, const ImportReport &report) {
            const auto details = report.details();
            auto text = report.summary();
            if (!details.isEmpty()) text += QStringLiteral("\n\n") + ValidationText::tr("See the details below.");
            box->setText(text);
            box->setIcon(report.imported() > 0 && !report.hasErrors() ? QMessageBox::Information : QMessageBox::Warning);
            box->setDetailedText(details);

            for (auto *button : box->buttons()) {
                if (!button->property(reportButton).toBool()) continue;
                box->removeButton(button);
                button->deleteLater();
            }
            for (const auto &action : report.actions()) {
                auto *button = box->addButton(action.label, QMessageBox::ActionRole);
                button->setProperty(reportButton, true);
                // The action may outlive the box, which closes on the click.
                QObject::connect(button, &QAbstractButton::clicked, qApp, action.run);
            }
        }
    }

    void ShowImportReport(const QString &title, const ImportReport &report) {
        if (!IsGuiApp()) {
            QStringList text{title, report.summary()};
            if (const auto details = report.details(); !details.isEmpty()) text << details;
            LogForUser(text.join(QLatin1Char('\n')));
            return;
        }
        // Always queued, so the caller never waits for the window.
        QMetaObject::invokeMethod(qApp, [title, report] {
            static QHash<QString, QPointer<QMessageBox>> open;
            auto &box = open[title];
            const bool isNew = box.isNull();
            if (isNew) box = openReportBox(title);
            fillReportBox(box, report);
            if (isNew) box->show();
            else box->raise();
        }, Qt::QueuedConnection);
    }
}
