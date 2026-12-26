// FenOsa · 2026-12-22 · GPL-3.0
// Draws every state of the simple interface to PNG and measures the list on large subscriptions. All data is invented.
#include "include/ui/fenosa/Home.h"
#include "include/ui/fenosa/ServerList.h"
#include "include/ui/fenosa/Shell.h"
#include "include/ui/fenosa/Widgets.h"

#include <QApplication>
#include <QAbstractButton>
#include <QCheckBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QScreen>
#include <QTextStream>
#include <QVBoxLayout>

using namespace Fenosa;

class Fake final : public Backend {
public:
    QList<Subscription> subs;
    QList<Server> list;
    Status now;
    Test running;
    Shield guard;
    int shown = 1;
    int pick = 1;
    int look = 2;

    Fake() {
        const qint64 t = QDateTime::currentSecsSinceEpoch();
        checks.url = "http://cp.cloudflare.com/";
        subs = {{1, "Северный ветер", true, 0, 37LL << 30, 100LL << 30, t + 86400 * 23, t - 60 * 7, true, false, {}},
                {2, "Запасная", true, 12, 4LL << 30, 0, 0, t - 3600 * 30, false, false, {}},
                {3, "Мои серверы", false, 3, 0, 0, 0, 0, false, false, {}}};
        fill(24);
    }

    void fill(int count) {
        static const char *names[] = {"🇩🇪 Германия · Франкфурт", "🇳🇱 Нидерланды · Амстердам", "🇫🇮 Финляндия · Хельсинки", "🇸🇪 Швеция · Стокгольм", "🇵🇱 Польша · Варшава",
                                      "🇹🇷 Турция · Стамбул", "🇰🇿 Казахстан · Алматы", "🇫🇷 Франция · Париж", "🇬🇧 Великобритания · Лондон", "🇺🇸 США · Нью-Йорк",
                                      "🇯🇵 Япония · Токио", "🇸🇬 Сингапур", "🇨🇭 Швейцария · Цюрих", "🇪🇪 Эстония · Таллин", "Латвия · Рига", "🇦🇹 Австрия · Вена"};
        static const int latency[] = {38, 44, 61, 72, 85, 128, 143, 57, 63, 212, 387, 268, 49, 0, -1, -2};
        list.clear();
        for (int i = 0; i < count; ++i) {
            Server s;
            s.id = i + 1;
            s.name = QString::fromUtf8(names[i % 16]) + (i < 16 ? "" : QStringLiteral(" #%1").arg(i / 16 + 1));
            s = splitFlag(s);
            if (s.flag.isEmpty()) s.flag = flagFromName(s.name);
            s.latency = latency[i % 16] > 0 ? latency[i % 16] + i / 16 * 7 : latency[i % 16];
            s.favorite = i < 2;
            if (i == 0) { s.speed = "↓ 214 Мбит/с  ↑ 96 Мбит/с"; s.downloadBps = 214e6; }
            list.append(s);
        }
        subs[0].servers = count;
    }

    void connected(Proof proof) {
        now.link = Link::On;
        now.proof = proof;
        now.serverId = 1;
        now.server = "Германия · Франкфурт";
        now.flag = list.first().flag;
        now.subscription = subs[0].name;
        now.latency = 38;
        now.since = QDateTime::currentSecsSinceEpoch() - 3754;
        emit statusChanged();
    }

    QList<Subscription> subscriptions() const override { return subs; }
    int subscription() const override { return shown; }
    void showSubscription(int id) override { shown = id; emit subscriptionsChanged(); }
    void addSubscription(const QString &) override {}
    void refreshSubscription(int) override {}
    void renameSubscription(int, const QString &) override {}
    void setSendsDeviceId(int, bool) override {}
    void removeSubscription(int) override {}
    QList<Server> servers() const override { return list; }
    QList<Server> serversById(const QList<int> &ids) const override {
        QList<Server> found;
        for (const auto &s : list)
            if (ids.contains(s.id)) found.append(s);
        return found;
    }
    QList<ServerTag> serverTags(int id) const override {
        using Kind = ServerTag::Kind;
        static const QList<QList<ServerTag>> kinds{
            {{Kind::Protocol, "VLESS"}, {Kind::Transport, "TCP"}, {Kind::Security, "REALITY"}},
            {{Kind::Protocol, "VLESS"}, {Kind::Transport, "WS"}, {Kind::Security, "TLS"}, {Kind::Format, "JSON"}},
            {{Kind::Protocol, "Hysteria2"}, {Kind::Security, "TLS"}},
            {{Kind::Protocol, "Shadowsocks"}},
        };
        return kinds.at((id - 1) % kinds.size());
    }
    void setFavorite(int id, bool on) override {
        for (auto &server : list)
            if (server.id == id) server.favorite = on;
        emit serversReset();
    }
    Status status() const override {
        Status s = now;
        if (s.link == Link::Off) {
            const auto found = serversById({pick});
            if (!found.isEmpty()) {
                s.serverId = pick;
                s.server = found.first().name;
                s.flag = found.first().flag;
            }
        }
        s.port = "127.0.0.1:12080";
        return s;
    }
    int chosen() const override { return pick; }
    void choose(int id) override { pick = id; emit statusChanged(); }
    void connectTo(int) override {}
    void disconnectNow() override {}
    void applyRestart() override {}
    void setMode(Mode mode) override { now.mode = mode; emit statusChanged(); }
    Test test() const override { return running; }
    QList<int> tested;
    bool automatic = false;
    void testLatency(const QList<int> &ids, bool fastest = false) override {
        tested = ids;
        automatic = fastest;
        running.kind = Test::Kind::Latency;
        emit latencyPending(ids);
        emit testChanged();
    }
    void testSpeed(int id) override {
        tested = {id};
        running.kind = Test::Kind::Speed;
        emit testChanged();
    }
    void stopTest() override { running = {}; emit latencyPending({}); emit testChanged(); }
    CheckOptions checks;
    CheckOptions checkOptions() const override { return checks; }
    QString saveCheckOptions(const CheckOptions &options) override { checks = options; return {}; }
    Shield shield() const override { return guard; }
    void setShield(ShieldItem, bool) override {}
    int scheme() const override { return look; }
    void setScheme(int scheme) override { look = scheme; }
    QWidget *makeRoutes(bool, QWidget *parent) override { return new QLabel("routes", parent); }
    void openSection(Section) override {}
    QString version() const override { return "1.1.0"; }
};

static void settle() {
    for (int i = 0; i < 3; ++i) QApplication::processEvents(QEventLoop::AllEvents, 50);
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setStyle("Fusion");
    const QString out = argc > 1 ? QString::fromLocal8Bit(argv[1]) : ".";
    const QString filter = argc > 2 ? argv[2] : "";
    QDir().mkpath(out);
    setAnimationsEnabled(false);
    QTextStream log(stdout);

    const auto shot = [&](const QString &name, QSize size, int scheme, const std::function<void(Fake &)> &before, const std::function<void(Fake &, Shell &)> &after = {}) {
        if (!name.contains(filter)) return;
        Fake fake;
        fake.look = scheme;
        if (before) before(fake);
        Shell shell(&fake);
        shell.setAttribute(Qt::WA_DontShowOnScreen);
        shell.resize(size);
        shell.show();
        settle();
        if (after) after(fake, shell);
        settle();
        shell.grab().save(out + "/" + name + ".png");
        log << name << Qt::endl;
    };
    const auto flow = [](Fake &fake) {
        QRandomGenerator random(7);
        double down = 900000;
        for (int i = 0; i < 48; ++i) {
            down = std::max(20000.0, down * (0.7 + random.generateDouble() * 0.62));
            emit fake.traffic(down, down * (0.06 + 0.1 * random.generateDouble()));
        }
        emit fake.traffic(2.4 * 1024 * 1024, 118 * 1024);
    };
    for (const auto &[input, expected] : QList<QPair<QString, QString>>{
            {"🎮 Эстония 2 [⚡ FAST]", "EE"}, {"Италия | NEW", "IT"}, {"nl-2", "NL"},
            {"Sydney #1", "AU"}, {"Premium VPN 🇨🇦", "CA"}, {"Новая Зеландия", "NZ"},
            {"London [UK]", "GB"}, {"South Korea", "KR"}, {"Авто | Самый быстрый", ""}}) {
        Server sample;
        sample.name = input;
        sample = splitFlag(sample);
        if (sample.flag.isEmpty()) sample.flag = flagFromName(sample.name);
        if (flagCode(sample.flag) != expected) {
            log << "Flag mismatch: " << input << Qt::endl;
            return 1;
        }
    }
    // Auto-connect always probes the whole subscription, regardless of filter or sort order.
    {
        Fake fake;
        fake.fill(4);
        fake.list[0].latency = 95;
        fake.list[1].latency = 0;
        fake.list[2].latency = 12;
        fake.list[3].latency = -1;
        fake.list[1].downloadBps = 1.5e9;
        fake.list[0].favorite = fake.list[1].favorite = false;
        Shell shell(&fake);
        auto *model = shell.home()->findChild<ServerList *>()->servers();
        const auto click = [&](const QString &title) {
            for (auto *button : shell.home()->findChildren<QAbstractButton *>()) {
                if (button->accessibleName() != title || !button->isEnabled()) continue;
                button->click();
                return true;
            }
            return false;
        };
        if (model->shownIds() != QList<int>{3, 1, 2, 4}) qFatal("Incorrect initial latency order");
        model->setOrder(ServerModel::Order::Download);
        if (model->shownIds() != QList<int>{2, 1, 3, 4}) qFatal("Incorrect download order");
        model->setQuery("DE");
        if (model->rowCount() != 1 || !click("Самый быстрый") || !fake.automatic || fake.tested != QList<int>{1, 2, 3, 4})
            qFatal("Fastest did not request every server");
        model->setQuery("");
        fake.list[3].latency = 3;
        for (const int id : model->shownIds())
            if (!model->pending(id)) qFatal("Missing pending indicator after filter change");
        emit fake.latencySettled({4});
        emit fake.serversChanged({4});
        if (model->pending(4) || !model->pending(3) || model->at(model->rowOf(4)).latency != 3)
            qFatal("A ping result did not replace just its own indicator");
        fake.stopTest();
        if (model->hasPending()) qFatal("Pending indicators survived test cancellation");
        if (model->order() != ServerModel::Order::Latency || model->shownIds() != QList<int>{4, 3, 1, 2})
            qFatal("Incorrect order after ping");
        if (!click("Проверить скорость") || fake.running.kind != Test::Kind::Speed || fake.tested != QList<int>{fake.pick}
            || QApplication::activeModalWidget() || QApplication::activePopupWidget()) qFatal("Speed did not start directly");
        fake.stopTest();

        // Favourites are pinned on top at once, whatever the results and the order.
        fake.list[3].latency = -1;
        emit fake.serversReset();
        auto *view = shell.home()->findChild<ServerList *>();
        emit view->favoriteToggled(4, true);
        if (model->shownIds() != QList<int>{4, 3, 1, 2}) qFatal("A favourite is not above lower latency");
        model->setOrder(ServerModel::Order::Download);
        if (model->shownIds() != QList<int>{4, 2, 1, 3}) qFatal("A favourite is not above higher speed");
        emit view->favoriteToggled(1, true);
        model->setOrder(ServerModel::Order::Latency);
        if (model->shownIds() != QList<int>{1, 4, 3, 2}) qFatal("Favourites are not sorted among themselves");
        emit view->favoriteToggled(1, false);
        emit view->favoriteToggled(4, false);
        if (model->shownIds() != QList<int>{3, 1, 2, 4}) qFatal("A former favourite stayed on top");
        log << "Server actions and sorting OK" << Qt::endl;
    }
    {
        ServerList view;
        view.setAttribute(Qt::WA_DontShowOnScreen);
        view.show();
        view.servers()->setPending({1});
        if (view.dotOffset(1) != 0) qFatal("Reduced motion ignored");
        setAnimationsEnabled(true);
        view.servers()->setPending({1});
        const auto first = view.dotOffset(1);
        QEventLoop loop;
        QTimer::singleShot(100, &loop, &QEventLoop::quit);
        loop.exec();
        if (first == 0 || first == view.dotOffset(1)) qFatal("Ping dots did not move");
        view.servers()->settle({1});
        if (view.dotOffset(1) != 0) qFatal("Ping animation kept running");
        setAnimationsEnabled(false);
        log << "Ping animation OK" << Qt::endl;
    }
    const QSize normal(1120, 780);

    shot("off", normal, 2, {});
    shot("combined", normal, 1, [](Fake &f) { f.now.mode = Mode::Combined; });
    shot("proxy-failed", {720, 640}, 2, [](Fake &f) { f.connected(Proof::Silent); f.now.mode = Mode::SystemProxy; });
    shot("on", normal, 2, [](Fake &f) { f.connected(Proof::Answered); }, [&](Fake &f, Shell &) { flow(f); });
    shot("on-light", normal, 1, [](Fake &f) { f.connected(Proof::Answered); }, [&](Fake &f, Shell &) { flow(f); });
    shot("off-light", normal, 1, {});
    shot("connecting", normal, 2, [](Fake &f) {
        f.connected(Proof::None);
        f.now.link = Link::Connecting;
        f.now.mode = Mode::PortOnly;
    });
    shot("silent", normal, 2, [](Fake &f) { f.connected(Proof::Silent); });
    shot("error-narrow", {720, 640}, 2, [](Fake &f) { f.now.error = "Сервер отклонил подключение: неверный ключ. Обновите подписку или выберите другой сервер из списка, этот может быть выключен."; });
    shot("on-narrow", {720, 640}, 1, [](Fake &f) { f.connected(Proof::Answered); }, [&](Fake &f, Shell &) { flow(f); });
    shot("wide", {1600, 1000}, 2, [](Fake &f) { f.connected(Proof::Answered); f.now.mode = Mode::WholePc; f.now.restartNeeded = true; }, [&](Fake &f, Shell &) { flow(f); });
    shot("testing", normal, 2, [](Fake &f) {
        f.running = {Test::Kind::Latency, 9, 24, "", "", false};
        f.subs[0].updating = true;
    }, [](Fake &f, Shell &) {
        emit f.latencyPending({2, 3, 5, 6, 8, 9, 10, 11, 12, 14, 16, 18, 19, 20, 21});
    });
    shot("speed", normal, 2, {}, [](Fake &f, Shell &) { f.testSpeed(1); });
    shot("search-empty", normal, 1, {}, [](Fake &, Shell &s) { s.home()->findChild<ServerList *>()->servers()->setQuery("марс"); s.home()->findChild<ServerList *>()->setEmptyText("Ничего не нашлось", "Попробуйте название страны или две буквы, например DE."); });
    shot("welcome", normal, 2, [](Fake &f) { f.subs.clear(); f.list.clear(); f.pick = -1; });
    shot("welcome-light", normal, 1, [](Fake &f) { f.subs.clear(); f.list.clear(); f.pick = -1; });
    shot("shield", {1120, 1240}, 2, {}, [](Fake &, Shell &s) { s.open(Shell::Shields); });
    shot("shield-more", {1120, 1370}, 2, [](Fake &f) {
        f.guard.dnsGuard = f.guard.blockAds = true;
        f.now.mode = Mode::WholePc;
    }, [](Fake &, Shell &s) {
        s.open(Shell::Shields);
        auto *more = s.findChild<PillButton *>("moreProtection");
        if (!more || more->isChecked()) qFatal("Advanced protection must start collapsed");
        more->click();
        if (!more->isChecked()) qFatal("Advanced protection did not open");
    });
    shot("shield-light", normal, 1, [](Fake &f) {
        f.guard.killSwitch = f.guard.dnsGuard = f.guard.lanOpen = true;
        f.guard.httpsOnly = false;
    }, [](Fake &, Shell &s) { s.open(Shell::Shields); });
    shot("toast", normal, 2, {}, [](Fake &f, Shell &) { emit f.notice("Подписка обновлена: добавлено 3 сервера, убран 1.", Tone::Good); });

    if (filter.isEmpty() || QString("checks").contains(filter)) {
        Fake fake;
        fake.look = 2;
        Shell shell(&fake);
        shell.setAttribute(Qt::WA_DontShowOnScreen);
        shell.resize({1120, 1240});
        shell.show();
        settle();
        shell.open(Shell::Shields);
        settle();
        QAbstractButton *open = nullptr;
        for (auto *button : shell.findChildren<QAbstractButton *>())
            if (button->accessibleName() == QString::fromUtf8("Проверки и обновления")) open = button;
        if (!open || !open->isEnabled()) qFatal("Check settings button not found");
        open->click();
        settle();
        QDialog *dialog = nullptr;
        for (auto *top : QApplication::topLevelWidgets())
            if (auto *found = qobject_cast<QDialog *>(top); found && found->isVisible()) dialog = found;
        if (!dialog) qFatal("Check settings dialog did not open");
        QLineEdit *url = nullptr, *timeout = nullptr, *parallel = nullptr, *speed = nullptr, *minutes = nullptr;
        QCheckBox *autoUpdate = nullptr, *respect = nullptr;
        for (auto *edit : dialog->findChildren<QLineEdit *>()) {
            const auto name = edit->accessibleName();
            if (name == QString::fromUtf8("Адрес для проверки")) url = edit;
            else if (name == QString::fromUtf8("Ждать ответ, мс")) timeout = edit;
            else if (name == QString::fromUtf8("Серверов одновременно")) parallel = edit;
            else if (name == QString::fromUtf8("Таймаут замера скорости, мс")) speed = edit;
            else if (name == QString::fromUtf8("Интервал автообновления в минутах")) minutes = edit;
        }
        for (auto *check : dialog->findChildren<QCheckBox *>()) {
            if (check->text() == QString::fromUtf8("Обновлять все подписки автоматически")) autoUpdate = check;
            else if (check->text() == QString::fromUtf8("Учитывать интервал, который сообщает провайдер")) respect = check;
        }
        if (!url || !timeout || !parallel || !speed || !minutes || !autoUpdate || !respect) qFatal("Check settings fields are missing");
        if (url->text() != fake.checks.url || timeout->text() != "5000" || parallel->text() != "20" || speed->text() != "5000"
            || minutes->text() != "5" || !autoUpdate->isChecked() || respect->isChecked())
            qFatal("Check settings defaults are wrong");
        dialog->grab().save(out + "/checks.png");
        QPushButton *save = nullptr;
        for (auto *button : dialog->findChildren<QPushButton *>())
            if (button->text() == QString::fromUtf8("Сохранить")) save = button;
        if (!save) qFatal("Check settings save button is missing");
        url->setText("ftp://not-allowed.example");
        save->click();
        settle();
        if (!dialog->isVisible() || fake.checks.url != "http://cp.cloudflare.com/") qFatal("Invalid check settings were saved");
        url->setText("https://example.com/ping");
        timeout->setText("7000");
        parallel->setText("12");
        speed->setText("8000");
        minutes->setText("15");
        respect->setChecked(true);
        save->click();
        settle();
        if (fake.checks.url != "https://example.com/ping" || fake.checks.timeoutMs != 7000 || fake.checks.parallel != 12
            || fake.checks.speedMs != 8000 || fake.checks.updateMinutes != 15 || !fake.checks.autoUpdate || !fake.checks.respectServerInterval)
            qFatal("Check settings were not saved");
        log << "Check settings dialog OK" << Qt::endl;
    }

    if (QString("list").contains(filter) || filter == "bench") {
        for (const int count : {50, 500, 5000}) {
            Fake fake;
            fake.fill(count);
            fake.look = 2;
            Shell shell(&fake);
            shell.setAttribute(Qt::WA_DontShowOnScreen);
            shell.resize(normal);
            shell.show();
            settle();
            auto *list = shell.home()->findChild<ServerList *>();
            QElapsedTimer clock;
            const auto time = [&](auto &&work) {
                clock.start();
                work();
                return clock.nsecsElapsed() / 1e6;
            };
            const double reset = time([&] { emit fake.serversReset(); settle(); });
            const double search = time([&] { list->servers()->setQuery("#2"); settle(); list->servers()->setQuery(""); settle(); });
            const double sort = time([&] { list->servers()->setOrder(ServerModel::Order::Latency); settle(); });
            const double updates = time([&] {
                for (int i = 0; i < count; ++i) list->servers()->update({fake.list.at(i)});
            });
            log << count << " individual results: " << updates << " ms" << Qt::endl;
            const double scroll = time([&] {
                for (int i = 0; i < 60; ++i) {
                    list->verticalScrollBar()->setValue(list->verticalScrollBar()->maximum() * i / 60);
                    list->viewport()->repaint();
                }
            }) / 60;
            log << count << " rows: reset " << reset << " ms, search " << search << " ms, sort " << sort << " ms, one scroll frame " << scroll << " ms" << Qt::endl;
        }
    }
    return 0;
}
