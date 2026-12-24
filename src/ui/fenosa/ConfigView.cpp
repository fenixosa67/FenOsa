// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/ConfigView.h"

#include "include/ui/fenosa/Dialogs.h"
#include "include/ui/fenosa/Style.h"

#include <QClipboard>
#include <QDialog>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QSyntaxHighlighter>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace Fenosa {
    namespace {
        // Works line by line, which is enough for JSON: its strings cannot go over the end of a line.
        class JsonColours final : public QSyntaxHighlighter {
        public:
            explicit JsonColours(QTextDocument *document) : QSyntaxHighlighter(document) { read(); }

            void read() {
                const auto &c = colors();
                m_name = c.accentText;
                m_text = c.good;
                m_value = c.fair;
                m_sign = c.faint;
            }

        protected:
            void highlightBlock(const QString &line) override {
                for (qsizetype at = 0; at < line.size();) {
                    const QChar first = line.at(at);
                    qsizetype end = at + 1;
                    if (first == u'"') {
                        while (end < line.size() && line.at(end) != u'"') end += line.at(end) == u'\\' ? 2 : 1;
                        end = std::min(end + 1, line.size());
                        const bool isName = QStringView(line).mid(end).trimmed().startsWith(u':');
                        paint(at, end, isName ? m_name : m_text);
                    } else if (first.isLetterOrNumber() || first == u'-') {
                        while (end < line.size() && (line.at(end).isLetterOrNumber() || QStringView(u"+-.").contains(line.at(end)))) ++end;
                        paint(at, end, m_value);
                    } else if (!first.isSpace()) {
                        paint(at, end, m_sign);
                    }
                    at = end;
                }
            }

        private:
            void paint(qsizetype from, qsizetype to, const QColor &colour) { setFormat(int(from), int(to - from), colour); }

            QColor m_name, m_text, m_value, m_sign;
        };
    }

    QPlainTextEdit *makeConfigView(const QString &name, const QString &json, QWidget *parent) {
        auto *view = new QPlainTextEdit(parent);
        view->setReadOnly(true);
        // The keyboard can still select and scroll.
        view->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        view->setLineWrapMode(QPlainTextEdit::NoWrap);
        auto font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        font.setPixelSize(13);
        view->document()->setDefaultFont(font);
        view->setAccessibleName(QObject::tr("Конфигурация %1").arg(name));
        auto *painter = new JsonColours(view->document());
        view->setPlainText(json);
        QObject::connect(Theme::instance(), &Theme::changed, painter, [painter] {
            painter->read();
            painter->rehighlight();
        });
        return view;
    }

    void showConfig(QWidget *window, const QString &server, const QList<ConfigPart> &parts) {
        auto *dialog = new QDialog(window);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(QObject::tr("Конфигурация сервера"));
        dialog->setMinimumSize(560, 420);
        auto *box = new QVBoxLayout(dialog);
        box->setContentsMargins(18, 16, 18, 16);
        box->setSpacing(10);
        auto *title = new QLabel(server, dialog);
        title->setTextFormat(Qt::PlainText);
        title->setWordWrap(true);
        box->addWidget(title);
        auto *tabs = new QTabWidget(dialog);
        for (const auto &part : parts) tabs->addTab(makeConfigView(part.name, part.json, tabs), part.name);
        box->addWidget(tabs, 1);

        auto *buttons = new QHBoxLayout;
        auto *copy = new QPushButton(QObject::tr("Копировать"), dialog);
        auto *close = new QPushButton(QObject::tr("Закрыть"), dialog);
        close->setDefault(true);
        buttons->addStretch(1);
        buttons->addWidget(copy);
        buttons->addWidget(close);
        box->addLayout(buttons);
        QObject::connect(close, &QPushButton::clicked, dialog, &QDialog::reject);
        QObject::connect(copy, &QPushButton::clicked, dialog, [copy, tabs] {
            if (const auto *view = qobject_cast<QPlainTextEdit *>(tabs->currentWidget())) QGuiApplication::clipboard()->setText(view->toPlainText());
            copy->setText(QObject::tr("Скопировано"));
            QTimer::singleShot(1500, copy, [copy] { copy->setText(QObject::tr("Копировать")); });
        });

        dressDialog(dialog);
        const auto room = dialog->screen()->availableSize();
        dialog->resize(QSize(920, 680).boundedTo(room - QSize(48, 64)));
        dialog->open();
    }
} // namespace Fenosa
