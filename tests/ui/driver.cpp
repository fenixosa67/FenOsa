// FenOsa · 2026-12-22 · GPL-3.0
// Test driver: a Qt "generic" plugin that lets tests/ui/*.py press buttons and read widgets of the real, unmodified program.
// Loaded only when a test sets QT_QPA_GENERIC_PLUGINS=fenosadriver:<port>; it is not part of the shipped program.
// Protocol: one JSON object per line over a TCP connection the plugin opens to 127.0.0.1:<port>.
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QApplication>
#include <QContextMenuEvent>
#include <QElapsedTimer>
#include <QGenericPlugin>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QScrollBar>
#include <QTcpSocket>
#include <QTextEdit>
#include <QTimer>
#include <QtTest/QTest>

namespace {
    QString widgetText(const QWidget *w) {
        if (auto *edit = qobject_cast<const QPlainTextEdit *>(w)) return edit->toPlainText();
        if (auto *edit = qobject_cast<const QTextEdit *>(w)) return edit->toPlainText();
        if (const QVariant text = w->property("text"); text.isValid()) return text.toString();
        return w->isWindow() ? w->windowTitle() : QString();
    }

    // A label or a button that shows less than its whole text.
    bool cutOff(const QWidget *w) {
        if (auto *label = qobject_cast<const QLabel *>(w)) {
            if (label->text().isEmpty()) return false;
            if (label->wordWrap()) return label->height() < label->heightForWidth(label->width());
            return label->width() < label->minimumSizeHint().width() || label->height() < label->minimumSizeHint().height();
        }
        auto *button = qobject_cast<const QAbstractButton *>(w);
        return button != nullptr && !button->text().isEmpty() && button->width() < button->minimumSizeHint().width();
    }

    QJsonObject describe(const QWidget *w) {
        QJsonObject out{{"class", w->metaObject()->className()}, {"name", w->objectName()}, {"text", widgetText(w)},
                        {"a11y", w->accessibleName()}, {"about", w->accessibleDescription()}, {"visible", w->isVisible()}, {"enabled", w->isEnabled()},
                        {"window", w->window()->windowTitle()}, {"windowClass", w->window()->metaObject()->className()}};
        const QPoint at = w->mapTo(w->window(), QPoint());
        out["geometry"] = QJsonArray{at.x(), at.y(), w->width(), w->height()};
        out["cut"] = cutOff(w);
        if (auto *button = qobject_cast<const QAbstractButton *>(w); button && button->isCheckable()) out["checked"] = button->isChecked();
        return out;
    }

    // Keys: name, cls, text, a11y (exact), has (part of the text or accessible name), window (its title), hidden (true = any), n.
    QList<QWidget *> select(const QJsonObject &sel) {
        QWidgetList roots;
        if (auto *modal = QApplication::activeModalWidget()) roots << modal;
        for (auto *w : QApplication::topLevelWidgets())
            if (!roots.contains(w)) roots << w;
        QList<QWidget *> found;
        const auto fits = [&sel](const QWidget *w) {
            if (!sel["hidden"].toBool() && !w->isVisible()) return false;
            if (sel.contains("name") && w->objectName() != sel["name"].toString()) return false;
            if (sel.contains("cls") && !w->inherits(sel["cls"].toString().toUtf8().constData())) return false;
            if (sel.contains("a11y") && w->accessibleName() != sel["a11y"].toString()) return false;
            if (sel.contains("text") && widgetText(w) != sel["text"].toString()) return false;
            if (sel.contains("window") && w->window()->windowTitle() != sel["window"].toString()) return false;
            if (sel.contains("in") && !w->window()->inherits(sel["in"].toString().toUtf8().constData())) return false;
            if (sel.contains("has")) {
                const QString part = sel["has"].toString();
                if (!widgetText(w).contains(part, Qt::CaseInsensitive) && !w->accessibleName().contains(part, Qt::CaseInsensitive)) return false;
            }
            return true;
        };
        for (auto *root : roots) {
            if (fits(root) && !found.contains(root)) found << root;
            for (auto *w : root->findChildren<QWidget *>())
                if (fits(w) && !found.contains(w)) found << w;
        }
        if (sel.contains("n")) {
            const int n = sel["n"].toInt();
            return n < found.size() ? QList<QWidget *>{found[n]} : QList<QWidget *>{};
        }
        return found;
    }

    QJsonValue toJson(const QVariant &value) {
        const auto json = QJsonValue::fromVariant(value);
        return json.isNull() && value.isValid() && value.canConvert<QString>() ? QJsonValue(value.toString()) : json;
    }

    class Driver final : public QObject {
    public:
        explicit Driver(quint16 port) {
            connect(&m_socket, &QTcpSocket::readyRead, this, [this] {
                // Each command runs from its own timer, so one that opens a modal dialog does not hold back the next.
                while (m_socket.canReadLine())
                    QTimer::singleShot(0, this, [this, line = m_socket.readLine()] { run(QJsonDocument::fromJson(line).object()); });
            });
            m_socket.connectToHost(QStringLiteral("127.0.0.1"), port);
            qApp->installEventFilter(this);
        }

        bool eventFilter(QObject *watched, QEvent *event) override {
            if (event->type() == QEvent::Timer) ++m_timers[QString::fromLatin1(watched->metaObject()->className())];
            if (event->type() == QEvent::Paint) ++m_paints[QString::fromLatin1(watched->metaObject()->className())];
            return false;
        }

    private:
        void reply(const QJsonObject &request, QJsonObject answer) {
            answer["id"] = request["id"];
            m_socket.write(QJsonDocument(answer).toJson(QJsonDocument::Compact) + '\n');
            m_socket.flush();
        }

        void run(const QJsonObject &rq) {
            const QString op = rq["op"].toString();
            const auto ok = [&](const QJsonValue &value = {}) { reply(rq, {{"ok", true}, {"value", value}}); };
            const auto fail = [&](const QString &why) { reply(rq, {{"ok", false}, {"error", why}}); };

            if (op == "find") {
                QJsonArray all;
                for (auto *w : select(rq["sel"].toObject())) all << describe(w);
                return ok(all);
            }
            if (op == "events") {
                QJsonObject timers, paints;
                for (auto it = m_timers.cbegin(); it != m_timers.cend(); ++it) timers[it.key()] = it.value();
                for (auto it = m_paints.cbegin(); it != m_paints.cend(); ++it) paints[it.key()] = it.value();
                m_timers.clear();
                m_paints.clear();
                return ok(QJsonObject{{"timers", timers}, {"paints", paints}});
            }
            if (op == "menu") {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                if (menu == nullptr) return fail("no menu is open");
                QJsonArray items;
                for (auto *action : menu->actions()) {
                    if (action->isSeparator() || !action->isVisible()) continue;
                    if (rq.contains("text") && action->text().remove('&') == rq["text"].toString()) {
                        ok();
                        return QTest::mouseClick(menu, Qt::LeftButton, {}, menu->actionGeometry(action).center());
                    }
                    items << QJsonObject{{"text", action->text()}, {"enabled", action->isEnabled()}, {"checked", action->isChecked()}};
                }
                return rq.contains("text") ? fail("no such menu item") : ok(items);
            }
            if (op == "action") {
                for (auto *top : QApplication::topLevelWidgets())
                    for (auto *action : top->findChildren<QAction *>(rq["name"].toString())) {
                        ok();
                        return action->trigger();
                    }
                return fail("no such action");
            }

            QPointer<QWidget> w;
            if (const auto found = select(rq["sel"].toObject()); !found.isEmpty()) w = found.first();
            if (op == "key" && !rq.contains("sel")) {
                w = QApplication::activeWindow();
                if (w == nullptr) w = QApplication::activeModalWidget();
                if (w == nullptr) {
                    // Without a window manager nobody gives the focus back after a dialog closes.
                    for (auto *top : QApplication::topLevelWidgets()) {
                        if (top->isVisible() && top->inherits("QMainWindow")) w = top;
                    }
                    if (w != nullptr) {
                        w->activateWindow();
                        QCoreApplication::processEvents();
                    }
                }
            }
            if (w == nullptr) return fail("no such widget");

            if (op == "click") {
                ok(describe(w));
                const auto at = rq["at"].toArray();
                QTest::mouseClick(w, Qt::LeftButton, {}, at.size() == 2 ? QPoint(at[0].toInt(), at[1].toInt()) : w->rect().center());
            } else if (op == "key") {
                ok(describe(w));
                QTest::keySequence(w, QKeySequence(rq["keys"].toString(), QKeySequence::PortableText));
            } else if (op == "type") {
                // Through the widget's own editing path, so textEdited and validators work as with a keyboard.
                auto *line = qobject_cast<QLineEdit *>(w);
                QElapsedTimer clock;
                clock.start();
                if (line != nullptr) {
                    line->selectAll();
                    if (rq["text"].toString().isEmpty()) line->del();
                    else line->insert(rq["text"].toString());
                } else if (auto *plain = qobject_cast<QPlainTextEdit *>(w)) plain->setPlainText(rq["text"].toString());
                else return fail("not an editor");
                QCoreApplication::processEvents();
                ok(clock.nsecsElapsed() / 1e6);
            } else if (op == "prop") {
                const QByteArray name = rq["name"].toString().toUtf8();
                if (rq.contains("value")) w->setProperty(name.constData(), rq["value"].toVariant());
                ok(toJson(w->property(name.constData())));
            } else if (op == "resize") {
                w->window()->resize(rq["w"].toInt(), rq["h"].toInt());
                QCoreApplication::processEvents();
                ok(QJsonArray{w->window()->width(), w->window()->height()});
            } else if (op == "squeeze") {
                // Only the widget itself, to see whether a text that is cut off is noticed.
                w->resize(rq["w"].toInt(), rq["h"].toInt());
                ok(describe(w)["cut"]);
            } else if (op == "close") {
                ok();
                w->window()->close();
            } else if (op == "grab") {
                QElapsedTimer clock;
                clock.start();
                const QPixmap shot = w->grab();
                const double ms = clock.nsecsElapsed() / 1e6;
                if (rq.contains("path") && !shot.save(rq["path"].toString())) return fail("cannot save the picture");
                ok(ms);
            } else if (op == "rows") {
                auto *view = qobject_cast<QAbstractItemView *>(w);
                if (view == nullptr || view->model() == nullptr) return fail("not a list");
                const auto *model = view->model();
                const int count = model->rowCount(view->rootIndex());
                const int limit = rq["limit"].toInt(20);
                QJsonArray rows;
                for (int i = 0; i < count && i < limit; ++i) {
                    QJsonObject row;
                    const auto index = model->index(i, 0, view->rootIndex());
                    row["display"] = index.data().toString();
                    if (const auto state = index.data(Qt::CheckStateRole); state.isValid())
                        row["checked"] = state.toInt() == Qt::Checked;
                    for (int role = Qt::UserRole; role < Qt::UserRole + 24; ++role)
                        if (const auto value = index.data(role); value.isValid()) row[QString::number(role - Qt::UserRole)] = toJson(value);
                    rows << row;
                }
                ok(QJsonObject{{"count", count}, {"rows", rows}});
            } else if (op == "row") {
                auto *view = qobject_cast<QAbstractItemView *>(w);
                if (view == nullptr || view->model() == nullptr) return fail("not a list");
                const auto index = view->model()->index(rq["n"].toInt(), 0, view->rootIndex());
                if (!index.isValid()) return fail("no such row");
                view->scrollTo(index);
                const QRect rect = view->visualRect(index);
                const int x = rq.contains("x") ? (rq["x"].toInt() < 0 ? rect.right() + rq["x"].toInt() : rect.left() + rq["x"].toInt()) : rect.center().x();
                ok(QJsonArray{rect.x(), rect.y(), rect.width(), rect.height()});
                const QPoint at(x, rect.center().y());
                QTest::mouseMove(view->viewport(), at);
                if (rq["double"].toBool()) QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, at);
                else QTest::mouseClick(view->viewport(), rq["right"].toBool() ? Qt::RightButton : Qt::LeftButton, {}, at);
                if (rq["right"].toBool()) {
                    // The window system makes this event out of a real click.
                    QContextMenuEvent menu(QContextMenuEvent::Mouse, at, view->viewport()->mapToGlobal(at), Qt::NoModifier);
                    QCoreApplication::sendEvent(view->viewport(), &menu);
                }
            } else if (op == "scroll") {
                auto *view = qobject_cast<QAbstractScrollArea *>(w);
                if (view == nullptr) return fail("cannot scroll");
                auto *bar = view->verticalScrollBar();
                const int steps = rq["steps"].toInt(60);
                double worst = 0;
                QElapsedTimer all;
                all.start();
                for (int i = 0; i <= steps; ++i) {
                    QElapsedTimer frame;
                    frame.start();
                    bar->setValue(bar->maximum() * i / steps);
                    view->viewport()->repaint();
                    worst = std::max(worst, frame.nsecsElapsed() / 1e6);
                }
                ok(QJsonObject{{"average", all.nsecsElapsed() / 1e6 / (steps + 1)}, {"worst", worst}, {"maximum", bar->maximum()}});
            } else {
                fail("unknown command " + op);
            }
        }

        QTcpSocket m_socket;
        QHash<QString, int> m_timers, m_paints;
    };
} // namespace

class FenosaDriverPlugin final : public QGenericPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QGenericPluginFactoryInterface_iid FILE "driver.json")

public:
    QObject *create(const QString &name, const QString &spec) override {
        return name.compare(QLatin1String("fenosadriver"), Qt::CaseInsensitive) == 0 ? new Driver(spec.toUShort()) : nullptr;
    }
};

#include "driver.moc"
