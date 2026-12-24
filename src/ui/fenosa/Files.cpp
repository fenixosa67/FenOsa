// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Files.h"

#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>

namespace Fenosa {
    namespace {
        // The program draws its own message boxes, and the switch for that covers these dialogs too. It is looked at only until
        // the dialog is up.
        class SystemDialogs final {
        public:
            SystemDialogs() : m_were(QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs)) {
                QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, false);
            }
            ~SystemDialogs() { QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, m_were); }
            Q_DISABLE_COPY_MOVE(SystemDialogs)

        private:
            bool m_were;
        };
    }

    void chooseFiles(QWidget *parent, const QString &title, const QString &kinds, bool several,
                     std::function<void(const QStringList &files)> chosen, const QString &folder) {
        const SystemDialogs own;
        auto *dialog = new QFileDialog(parent, title, folder, kinds);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setFileMode(several ? QFileDialog::ExistingFiles : QFileDialog::ExistingFile);
        QObject::connect(dialog, &QFileDialog::filesSelected, dialog, [chosen = std::move(chosen)](const QStringList &files) {
            if (!files.isEmpty()) chosen(files);
        });
        dialog->open();
    }

    void chooseNewFile(QWidget *parent, const QString &title, const QString &kinds, const QString &suggested,
                       std::function<void(const QString &file)> chosen) {
        const SystemDialogs own;
        auto *dialog = new QFileDialog(parent, title, QFileInfo(suggested).path(), kinds);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setAcceptMode(QFileDialog::AcceptSave);
        dialog->setFileMode(QFileDialog::AnyFile);
        dialog->selectFile(QFileInfo(suggested).fileName());
        dialog->setDefaultSuffix(QFileInfo(suggested).suffix());
        QObject::connect(dialog, &QFileDialog::fileSelected, dialog, [chosen = std::move(chosen)](const QString &file) {
            if (!file.isEmpty()) chosen(file);
        });
        dialog->open();
    }
} // namespace Fenosa
