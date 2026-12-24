// FenOsa · 2026-12-22 · GPL-3.0
#include "include/ui/fenosa/Dialogs.h"
#include "include/ui/fenosa/Widgets.h"

#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace Fenosa {
    void dressDialog(QDialog *dialog) {
        dialog->setObjectName("fenosaDialog");
        dialog->setAttribute(Qt::WA_StyledBackground);
        const auto dress = [dialog] { dialog->setStyleSheet(Theme::instance()->sheet()); };
        dress();
        QObject::connect(Theme::instance(), &Theme::changed, dialog, dress);
    }

    void ask(QWidget *parent, const QString &title, const QString &text, const QString &action, bool danger, std::function<void()> agreed,
             std::function<void()> refused) {
        auto *dialog = new QDialog(parent);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(QStringLiteral("FenOsa"));
        dressDialog(dialog);
        auto *box = new QVBoxLayout(dialog);
        box->setContentsMargins(26, 24, 26, 22);
        box->setSpacing(10);
        auto *heading = makeLabel(title, "heading", dialog);
        heading->setWordWrap(true);
        box->addWidget(heading);
        auto *body = makeLabel(text, nullptr, dialog);
        body->setWordWrap(true);
        body->setMinimumWidth(380);
        body->setMinimumHeight(body->heightForWidth(420));
        box->addWidget(body);
        box->addSpacing(12);
        auto *row = new QHBoxLayout;
        row->setSpacing(10);
        auto *no = new QPushButton(QObject::tr("Отмена"), dialog);
        auto *yes = new QPushButton(action, dialog);
        yes->setObjectName(danger ? "danger" : "primary");
        // Enter on a dangerous question must not delete anything.
        (danger ? no : yes)->setDefault(true);
        (danger ? yes : no)->setAutoDefault(false);
        row->addStretch(1);
        row->addWidget(no);
        row->addWidget(yes);
        box->addLayout(row);
        QObject::connect(no, &QPushButton::clicked, dialog, &QDialog::reject);
        QObject::connect(yes, &QPushButton::clicked, dialog, &QDialog::accept);
        const QObject *owner = parent != nullptr ? static_cast<QObject *>(parent) : dialog;
        QObject::connect(dialog, &QDialog::finished, owner, [agreed = std::move(agreed), refused = std::move(refused)](int result) {
            if (result == QDialog::Accepted) agreed();
            else if (refused) refused();
        });
        dialog->setFixedWidth(472);
        dialog->open();
        (danger ? no : yes)->setFocus();
    }
} // namespace Fenosa
