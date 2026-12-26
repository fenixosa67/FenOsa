// FenOsa · 2026-12-21 · GPL-3.0
#include <QScrollArea>
#include "include/ui/fenosa/Routes.h"
#include "include/ui/fenosa/RoutePrograms.h"
#include "include/database/TrafficStatsRepo.h"
#include "include/api/RPC.h"
#include "include/configs/ProcessRules.h"
#include "include/database/DatabaseManager.h"
#include "include/database/RoutesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineHost.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/services/RouteService.h"
#include "include/session/Running.h"
#include "include/base/Base.h"
#include "include/ui/fenosa/Dialogs.h"
#include "include/ui/fenosa/Widgets.h"
#include "include/ui/fenosa/ProgramPicker.h"
#include "include/ui/fenosa/Sheet.h"

#include <QCheckBox>
#include "include/database/ProfilesRepo.h"
#include "include/database/GroupsRepo.h"
#include <QDialog>
#include <QElapsedTimer>
#include <QDirIterator>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace FenosaRouting {
    using Configs::RouteProfile;
    using Profile = std::shared_ptr<RouteProfile>;
    constexpr int panelWidth = 288;
    constexpr int columnGap = 16;
    constexpr int headerGap = 6;

    // Read launch metadata on demand. Never start, source or shell-expand a launcher.
    static QList<QPair<QString, QString>> installedApps() {
        QList<QPair<QString, QString>> result;
        QSet<QString> seen;
        auto roots = QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation);
#ifdef Q_OS_MACOS
        roots << "/Applications" << "/Applications/Utilities" << "/System/Applications"
              << "/System/Applications/Utilities" << QDir::homePath() + "/Applications";
#endif
        roots.removeDuplicates();
        for (const auto &root : std::as_const(roots)) {
#ifdef Q_OS_MACOS
            QDirIterator it(root, {"*.app"}, QDir::Dirs | QDir::NoDotAndDotDot);
#elif defined(Q_OS_WIN)
            QDirIterator it(root, {"*.lnk", "*.exe"}, QDir::Files, QDirIterator::Subdirectories);
#else
            QDirIterator it(root, {"*.desktop"}, QDir::Files, QDirIterator::Subdirectories);
#endif
            while (it.hasNext()) {
                const auto file = it.nextFileInfo();
                QString name = file.completeBaseName();
                QString path;
#ifdef Q_OS_MACOS
                const QSettings meta(file.filePath() + "/Contents/Info.plist", QSettings::NativeFormat);
                const auto binary = meta.value("CFBundleExecutable").toString();
                if (binary.isEmpty() || binary.contains('/')) continue;
                path = file.filePath() + "/Contents/MacOS/" + binary;
#elif defined(Q_OS_WIN)
                path = file.isShortcut() ? Fenosa::FamilyDiscovery::shortcutTarget(file.symLinkTarget(), name)
                                         : file.filePath();
                if (!path.endsWith(".exe", Qt::CaseInsensitive)) continue;
#else
                QSettings meta(file.filePath(), QSettings::IniFormat);
                meta.beginGroup("Desktop Entry");
                if (meta.value("Type") != "Application" || meta.value("NoDisplay").toBool() || meta.value("Hidden").toBool()) continue;
                name = meta.value("Name", name).toString();
                const auto command = QProcess::splitCommand(meta.value("Exec").toString());
                if (command.isEmpty()) continue;
                path = QStandardPaths::findExecutable(command.first());
                // Shared launchers identify the launcher itself instead of the program.
                const QString executable = QFileInfo(path).fileName();
                if (Configs::ProcessRules::IsSharedHost(executable) || executable == "env" || executable == "snap" || executable == "flatpak") continue;
#endif
                const QFileInfo target(path);
                if (!target.isFile() || !target.isExecutable()) continue;
                path = QDir::toNativeSeparators(target.canonicalFilePath());
                if (path.isEmpty() || seen.contains(path)) continue;
                seen.insert(path);
                result.append({name, path});
            }
        }
        std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
            return a.first.localeAwareCompare(b.first) < 0;
        });
        return result;
    }

    using Installed = QList<QPair<QString, QString>>;

    // File and name selectors both need the runtime paths. Do not overwrite
    // the running binary with the shortcut from the Applications directory.
    static ProgramCatalog catalogFor(const QList<Entry> &input, const QStringList &sources,
                                     const Installed &installed, ProgramCatalog catalog) {
        QHash<QString, QString> lookup;
        QHash<QString, QStringList> observed;
        const auto record = [&](const QString &name, const QString &path) {
            if (name.isEmpty() || !QDir::isAbsolutePath(path)) return;
            lookup.insert(name, path);
            auto &paths = observed[QFileInfo(path).fileName().toCaseFolded()];
            if (!paths.contains(path)) paths.append(path);
        };
        for (const auto &seen : Configs::dataManager->trafficStatsRepo->GetAllAppMeta())
            record(seen.process_name, seen.last_path);
        if (API::defaultClient && API::defaultClient->IsConnected()) {
            bool answered = false;
            const auto snapshot = API::defaultClient->ListProcesses(&answered);
            for (const auto &proc : snapshot.processes)
                if (proc.name && proc.path)
                    record(QString::fromStdString(*proc.name), QString::fromStdString(*proc.path));
        }
        for (const auto &e : input)
            if (e.attr == "process_path") record(QFileInfo(e.value).fileName(), e.value);
        for (const auto &[name, path] : installed)
            lookup.insert(QFileInfo(path).fileName(), path);
        for (int i = 0; i < input.size(); ++i) {
            const auto &e = input.at(i);
            if (e.attr == "process_path_regex") continue;
            auto path = e.attr == "process_path" ? e.value : sources.value(i);
            if (path.isEmpty()) path = lookup.value(e.value);
#ifdef Q_OS_WIN
            if (path.isEmpty()) {
                const auto exe = e.value.endsWith(".exe", Qt::CaseInsensitive) ? e.value : e.value + ".exe";
                for (auto it = lookup.cbegin(); it != lookup.cend(); ++it)
                    if (it.key().compare(exe, Qt::CaseInsensitive) == 0) { path = it.value(); break; }
            }
#elif defined(Q_OS_MACOS)
            // «telegram», «Telegram.app» and the name in the Finder all mean the program inside the bundle.
            if (path.isEmpty()) {
                const auto typed = e.value.endsWith(".app", Qt::CaseInsensitive) ? e.value.chopped(4) : e.value;
                for (const auto &[name, binary] : installed)
                    if (name.compare(typed, Qt::CaseInsensitive) == 0) { path = binary; break; }
                for (auto it = lookup.cbegin(); path.isEmpty() && it != lookup.cend(); ++it)
                    if (it.key().compare(typed, Qt::CaseInsensitive) == 0) path = it.value();
            }
#endif
            const auto name = QFileInfo(path).fileName().toCaseFolded();
            catalog.discover(e, path, observed.value(name));
        }
        catalog.associate(input);
        return catalog;
    }

    // One rule: what it matches, whether it is on, and a bin under the pointer.
    class RuleDelegate final : public QStyledItemDelegate {
    public:
        static constexpr int rowHeight = 56;
        enum Role { Title = Qt::UserRole, Detail, Path, On, Parent, Expanded, Child, Partial };

        using QStyledItemDelegate::QStyledItemDelegate;

        static QRectF toggleRect(const QRect &row) { return QRectF(row.right() - 56, row.center().y() - 11, 42, 23); }
        static QRectF binRect(const QRect &row) { return QRectF(row.right() - 98, row.center().y() - 15, 32, 32); }

        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return {200, rowHeight}; }

        void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
            using namespace Fenosa;
            const auto &c = colors();
            const QRect row = option.rect;
            const bool on = index.data(On).toBool();
            const bool active = option.state & (QStyle::State_MouseOver | QStyle::State_Selected);
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            if (active) {
                p->setPen(Qt::NoPen);
                p->setBrush(option.state & QStyle::State_Selected ? c.accentSoft : c.raised);
                p->drawRoundedRect(QRectF(row).adjusted(0, 1, 0, -1), 10, 10);
            }
            if (!(option.state & QStyle::State_Enabled)) p->setOpacity(0.5);
            const bool child = index.data(Child).toBool();
            if (child) {
                p->setPen(QPen(c.strokeStrong, 1.5));
                p->drawLine(row.left() + 28, row.top(), row.left() + 28, row.center().y());
                p->drawLine(row.left() + 28, row.center().y(), row.left() + 40, row.center().y());
            }
            const QRectF tile(row.x() + (child ? 48 : 12), row.center().y() - 15, 32, 32);
            const QString path = index.data(Path).toString();
            QPixmap picture = path.isEmpty() ? QPixmap() : icon(path, p->device()->devicePixelRatioF());
            if (!on) p->setOpacity(p->opacity() * 0.55);
            if (picture.isNull()) {
                p->setPen(Qt::NoPen);
                p->setBrush(c.raised);
                p->drawRoundedRect(tile, 9, 9);
                drawGlyph(*p, index.data(Qt::DecorationRole).value<int>() == 0 ? Glyph::Apps : static_cast<Glyph>(index.data(Qt::DecorationRole).toInt()),
                          tile.adjusted(7, 7, -7, -7), c.muted);
            } else {
                p->drawPixmap(tile.adjusted(2, 2, -2, -2), picture, picture.rect());
            }
            const qreal x = tile.right() + 14;
            const qreal room = (active ? binRect(row).left() : toggleRect(row).left()) - x - 10;
            p->setPen(c.text);
            p->setFont(Fenosa::font(14, QFont::Medium));
            const bool parent = index.data(Parent).toBool();
            const QFontMetricsF metrics(p->font());
            const auto title = metrics.elidedText(index.data(Title).toString(), Qt::ElideMiddle, room - (parent ? 26 : 0));
            p->drawText(QRectF(x, row.y() + 9, room, 20), Qt::AlignVCenter | Qt::AlignLeft, title);
            if (parent) {
                p->save();
                p->translate(x + metrics.horizontalAdvance(title) + 15, row.y() + 19);
                if (index.data(Expanded).toBool()) p->rotate(180);
                drawGlyph(*p, Glyph::Down, QRectF(-11, -11, 22, 22), c.accentText, 2);
                p->restore();
            }
            p->setPen(c.muted);
            p->setFont(Fenosa::font(12));
            p->drawText(QRectF(x, row.y() + 29, room, 18), Qt::AlignVCenter | Qt::AlignLeft,
                        QFontMetricsF(p->font()).elidedText(index.data(Detail).toString(), Qt::ElideMiddle, room));
            p->setOpacity(option.state & QStyle::State_Enabled ? 1 : 0.5);
            if (active) drawGlyph(*p, Glyph::Trash, binRect(row).adjusted(7, 7, -7, -7), c.muted);
            const QRectF track = toggleRect(row);
            p->setPen(Qt::NoPen);
            p->setBrush(on ? c.accent : c.strokeStrong);
            p->drawRoundedRect(track, track.height() / 2, track.height() / 2);
            const qreal knob = track.height() - 6;
            p->setBrush(on ? c.onAccent : c.dark ? c.text : QColor(Qt::white));
            const bool partial = index.data(Partial).toBool();
            p->drawEllipse(QRectF(partial ? track.center().x() - knob/2 : on ? track.right() - knob - 3 : track.left() + 3, track.top() + 3, knob, knob));
            p->restore();
        }

    private:
        // Asked from Windows once per program and kept while the page lives.
        QPixmap icon(const QString &path, qreal ratio) const {
            auto it = m_icons.find(path);
            if (it == m_icons.end()) {
                it = m_icons.insert(path, Fenosa::programIcon(path).pixmap(QSize(28, 28), ratio));
            }
            return *it;
        }

        mutable QHash<QString, QPixmap> m_icons;
    };

    class Page final : public QWidget {
        Q_DECLARE_TR_FUNCTIONS(FenosaRoutes)

        const bool apps;
        const bool direct;
        int shownId = -1;
        quint64 revision = 0;
        QList<Entry> rows;
        ProgramCatalog catalog;
        QHash<QString, QList<Entry>> groups;
        QSet<QString> opened;
        QTimer *applier;
        bool isWaiting = false; // a change that the running server does not have yet
        quint64 scanSerial = 0;
        bool adding = false;
        int indexedProfile = -1;
        int scanningProfile = -1;
        Installed installedCache;
        QElapsedTimer indexedAt;
        QSettings removedServices{QDir::current().filePath("removed-services.ini"), QSettings::IniFormat};
        QLabel *hint, *message, *emptyTitle, *heading, *count;
        QWidget *empty;
        Fenosa::Segments *scope = nullptr;
        QPushButton *disableAll;
        Fenosa::GlyphButton *deleteAll;
        QPushButton *provider = nullptr;
        QCheckBox *exact = nullptr;
        QLineEdit *process = nullptr;
        QPlainTextEdit *sites = nullptr;
        QListWidget *list;
        QFrame *editor;

        static QLabel *label(const QString &text, const char *name = "muted") {
            auto *widget = Fenosa::makeLabel(text, name);
            widget->setWordWrap(true);
            return widget;
        }

        QString issue(const Profile &p) const {
            if (!p) return tr("Правила недоступны.");
            if (p->isRaw || p->preventModifications || p->isRemote ||
                (p->defaultOutboundID != Configs::directID && p->defaultOutboundID != Configs::proxyID))
                return tr("Сейчас действуют правила «%1», которые здесь не меняются. Выбрать другой набор можно в настройках: «Правила и DNS».").arg(p->name);
            if (direct) return {}; // works before all other rules, so none of them can take its traffic
            for (const auto &r : p->Rules) {
                if (r->disabled || r->type == Configs::endpointPreferredBy ||
                    (r->effective_action() != "route" && r->effective_action() != "bypass")) continue;
                if (r->ip_cidr.contains("0.0.0.0/0") || r->ip_cidr.contains("::/0") ||
                    r->domain_regex.contains(".*") || r->domain_suffix.contains(".") ||
                    (r->type == Configs::custom && !r->network.isEmpty() && r->get_rule_json().size() == 3))
                    return tr("В правилах «%1» есть общее правило на весь трафик, поэтому списки не подействуют. Выберите другой набор в настройках: «Правила и DNS».").arg(p->name);
            }
            return {};
        }

        Profile current() const {
            if (!Configs::dataManager || !Configs::dataManager->routesRepo) return {};
            return Configs::dataManager->routesRepo->GetRouteProfile(
                Session::RouteOfGroup(Configs::dataManager->settingsRepo->current_group));
        }

        QStringList providerEntries(const Profile &profile, int server = -1) const {
            QStringList result;
            if (!profile || profile->source_gid < 0) return result;
            for (const auto &rule : profile->Rules) {
                if (!rule->remote || (server >= 0 && !rule->providerIds.isEmpty() && !rule->providerIds.contains(server))) continue;
                const auto action = rule->effective_action();
                QString label = action == "reject" || rule->outboundID == Configs::blockID ? tr("Блокировка")
                              : rule->outboundID == Configs::proxyID ? tr("Через VPN") : tr("Напрямую");
                if (rule->disabled) label += tr(" (выключено)");
                const auto add = [&](const QStringList &values, const QString &kind) {
                    for (const auto &v : values) result << QStringLiteral("%1   ·   %2   ·   %3").arg(label, kind, v);
                };
                add(rule->domain_suffix, tr("Домен и поддомены"));
                add(rule->domain, tr("Точный домен"));
                add(rule->domain_keyword, tr("Содержит"));
                add(rule->domain_regex, tr("Шаблон"));
                add(rule->ip_cidr, tr("IP или сеть"));
                for (const auto &set : rule->rule_set) add({Configs::get_rule_set_name(set)}, tr("Набор правил"));
                if (rule->ip_is_private) add({tr("Локальная сеть")}, tr("IP"));
            }
            return result;
        }

        void showProvider() {
            const auto profile = current();
            if (!profile) return;
            QDialog dialog(this);
            dialog.setWindowTitle(tr("Правила провайдера"));
            dialog.resize(640, 500);
            auto *box = new QVBoxLayout(&dialog);
            box->addWidget(label(tr("Правила проверяются сверху вниз до первого совпадения. Список обновляется вместе с подпиской.")));
            QStringList names;
            QList<int> ids;
            if (const auto group = Configs::dataManager->groupsRepo->GetGroup(profile->source_gid)) {
                for (const auto &brief : Configs::dataManager->profilesRepo->GetProfileBriefs(group->Profiles())) {
                    names.append(brief.name);
                    ids.append(brief.id);
                }
            }
            auto *servers = new Fenosa::Choice(tr("Сервер"), names, 0, &dialog);
            box->addWidget(servers);
            auto *search = new QLineEdit;
            search->setPlaceholderText(tr("Поиск по домену, адресу или действию"));
            box->addWidget(search);
            auto *view = new QListWidget;

            view->setUniformItemSizes(true);
            box->addWidget(view);
            connect(search, &QLineEdit::textChanged, view, [view](const QString &text) {
                for (int i = 0; i < view->count(); ++i)
                    view->item(i)->setHidden(!view->item(i)->text().contains(text.trimmed(), Qt::CaseInsensitive));
            });
            const auto update = [=, this] {
                view->clear();
                view->addItems(providerEntries(profile, ids.value(servers->current(), -1)));
                for (int i = 0; i < view->count(); ++i)
                    view->item(i)->setHidden(!view->item(i)->text().contains(search->text().trimmed(), Qt::CaseInsensitive));
            };
            connect(servers, &Fenosa::Choice::picked, view, update);
            update();
            dialog.exec();
        }

        void feedback(const QString &text, bool bad = false) {
            message->setText(text);
            message->setStyleSheet(QStringLiteral("color: %1;").arg((bad ? Fenosa::colors().bad : Fenosa::colors().accentText).name()));
            message->setVisible(!text.isEmpty());
        }

        void describe(QListWidgetItem *row, const Entry &item) const {
            using Fenosa::Glyph;
            QString title = item.value, detail, path;
            Glyph glyph = Glyph::Globe;
            if (item.attr == "process_name") {
                detail = tr("Любая программа с этим именем");
                glyph = Glyph::Apps;
            } else if (item.attr == "process_path") {
                path = item.value;
                title = QFileInfo(item.value).fileName();
                if (title.endsWith(".exe", Qt::CaseInsensitive)) title.chop(4);
                auto edition = catalog.edition(item);
                if (!edition.isEmpty()) {
                    edition[0] = edition.at(0).toUpper();
                    edition.replace(QRegularExpression("[-_](?=[0-9])"), " ");
                    title += " · " + edition;
                }
                detail = QDir::toNativeSeparators(item.value);
                glyph = Glyph::Apps;
            } else if (item.attr == "process_path_regex") {
                auto folder = item.value;
                if (folder.startsWith('^')) folder.remove(0, 1);
                static const QRegularExpression escaped(R"(\\(.))");
                folder.replace(escaped, "\\1");
                title = folder.split(QRegularExpression(R"([\\/])"), Qt::SkipEmptyParts).value(-1, folder);
                detail = tr("Папка и всё внутри: %1").arg(folder);
                glyph = Glyph::Folder;
            } else if (item.attr == "ip_cidr") {
                detail = item.value.contains('/') ? tr("Подсеть") : tr("Адрес");
                glyph = Glyph::Lan;
            } else {
                detail = item.attr == "domain" ? tr("Только этот адрес") : tr("Вместе с поддоменами");
            }
            if (apps) {
                path = catalog.icon(item);
                const auto children = groups.value(item.key());
                if (!children.isEmpty()) {
                    const auto on = std::count_if(children.cbegin(), children.cend(), [](const Entry &e){ return e.enabled; });
                    const bool some = item.enabled || on > 0;
                    row->setData(RuleDelegate::Parent, true);
                    row->setData(RuleDelegate::Expanded, opened.contains(item.key()));
                    row->setData(RuleDelegate::Partial, some && (!item.enabled || on < children.size()));
                    detail = tr("Службы: %1 из %2 включено").arg(on).arg(children.size());
                    if (!item.enabled) detail += tr(" · приложение выключено");
                }
            }
            row->setData(RuleDelegate::Title, title);
            row->setData(RuleDelegate::Detail, detail);
            row->setData(RuleDelegate::Path, path);
            row->setData(RuleDelegate::On, item.enabled);
            row->setData(Qt::DecorationRole, static_cast<int>(glyph));
            row->setData(Qt::AccessibleTextRole, title + ". " + detail + ". " + (item.enabled ? tr("Включено") : tr("Выключено")));
            row->setToolTip(Qt::convertFromPlainText(item.value));
        }

        void refresh() {
            const auto profile = current();
            const auto problem = issue(profile);
            shownId = profile ? profile->id : -1;
            revision = profile ? Configs::dataManager->routesRepo->Revision() : 0;
            const bool enabled = problem.isEmpty();
            const bool split = enabled && profile->defaultOutboundID == Configs::directID;
            if (scope) {
                scope->setCurrent(split ? 1 : 0);
                scope->setEnabled(enabled && !adding);
            }
            editor->setEnabled(enabled && !adding);
            list->setEnabled(enabled && !adding);
            if (provider) provider->setVisible(!providerEntries(profile).isEmpty());
            QString text;
            if (direct)
                text = tr("Эти приложения и сайты всегда подключаются напрямую, даже если они есть в списке «Через VPN» или в правилах провайдера.");
            else if (split && profile->useAllWhenEmpty())
                text = tr("Пока ничего не включено, VPN работает для всех. Включите приложение или сайт, чтобы ограничить VPN списком.");
            else if (split)
                text = tr("Только выбранные приложения и сайты идут через VPN. Остальные подключаются напрямую.");
            else
                text = tr("Весь трафик идёт через VPN, кроме исключений из раздела «Без VPN».");
            if (enabled && std::any_of(profile->Rules.cbegin(), profile->Rules.cend(), [](const auto &r) { return !r->disabled && ownedField(*r).isEmpty(); })) {
                const bool isProvider = profile->source_gid >= 0;
                if (direct)
                    text += isProvider ? tr(" Для всего остального действуют правила провайдера.") : QString();
                else if (apps)
                    text += isProvider ? tr(" Внутри этих приложений действуют и правила провайдера: например, сайты, которые он пускает напрямую.")
                                       : tr(" Внутри этих приложений действуют и другие правила набора.");
                else
                    text += isProvider ? tr(" Сайты из этого списка важнее правил провайдера, для остальных действуют его правила.")
                                       : tr(" Сайты из этого списка важнее других правил набора.");
            }
            hint->setText(enabled ? text : problem);

            const int pos = list->verticalScrollBar()->value();
            const auto selected = list->currentRow() >= 0 && list->currentRow() < rows.size() ? rows.at(list->currentRow()).key() : QString();
            {
                const QSignalBlocker blocker(list);
                list->clear();
                rows = profile ? entries(*profile, apps, direct) : QList<Entry>{};
                std::sort(rows.begin(), rows.end(), [](const Entry &a, const Entry &b) { return a.value.localeAwareCompare(b.value) < 0; });
                if (apps) groups = catalog.group(rows);
                int children = 0;
                bool collapsed = false;
                for (const auto &entry : std::as_const(rows)) {
                    auto *row = new QListWidgetItem(list);
                    describe(row, entry);
                    if (children > 0) {
                        row->setData(RuleDelegate::Child, true);
                        row->setHidden(collapsed);
                        --children;
                    } else {
                        children = groups.value(entry.key()).size();
                        collapsed = !opened.contains(entry.key());
                    }
                    if (!row->isHidden() && !selected.isEmpty() && entry.key() == selected) list->setCurrentItem(row);
                }
                list->verticalScrollBar()->setValue(pos);
            }
            const auto on = std::count_if(rows.cbegin(), rows.cend(), [](const Entry &e) { return e.enabled; });
            disableAll->setText(on == 0 ? tr("Включить все") : tr("Выключить все"));
            disableAll->setToolTip(disableAll->text());
            disableAll->setEnabled(enabled && !adding && !rows.isEmpty());
            deleteAll->setEnabled(enabled && !adding && !rows.isEmpty());
            if (apps && !rows.isEmpty()) {
                qsizetype services = 0;
                for (const auto &children : std::as_const(groups)) services += children.size();
                count->setText(tr("приложений: %1 · служб: %2").arg(rows.size() - services).arg(services));
            } else count->setText(rows.isEmpty() ? QString() : tr("включено %1 из %2").arg(on).arg(rows.size()));
            fitHeading();
            list->setVisible(!rows.isEmpty());
            empty->setVisible(rows.isEmpty());
        }

        // What the user changes works at once: the server that runs starts again with the new lists. Changes that follow each other
        // closely share one start.
        void applySoon() {
            using State = Engine::ConnectionState;
            const auto state = Engine::host()->connection()->connectionState();
            if (state == State::Idle) return feedback(tr("Сохранено."));
            if (const int running = Session::RunningRouteId(); state == State::Running && running != shownId)
                return feedback(tr("Сохранено. Сейчас подключён сервер другой подписки, у неё свои списки. Эти сработают, когда вы подключитесь к серверу из выбранной."));
            feedback(tr("Сохранено. Применяем…"));
            isWaiting = true;
            applier->start(1200);
        }

        void applyNow() {
            using State = Engine::ConnectionState;
            auto *link = Engine::host()->connection();
            const auto state = link->connectionState();
            if (state == State::Idle) {
                isWaiting = false;
                return feedback(tr("Сохранено."));
            }
            if (state == State::Running) {
                if (!isWaiting) return feedback(tr("Сохранено и уже работает."));
                isWaiting = false;
                link->noteRestartNeeded(Engine::RestartReason::Routing); // a start that was under way may have read the old lists
                link->applyPendingRestart();
            }
            applier->start(400);
        }

        // byUser: not for services that were found by themselves. Those wait for the next start, or for «Применить».
        bool change(const std::function<bool(RouteProfile &)> &apply, bool byUser = true) {
            const auto profile = current();
            auto fail = [this](const QString &text) {
                refresh();
                feedback(text, true);
                return false;
            };
            if (!profile || profile->id != shownId || revision != Configs::dataManager->routesRepo->Revision())
                return fail(tr("Правила изменились в другом окне. Проверьте список и повторите."));
            if (const auto problem = issue(profile); !problem.isEmpty()) return fail(problem);
            auto copy = std::make_shared<RouteProfile>(*profile);
            if (!apply(*copy)) return fail(tr("Это правило изменила другая программа. Здесь его не поменять."));
            if (Engine::RouteService::Save(copy)) return fail(tr("Не удалось сохранить. Проверьте, есть ли место на диске."));
            refresh();
            if (byUser) applySoon();
            return true;
        }

        void setScope(bool split) {
            change([split](RouteProfile &profile) {
                profile.listFallback = split;
                profile.defaultOutboundID = split ? Configs::directID : Configs::proxyID;
                return true;
            });
        }

        // A whole tab can contain thousands of values in just a few rules.
        // Remove those rules in one pass, leaving the other tab and provider alone.
        void clearTab(RouteProfile &profile) const {
            profile.Rules.removeIf([this](const auto &rule) {
                if ((rule->outboundID == Configs::directID) != direct) return false;
                const auto field = ownedField(*rule);
                return !field.isEmpty() && field.startsWith("process_") == apps;
            });
        }

        void toggleCurrentList() {
            const bool enable = std::none_of(rows.cbegin(), rows.cend(), [](const Entry &e) { return e.enabled; });
            change([this, enable](RouteProfile &profile) {
                auto updated = rows;
                for (auto &entry : updated) entry.enabled = enable;
                clearTab(profile);
                return append(profile, updated, direct);
            });
        }

        void deleteCurrentList() {
            Fenosa::ask(this, apps ? tr("Удалить все приложения?") : tr("Удалить все сайты?"),
                        tr("Будут удалены все записи этой вкладки."), tr("Удалить"), true,
                        [this, id = shownId, rev = revision] {
                if (shownId != id || revision != rev) {
                    feedback(tr("Список изменился. Проверьте его и повторите."));
                    return;
                }
                change([this](RouteProfile &profile) {
                    clearTab(profile);
                    return true;
                });
            });
        }

        QString removedKey(int id) const {
            return (direct ? QStringLiteral("direct/") : QString()) + QString::number(id);
        }

        void modify(int index, bool erase) {
            if (index < 0 || index >= rows.size()) return;
            const auto entry = rows.at(index);
            auto batch = groups.value(entry.key());
            batch.prepend(entry);
            const bool enable = std::any_of(batch.cbegin(), batch.cend(), [](const Entry &e) { return !e.enabled; });
            const bool child = list->item(index)->data(RuleDelegate::Child).toBool();
            if (change([&](RouteProfile &profile) {
                QList<Entry> changed;
                for (auto e : std::as_const(batch)) {
                    if (!erase && e.enabled == enable) continue;
                    if (!remove(profile, e, direct)) return false;
                    e.enabled = enable;
                    changed.append(e);
                }
                return erase || append(profile, changed, direct);
            })) {
                if (erase) opened.remove(entry.key());
                if (erase && (child || (entry.attr == "process_path" && scanningProfile == shownId))) {
                    const auto key = removedKey(shownId);
                    auto paths = removedServices.value(key).toStringList();
                    if (entry.attr == "process_path") paths << entry.value;
                    else for (const auto &file : catalog.families.value(catalog.owner(entry)).helpers)
                        if (QFileInfo(file).fileName() == entry.value) paths << file;
                    paths.removeDuplicates();
                    removedServices.setValue(key, paths);
                    removedServices.sync();
                }
            }
        }

        enum class Scan { Display, Add };

        void scan(Scan mode, QList<Entry> input = {}, const QStringList &sources = {}) {
            const auto id = shownId;
            const auto rev = revision;
            const auto serial = ++scanSerial;
            const auto existing = rows;
            if (mode != Scan::Display) {
                adding = true;
                disableAll->setEnabled(false);
                deleteAll->setEnabled(false);
                if (scope) scope->setEnabled(false);
                feedback(tr("Ищем службы приложений…"));
                editor->setEnabled(false);
                list->setEnabled(false);
            }
            scanningProfile = id;
            const auto cached = installedCache;
            const bool incremental = mode == Scan::Add && indexedProfile == id && indexedAt.isValid() && indexedAt.elapsed() < 60000;
            const auto seed = incremental ? catalog : ProgramCatalog{};
            runOnNewThread([=, page = QPointer(this)] {
                const auto programs = !incremental || cached.isEmpty() ? installedApps() : cached;
                const auto found = catalogFor(incremental ? input : input + existing, sources, programs, seed);
                runOnUiThread([=] {
                    if (!page || serial != page->scanSerial) return;
                    page->adding = false;
                    page->scanningProfile = -1;
                    page->installedCache = programs;
                    if (page->shownId != id || page->revision != rev) {
                        page->refresh();
                        page->preparePrograms();
                        if (mode != Scan::Display) page->feedback(tr("Список изменился. Повторите добавление."), true);
                        return;
                    }
                    page->indexedProfile = id;
                    page->indexedAt.restart();
                    page->catalog = found;
                    const auto key = page->removedKey(id);
                    const auto excluded = page->removedServices.value(key).toStringList();
                    if (mode == Scan::Display) {
                        auto extra = found.missing(existing, QSet<QString>(excluded.begin(), excluded.end()));
                        extra.removeIf([](const Entry &e) {
                            return !Configs::RouteRule::check_value(e.attr, e.value).message.isEmpty();
                        });
                        if (!extra.isEmpty() && page->issue(page->current()).isEmpty()) {
                            page->change([&](RouteProfile &profile) { return append(profile, extra, page->direct); }, false);
                        } else page->refresh();
                        return;
                    }
                    auto items = found.expanded(input, existing);
                    items.removeIf([&](const Entry &e) {
                        if (!excluded.contains(e.value)) return false;
                        for (const auto &selected : input)
                            if (selected.key() == e.key()) return false;
                        return true;
                    });
                    if (page->add(items)) {
                        if (input.size() == 1 && page->process->text().trimmed() == input.first().value)
                            page->process->clear();
                    } else page->refresh();
                });
            });
        }

        bool add(const QList<Entry> &input) {
            QSet<QString> known;
            for (const auto &row : std::as_const(rows)) known.insert(row.key());
            QList<Entry> items;
            for (const auto &entry : input) {
                if (known.contains(entry.key())) continue;
                const auto problem = Configs::RouteRule::check_value(entry.attr, entry.value);
                if (!problem.message.isEmpty()) {
                    feedback(problem.message, true);
                    return false;
                }
                known.insert(entry.key());
                items.append(entry);
            }
            if (items.isEmpty()) {
                feedback(input.isEmpty() ? tr("Сначала впишите, что добавить.") : tr("Это уже есть в списке."), true);
                return false;
            }
            return change([&](RouteProfile &profile) {
                return append(profile, items, direct);
            });
        }

        void addTyped() {
            QList<Entry> input;
            if (apps) {
                const auto text = QDir::toNativeSeparators(process->text().trimmed());
                if (text.isEmpty() || text.contains("://") ||
                    ((text.contains('/') || text.contains('\\')) && !QDir::isAbsolutePath(text))) {
                    feedback(tr("Впишите имя программы, например chrome.exe, или полный путь к ней."), true);
                    return;
                }
                input.append({QDir::isAbsolutePath(text) ? "process_path" : "process_name", text});
                scan(Scan::Add, input);
            } else {
                const auto lines = sites->toPlainText().split('\n');
                for (qsizetype i = 0; i < lines.size(); ++i) {
                    if (lines.at(i).trimmed().isEmpty()) continue;
                    auto entry = site(lines.at(i), exact->isChecked());
                    if (entry.value.isEmpty()) {
                        feedback(tr("Строка %1 не похожа на адрес сайта. Подойдёт example.com, ссылка или IP-адрес.").arg(i + 1), true);
                        return;
                    }
                    input.append(entry);
                }
                if (add(input)) sites->clear();
            }
        }

        Fenosa::SavedPrograms savedPrograms() const {
            Fenosa::SavedPrograms saved;
            for (const auto &entry : rows) {
                if (entry.attr == "process_path") saved.files.insert(entry.value, entry.enabled);
                else if (entry.attr == "process_name") saved.names.insert(entry.value, entry.enabled);
                else if (entry.attr == "process_path_regex") saved.folders.insert(entry.value, entry.enabled);
            }
            return saved;
        }

        void pickRunning() {
            const int before = shownId;
            using Match = Fenosa::ProgramMatch;
            Fenosa::pickPrograms(this, savedPrograms(), [page = QPointer(this), before](Match match, const QStringList &values, const QStringList &paths) {
                if (!page) return;
                if (page->shownId != before) return page->feedback(tr("Правила изменились. Выберите программу ещё раз."), true);
                QList<Entry> input;
                for (const auto &value : values)
                    input.append({match == Match::Name ? "process_name" : match == Match::File ? "process_path" : "process_path_regex", value});
                page->scan(Scan::Add, input, paths);
            });
        }

        void pickInstalled() {
            const int before = shownId;
            QDialog dialog(this);
            Fenosa::dressDialog(&dialog);
            dialog.setWindowTitle(tr("Выбрать программы"));
            dialog.resize(560, 520);
            auto *layout = new QVBoxLayout(&dialog);
            layout->setContentsMargins(20, 18, 20, 18);
            layout->setSpacing(10);
            layout->addWidget(Fenosa::makeLabel(direct ? tr("Какие программы пускать без VPN?") : tr("Какие программы пускать через сервер?"), "heading"));
            auto *search = new QLineEdit;
            search->setPlaceholderText(tr("Найти программу"));
            search->setClearButtonEnabled(true);
            layout->addWidget(search);
            auto *items = new QListWidget;
            items->setTextElideMode(Qt::ElideMiddle);
            items->setIconSize(QSize(26, 26));
            items->setUniformItemSizes(true);
            items->setSelectionMode(QAbstractItemView::NoSelection);
            layout->addWidget(items, 1);
            auto *status = label({});
            layout->addWidget(status);
            auto *buttons = new QHBoxLayout;
            auto *cancel = new QPushButton(tr("Отмена"));
            auto *choose = new QPushButton(tr("Добавить"));
            choose->setObjectName("primary");
            choose->setDefault(true);
            choose->setEnabled(false);
            buttons->addStretch(1);
            buttons->addWidget(cancel);
            buttons->addWidget(choose);
            layout->addLayout(buttons);
            connect(choose, &QPushButton::clicked, &dialog, &QDialog::accept);
            connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
            const auto picked = [items] {
                QStringList paths;
                for (int i = 0; i < items->count(); ++i)
                    if (Fenosa::SavedPrograms::pending(items->item(i))) paths << items->item(i)->data(Qt::UserRole).toString();
                return paths;
            };
            connect(items, &QListWidget::itemChanged, &dialog, [=] {
                const auto n = picked().size();
                choose->setEnabled(n > 0);
                choose->setText(n > 0 ? tr("Добавить: %1").arg(n) : tr("Добавить"));
            });
            connect(items, &QListWidget::itemClicked, &dialog, [=](QListWidgetItem *item) {
                if (!item->flags().testFlag(Qt::ItemIsUserCheckable)) return;
                // A click on the box itself has already changed it.
                const QRect box = items->visualItemRect(item);
                if (items->viewport()->mapFromGlobal(QCursor::pos()).x() > box.x() + 36) item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
            });
            connect(search, &QLineEdit::textChanged, &dialog, [=](const QString &query) {
                for (int i = 0; i < items->count(); ++i) {
                    auto *item = items->item(i);
                    item->setHidden(!(item->text() + item->data(Qt::UserRole).toString()).contains(query.trimmed(), Qt::CaseInsensitive));
                }
            });
            const auto fill = [=, alive = QPointer<QDialog>(&dialog), page = QPointer(this)](const Installed &programs) {
                if (!page || !alive) return;
                page->installedCache = programs;
                const QSignalBlocker blocker(items);
                const auto saved = page->savedPrograms();
                for (const auto &[name, path] : programs) {
                    auto *item = new QListWidgetItem(name, items);
                    item->setData(Qt::UserRole, path);
                    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
                    item->setCheckState(Qt::Unchecked);
                    saved.mark(item, QFileInfo(path).fileName(), path);
                    item->setHidden(!(name + path).contains(search->text().trimmed(), Qt::CaseInsensitive));
                    item->setToolTip(Qt::convertFromPlainText(path));
                }
                status->setText(tr("Найдено: %1. Если нужной нет, выберите «Запущенные и файлы».").arg(programs.size()));
                auto *icons = new QTimer(items);
                icons->setSingleShot(true);
                connect(icons, &QTimer::timeout, items, [items, icons] {
                    const QSignalBlocker quiet(items);
                    int left = 3;
                    for (int i = items->indexAt(QPoint(2, 2)).row(); i >= 0 && i < items->count(); ++i) {
                        auto *item = items->item(i);
                        if (item->isHidden()) continue;
                        if (items->visualItemRect(item).top() >= items->viewport()->height()) break;
                        if (item->data(Qt::UserRole + 1).toBool()) continue;
                        if (left-- == 0) { icons->start(1); break; }
                        item->setData(Qt::UserRole + 1, true); // Missing files must not spin the timer.
                        const auto source = Fenosa::iconSource(item->data(Qt::UserRole).toString());
                        item->setIcon(Fenosa::programIcon(source));
                    }
                });
                connect(items->verticalScrollBar(), &QScrollBar::valueChanged, icons, [icons] { icons->start(0); });
                connect(search, &QLineEdit::textChanged, icons, [icons] { icons->start(0); });
                icons->start(0);
            };
            if (!installedCache.isEmpty()) fill(installedCache);
            else runOnNewThread([fill] {
                const auto programs = installedApps();
                runOnUiThread([fill, programs] { fill(programs); });
            });
            search->setFocus();
            if (dialog.exec() != QDialog::Accepted) return;
            if (shownId != before) return feedback(tr("Правила изменились. Выберите программу ещё раз."), true);
            QList<Entry> input;
            for (const auto &path : picked()) input.append({"process_path", path});
            scan(Scan::Add, input);
        }

        bool event(QEvent *event) override {
            // The tray can switch the routing profile while this page is open.
            if (event->type() == QEvent::WindowActivate) refreshIfStale();
            return QWidget::event(event);
        }

        void refreshIfStale() {
            if (!isVisible() || !Configs::dataManager || !Configs::dataManager->routesRepo) return;
            if (shownId == Session::RouteOfGroup(Configs::dataManager->settingsRepo->current_group) && revision == Configs::dataManager->routesRepo->Revision()) return;
            feedback({});
            refresh();
            preparePrograms();
        }

        void fitHeading() {
            // Reserve the entire line for the counts on narrow windows.
            const auto available = width() - panelWidth - columnGap;
            const auto actions = disableAll->sizeHint().width() + deleteAll->width();
            heading->setVisible(count->text().isEmpty() ||
                heading->sizeHint().width() + count->sizeHint().width() + actions + 4 * headerGap <= available);
        }

        void resizeEvent(QResizeEvent *event) override {
            QWidget::resizeEvent(event);
            fitHeading();
        }

        void showEvent(QShowEvent *event) override {
            QWidget::showEvent(event);
            feedback({});
            refresh();
            preparePrograms();
        }

        void preparePrograms() {
            if (!apps || adding || scanningProfile == shownId || shownId < 0) return;
            if (indexedProfile != shownId || !indexedAt.isValid() || indexedAt.elapsed() > 60000)
                scan(Scan::Display);
        }

        void expandGroup(int index, bool show) {
            const auto key = rows.at(index).key();
            if (show) opened.insert(key);
            else opened.remove(key);
            list->item(index)->setData(RuleDelegate::Expanded, show);
            for (int i = 1; i <= groups.value(key).size(); ++i) list->item(index+i)->setHidden(!show);
        }

        bool eventFilter(QObject *watched, QEvent *event) override {
            if (watched == list->viewport() && event->type() == QEvent::MouseButtonRelease) {
                const auto *mouse = static_cast<QMouseEvent *>(event);
                const auto index = list->indexAt(mouse->position().toPoint());
                if (index.isValid() && mouse->button() == Qt::LeftButton && list->isEnabled()) {
                    const QRect row = list->visualRect(index);
                    // After the view has finished with the click: both replace the rows.
                    if (RuleDelegate::binRect(row).contains(mouse->position())) act(index.row(), true);
                    else if (RuleDelegate::toggleRect(row).adjusted(-10, -14, 14, 14).contains(mouse->position())) act(index.row(), false);
                    else if (index.data(RuleDelegate::Parent).toBool())
                        expandGroup(index.row(), !index.data(RuleDelegate::Expanded).toBool());
                }
            }
            if (watched == list && event->type() == QEvent::KeyPress && list->currentRow() >= 0) {
                const int key = static_cast<QKeyEvent *>(event)->key();
                if ((key == Qt::Key_Right || key == Qt::Key_Left || key == Qt::Key_Return) &&
                    list->currentIndex().data(RuleDelegate::Parent).toBool()) {
                    expandGroup(list->currentRow(), key == Qt::Key_Right ||
                        (key == Qt::Key_Return && !list->currentIndex().data(RuleDelegate::Expanded).toBool()));
                    return true;
                }
                if (key == Qt::Key_Space || key == Qt::Key_Delete) {
                    act(list->currentRow(), key == Qt::Key_Delete);
                    return true;
                }
            }
            return QWidget::eventFilter(watched, event);
        }

        void act(int index, bool erase) {
            if (index < 0 || index >= rows.size()) return;
            QTimer::singleShot(0, this, [this, index, erase, id = shownId, key = rows.at(index).key()] {
                if (shownId == id && index < rows.size() && rows.at(index).key() == key) modify(index, erase);
            });
        }

    public:
        Page(bool isApps, bool bypass, QStackedWidget *headers, QWidget *parent) : QWidget(parent), apps(isApps), direct(bypass) {
            using namespace Fenosa;
            auto *columns = new QHBoxLayout(this);
            columns->setContentsMargins(0, 0, 0, 0);
            columns->setSpacing(columnGap);
            auto *layout = new QVBoxLayout;
            layout->setSpacing(10);
            columns->addLayout(layout, 3);

            auto *scroll = new QScrollArea;
            scroll->setFrameShape(QFrame::NoFrame);
            scroll->setWidgetResizable(true);
            scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            scroll->setFixedWidth(panelWidth);
            columns->addWidget(scroll);
            auto *panel = new QWidget;
            auto *controls = new QVBoxLayout(panel);
            controls->setContentsMargins(0, 0, 4, 0);
            controls->setSpacing(12);
            scroll->setWidget(panel);
            auto *card = new QFrame;
            card->setObjectName("card");
            auto *actions = new QVBoxLayout(card);
            actions->setContentsMargins(12, 12, 12, 12);
            actions->setSpacing(10);
            if (!direct) {
                scope = new Segments({{Glyph::Globe, tr("Все"), {}}, {Glyph::Check, tr("Только выбранные"), {}}}, tr("Режим VPN"));
                scope->setObjectName("changeScope");
                actions->addWidget(scope, 0, Qt::AlignHCenter);
                connect(scope, &Segments::picked, this, [this](int index) { setScope(index == 1); });
            } else {
                actions->addWidget(makeLabel(tr("Исключения"), "strong"));
            }
            hint = label({});
            actions->addWidget(hint);
            provider = new QPushButton(tr("Правила провайдера"));
            connect(provider, &QPushButton::clicked, this, &Page::showProvider);
            actions->addWidget(provider);
            controls->addWidget(card);

            editor = new QFrame;
            editor->setObjectName("card");
            auto *form = new QVBoxLayout(editor);
            form->setContentsMargins(12, 12, 12, 12);
            form->setSpacing(10);
            auto *addButton = new QPushButton(tr("Добавить"));
            if (apps) {
                form->addWidget(makeLabel(tr("Добавить приложение"), "strong"));
                auto *picker = new QVBoxLayout;
                picker->setSpacing(8);
                auto *installed = new PillButton(Glyph::Apps, tr("Выбрать из установленных"), true);
                auto *running = new PillButton(Glyph::Folder, tr("Запущенные и файлы"));
                installed->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
                running->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
                picker->addWidget(installed);
                picker->addWidget(running);
                form->addLayout(picker);
                connect(installed, &QAbstractButton::clicked, this, &Page::pickInstalled);
                connect(running, &QAbstractButton::clicked, this, &Page::pickRunning);
                auto *fields = new QVBoxLayout;
                fields->setSpacing(8);
                process = new QLineEdit;
                process->setPlaceholderText(tr("Имя или путь к программе"));
                process->setAccessibleName(tr("Имя программы или полный путь"));
                process->setClearButtonEnabled(true);
                connect(process, &QLineEdit::returnPressed, this, &Page::addTyped);
                fields->addWidget(process, 1);
                fields->addWidget(addButton);
                form->addLayout(fields);
            } else {
                form->addWidget(makeLabel(tr("Добавить сайты"), "strong"));
                addButton->setObjectName("primary");
                sites = new QPlainTextEdit;
                sites->setTabChangesFocus(true);
                sites->setPlaceholderText(tr("example.com\nПо одному адресу на строку. Можно вставить ссылки и IP."));
                sites->setAccessibleName(tr("Адреса сайтов, по одному на строку"));
                sites->setFixedHeight(fontMetrics().height() * 3 + 34);
                form->addWidget(sites);
                exact = new QCheckBox(tr("Без поддоменов"));
                exact->setToolTip(tr("Только сам адрес: example.com без mail.example.com"));
                form->addWidget(exact);
                form->addWidget(addButton);
            }
            for (auto *button : {provider, addButton}) {
                button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
                button->setFixedHeight(38);
            }
            connect(addButton, &QPushButton::clicked, this, &Page::addTyped);
            applier = new QTimer(this);
            applier->setSingleShot(true);
            connect(applier, &QTimer::timeout, this, &Page::applyNow);
            controls->addWidget(editor);
            message = label({});
            message->hide();
            controls->addWidget(message);
            controls->addStretch();

            auto *header = new QWidget;
            headers->addWidget(header);
            auto *bar = new QHBoxLayout(header);
            bar->setContentsMargins(0, 0, 0, 0);
            bar->setSpacing(headerGap);
            heading = makeLabel(tr("Список"), "heading");
            bar->addWidget(heading);
            count = makeLabel({}, "muted");
            bar->addWidget(count);
            bar->addStretch();
            disableAll = new QPushButton(tr("Выключить все"));
            disableAll->setObjectName("disableAll");
            connect(disableAll, &QPushButton::clicked, this, &Page::toggleCurrentList);
            bar->addWidget(disableAll);
            deleteAll = new GlyphButton(Glyph::Trash, tr("Удалить все"));
            deleteAll->setToolTip(apps ? tr("Удалить все приложения и их службы из этого списка") : tr("Удалить все сайты из этого списка"));
            connect(deleteAll, &GlyphButton::clicked, this, &Page::deleteCurrentList);
            bar->addWidget(deleteAll);
            list = new QListWidget;
            list->setAccessibleName(direct
                ? (apps ? tr("Приложения без VPN") : tr("Сайты без VPN"))
                : (apps ? tr("Приложения, которые идут через сервер") : tr("Сайты, которые идут через сервер")));
            list->setItemDelegate(new RuleDelegate(list));
            list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
            list->setUniformItemSizes(true);
            list->setMouseTracking(true);
            list->setMinimumHeight(80);
            list->installEventFilter(this);
            list->viewport()->installEventFilter(this);
            layout->addWidget(list, 1);
            empty = new QFrame;
            empty->setObjectName("card");
            auto *blank = new QVBoxLayout(empty);
            blank->setContentsMargins(24, 24, 24, 24);
            blank->setSpacing(4);
            blank->addStretch();
            emptyTitle = makeLabel(apps ? tr("Приложений пока нет") : tr("Сайтов пока нет"), "strong");
            emptyTitle->setAlignment(Qt::AlignCenter);
            blank->addWidget(emptyTitle);
            auto *more = label(direct ? tr("Добавьте исключение, чтобы подключаться без VPN.")
                                      : tr("Добавьте сюда приложения или сайты для подключения через VPN."));
            more->setAlignment(Qt::AlignCenter);
            blank->addWidget(more);
            blank->addStretch();
            layout->addWidget(empty, 1);

            connect(Engine::EngineEvents::instance(), &Engine::EngineEvents::routesChanged, this, [this] { refreshIfStale(); });
            connect(Engine::EngineEvents::instance(), &Engine::EngineEvents::settingsChanged, this, [this] { refreshIfStale(); });
            connect(Engine::host()->connection(), &Engine::ConnectionManager::statusChanged, this, [this] { refreshIfStale(); });
            if (apps) {
                QTimer::singleShot(0, this, [this] {
                    if (!isVisible()) {
                        refresh();
                        preparePrograms();
                    }
                });
            }
            connect(Theme::instance(), &Theme::changed, list, [this] { list->viewport()->update(); });
        }
    };
}

QWidget *makeFenosaRoutes(bool viaVpn, QWidget *parent) {
    using namespace Fenosa;
    auto *root = new QWidget(parent);
    auto *outer = new QHBoxLayout(root);
    outer->setContentsMargins(24, 12, 24, 16);
    auto *column = new QWidget(root);
    column->setMaximumWidth(1180);
    outer->addWidget(column, 1);
    auto *layout = new QVBoxLayout(column);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);
    auto *kind = new Segments({{Glyph::Apps, QObject::tr("Приложения"), {}}, {Glyph::Globe, QObject::tr("Сайты"), {}}},
                              QObject::tr("Тип правила"));
    auto *kindRow = new QHBoxLayout;
    kindRow->setSpacing(FenosaRouting::columnGap);
    auto *headers = new QStackedWidget(column);
    headers->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    kindRow->addWidget(headers, 1);
    auto *selector = new QWidget(column);
    selector->setFixedWidth(FenosaRouting::panelWidth);
    auto *align = new QHBoxLayout(selector);
    align->setContentsMargins(0, 0, 4, 0);
    align->addWidget(kind, 0, Qt::AlignCenter);
    kindRow->addWidget(selector);
    layout->addLayout(kindRow);
    auto *pages = new QStackedWidget(column);
    pages->addWidget(new FenosaRouting::Page(true, !viaVpn, headers, pages));
    pages->addWidget(new FenosaRouting::Page(false, !viaVpn, headers, pages));
    layout->addWidget(pages, 1);
    QObject::connect(pages, &QStackedWidget::currentChanged, headers, &QStackedWidget::setCurrentIndex);
    QObject::connect(kind, &Segments::picked, pages, [kind, pages](int index) {
        kind->setCurrent(index);
        pages->setCurrentIndex(index);
    });
    return root;
}
