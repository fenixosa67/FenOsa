// FenOsa · 2026-12-22 · GPL-3.0
#include "include/startup/Languages.h"

#include <QCoreApplication>
#include <QTranslator>

namespace Fenosa {
    namespace {
        // Texts of Qt itself: buttons of its dialogs, menus of its text fields. We ship no translation files of Qt, so ours hold
        // these too, and lupdate finds them here. QT_LAYOUT_DIRECTION turns the windows right to left.
        [[maybe_unused]] constexpr const char *kTextsOfQt[] = {
            QT_TRANSLATE_NOOP("QGuiApplication", "QT_LAYOUT_DIRECTION"),
            QT_TRANSLATE_NOOP("QPlatformTheme", "OK"), QT_TRANSLATE_NOOP("QPlatformTheme", "Save"),
            QT_TRANSLATE_NOOP("QPlatformTheme", "Save All"), QT_TRANSLATE_NOOP("QPlatformTheme", "Open"),
            QT_TRANSLATE_NOOP("QPlatformTheme", "&Yes"), QT_TRANSLATE_NOOP("QPlatformTheme", "Yes to &All"),
            QT_TRANSLATE_NOOP("QPlatformTheme", "&No"), QT_TRANSLATE_NOOP("QPlatformTheme", "N&o to All"),
            QT_TRANSLATE_NOOP("QPlatformTheme", "Abort"), QT_TRANSLATE_NOOP("QPlatformTheme", "Retry"),
            QT_TRANSLATE_NOOP("QPlatformTheme", "Ignore"), QT_TRANSLATE_NOOP("QPlatformTheme", "Close"),
            QT_TRANSLATE_NOOP("QPlatformTheme", "Cancel"), QT_TRANSLATE_NOOP("QPlatformTheme", "Discard"),
            QT_TRANSLATE_NOOP("QPlatformTheme", "Help"), QT_TRANSLATE_NOOP("QPlatformTheme", "Apply"),
            QT_TRANSLATE_NOOP("QPlatformTheme", "Reset"), QT_TRANSLATE_NOOP("QPlatformTheme", "Restore Defaults"),
            QT_TRANSLATE_NOOP("QGnomeTheme", "&OK"), QT_TRANSLATE_NOOP("QGnomeTheme", "&Save"),
            QT_TRANSLATE_NOOP("QGnomeTheme", "&Cancel"), QT_TRANSLATE_NOOP("QGnomeTheme", "&Close"),
            QT_TRANSLATE_NOOP("QGnomeTheme", "Close without Saving"),
            QT_TRANSLATE_NOOP("QWidgetTextControl", "&Undo"), QT_TRANSLATE_NOOP("QWidgetTextControl", "&Redo"),
            QT_TRANSLATE_NOOP("QWidgetTextControl", "Cu&t"), QT_TRANSLATE_NOOP("QWidgetTextControl", "&Copy"),
            QT_TRANSLATE_NOOP("QWidgetTextControl", "Copy &Link Location"), QT_TRANSLATE_NOOP("QWidgetTextControl", "&Paste"),
            QT_TRANSLATE_NOOP("QWidgetTextControl", "Delete"), QT_TRANSLATE_NOOP("QWidgetTextControl", "Select All"),
            QT_TRANSLATE_NOOP("QLineEdit", "&Undo"), QT_TRANSLATE_NOOP("QLineEdit", "&Redo"),
            QT_TRANSLATE_NOOP("QLineEdit", "Cu&t"), QT_TRANSLATE_NOOP("QLineEdit", "&Copy"),
            QT_TRANSLATE_NOOP("QLineEdit", "&Paste"), QT_TRANSLATE_NOOP("QLineEdit", "Delete"),
            QT_TRANSLATE_NOOP("QLineEdit", "Select All"),
            QT_TRANSLATE_NOOP("QKeySequenceEdit", "Press shortcut"), QT_TRANSLATE_NOOP("QKeySequenceEdit", "%1, ..."),
            QT_TRANSLATE_NOOP("QAbstractSpinBox", "&Select All"), QT_TRANSLATE_NOOP("QAbstractSpinBox", "&Step up"),
            QT_TRANSLATE_NOOP("QAbstractSpinBox", "Step &down"),
            QT_TRANSLATE_NOOP("QScrollBar", "Scroll here"), QT_TRANSLATE_NOOP("QScrollBar", "Left edge"),
            QT_TRANSLATE_NOOP("QScrollBar", "Top"), QT_TRANSLATE_NOOP("QScrollBar", "Right edge"),
            QT_TRANSLATE_NOOP("QScrollBar", "Bottom"), QT_TRANSLATE_NOOP("QScrollBar", "Page left"),
            QT_TRANSLATE_NOOP("QScrollBar", "Page up"), QT_TRANSLATE_NOOP("QScrollBar", "Page right"),
            QT_TRANSLATE_NOOP("QScrollBar", "Page down"), QT_TRANSLATE_NOOP("QScrollBar", "Scroll left"),
            QT_TRANSLATE_NOOP("QScrollBar", "Scroll up"), QT_TRANSLATE_NOOP("QScrollBar", "Scroll right"),
            QT_TRANSLATE_NOOP("QScrollBar", "Scroll down"),
        };

        QString g_translation;
    } // namespace

    QString translationFor(Language choice, const QLocale &system) {
        if (choice == Language::English) return {};
        // By language, whatever the country: Russian in Kazakhstan is still Russian.
        const bool russian = choice == Language::Russian || system.language() == QLocale::Russian;
        return russian ? QStringLiteral("ru_RU") : QString();
    }

    void useLanguage(Language choice) {
        const auto system = QLocale::system();
        g_translation = translationFor(choice, system);
        // Following the system means its formats too, even where its language has no translation here.
        QLocale::setDefault(choice == Language::System ? QLocale(system.name()) : QLocale(g_translation));

        static QTranslator *current = nullptr;
        delete current;
        current = nullptr;
        if (g_translation.isEmpty()) return;
        auto *translator = new QTranslator(QCoreApplication::instance());
        const QString file = g_translation + QStringLiteral(".qm");
        if (translator->load(QCoreApplication::applicationDirPath() + QStringLiteral("/translations/") + file) ||
            translator->load(QStringLiteral(":/translations/") + file)) {
            QCoreApplication::installTranslator(translator);
            current = translator;
        } else {
            delete translator;
        }
    }
} // namespace Fenosa
