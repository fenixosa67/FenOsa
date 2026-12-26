// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/ProgramPicker.h"

#include "include/api/RPC.h"
#include "include/base/Threads.h"
#include "include/configs/ProcessRules.h"
#include "include/database/DatabaseManager.h"
#include "include/database/TrafficStatsRepo.h"
#include "include/ui/fenosa/Dialogs.h"
#include "include/ui/fenosa/Files.h"
#include "include/ui/fenosa/Widgets.h"

#include <QCheckBox>
#include <QDateTime>
#include <QDialog>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include "include/ui/fenosa/ProgramIcon.h"
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHash>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QScrollBar>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

#ifdef Q_OS_WIN
#include "include/sys/windows/guihelper.h"
#endif

namespace Fenosa {
    void SavedPrograms::mark(QListWidgetItem *item, const QString &name, const QString &path,
                             std::optional<ProgramMatch> mode) const {
        // Initially show membership regardless of how the rule was added. An explicit
        // change of matching mode still permits creating a different rule.
        std::optional<bool> enabled;
        const auto lookup = [&](ProgramMatch kind, const auto &rules, const QString &key) {
            if (mode && *mode != kind) return;
            if (auto it = rules.constFind(key); it != rules.cend())
                enabled = enabled.value_or(false) || it.value();
        };
        lookup(ProgramMatch::File, files, path);
        lookup(ProgramMatch::Name, names, name);
        if (!folders.isEmpty() && !path.isEmpty())
            lookup(ProgramMatch::Folder, folders, Configs::ProcessRules::FolderPattern(path));
        if (!enabled.has_value()) return;
        auto title = item->text();
        const auto end = title.indexOf(u'\n');
        title.insert(end < 0 ? title.size() : end, *enabled ? QObject::tr("   ·   Уже добавлено")
                                                           : QObject::tr("   ·   В списке · выключено"));
        item->setText(title);
        item->setCheckState(Qt::Checked);
        item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
    }

    bool SavedPrograms::pending(const QListWidgetItem *item) {
        return item->flags().testFlag(Qt::ItemIsUserCheckable) && item->checkState() == Qt::Checked;
    }

    namespace {
        struct Program {
            QString name;
            QString path;
            QString service; // of Windows, hosted by this program
            QString remark;  // why a rule for it may not do what is expected
            qint64 lastOnline = 0; // seconds since 1970; 0: never
            int running = 0;
            bool online = false;
            bool byHand = false; // chosen as a file

            bool operator==(const Program &) const = default;

            // Nobody looks for these in a list of programs, unless they have been on the network.
            bool belongsToSystem() const {
                if (byHand || online || lastOnline > 0) return false;
                return path.isEmpty() || !service.isEmpty() || Configs::ProcessRules::IsSystemProgram(path);
            }

            QString value(ProgramMatch match) const {
                switch (match) {
                    case ProgramMatch::Name: return name;
                    case ProgramMatch::File: return path;
                    case ProgramMatch::Folder: return path.isEmpty() ? QString() : Configs::ProcessRules::FolderPattern(path);
                }
                return {};
            }
        };

        struct Found {
            QList<Program> programs;
            QString problem;
        };

        QString text(const std::optional<std::string> &value) { return QString::fromStdString(value.value_or("")); }

        // Gathers a program from the places that know something about it.
        class Collector {
        public:
            Program *take(const QString &name, const QString &path) {
                if (name.isEmpty()) return nullptr;
                const QString key = path.isEmpty() ? name : path + QChar(0);
                const auto known = m_index.constFind(key);
                if (known != m_index.cend()) return &m_programs[*known];
                m_index.insert(key, m_programs.size());
                m_programs.append({.name = name, .path = path});
                return &m_programs.last();
            }

            QList<Program> sorted() && {
                std::ranges::sort(m_programs, [](const Program &a, const Program &b) {
                    if (a.online != b.online) return a.online;
                    if (a.lastOnline != b.lastOnline) return a.lastOnline > b.lastOnline;
                    const int order = a.name.compare(b.name, Qt::CaseInsensitive);
                    return order != 0 ? order < 0 : a.path < b.path;
                });
                return std::move(m_programs);
            }

        private:
            QHash<QString, qsizetype> m_index;
            QList<Program> m_programs;
        };

        // A worker thread: the core may take a while.
        Found findPrograms() {
            Collector all;
            QString problem;
            if (API::defaultClient == nullptr || !API::defaultClient->IsConnected()) {
                problem = QObject::tr("Ядро ещё не запущено, поэтому показаны только программы, которые уже выходили в сеть.");
            } else {
                const auto connections = API::defaultClient->QueryConnections();
                const qint64 now = QDateTime::currentSecsSinceEpoch();
                for (const auto &open : connections.active) {
                    if (auto *program = all.take(text(open.process), text(open.process_path))) {
                        program->online = true;
                        program->lastOnline = now;
                    }
                }
                for (const auto &closed : connections.closed) {
                    if (auto *program = all.take(text(closed.process), text(closed.process_path)))
                        program->lastOnline = std::max<qint64>(program->lastOnline, closed.closed_at.value_or(0) / 1000);
                }
                bool answered = false;
                const auto reply = API::defaultClient->ListProcesses(&answered);
                for (const auto &process : reply.processes) {
                    auto *program = all.take(text(process.name), text(process.path));
                    if (program == nullptr) continue;
                    ++program->running;
                    if (const auto service = text(process.service); !service.isEmpty()) program->service = service;
                }
                if (!answered) problem = QObject::tr("Ядро не ответило, поэтому список неполный.");
                else if (const auto error = text(reply.error); !error.isEmpty())
                    problem = QObject::tr("Часть программ прочитать не удалось: %1").arg(error);
            }
            for (const auto &seen : Configs::dataManager->trafficStatsRepo->GetAllAppMeta()) {
                if (seen.last_path.isEmpty()) continue;
                if (auto *program = all.take(seen.process_name, seen.last_path))
                    program->lastOnline = std::max(program->lastOnline, seen.last_seen);
            }

            Found found{std::move(all).sorted(), problem};
            // The core compares letter by letter; from now on a typed value can be put right.
            QStringList names, paths;
            for (const auto &program : std::as_const(found.programs)) {
                names.append(program.name);
                paths.append(program.path);
            }
            Configs::ProcessRules::Learn(names, paths);
            return found;
        }

        // Only the UI thread touches this snapshot. A picker opened during a warm-up
        // or a previous dialog's refresh can use that same in-flight query.
        struct ProgramSnapshot {
            Found result;
            QElapsedTimer age;
            bool pending = false;
            QList<std::function<void(const Found &)>> waiting;

            void refresh(std::function<void(const Found &)> ready = {}) {
                if (ready) waiting.append(std::move(ready));
                if (pending) return;
                pending = true;
                runOnNewThread([this] {
                    auto found = findPrograms();
                    runOnUiThread([this, found = std::move(found)] {
                        result = found;
                        age.start();
                        pending = false;
                        const auto callbacks = std::exchange(waiting, {});
                        for (const auto &callback : callbacks) callback(result);
                    });
                });
            }
        };
        ProgramSnapshot snapshot;

        QString describe(const Program &program) {
            QStringList parts;
            if (program.online) parts.append(QObject::tr("сейчас в сети"));
            else if (program.lastOnline > 0) parts.append(QObject::tr("в сети %1").arg(agoText(program.lastOnline)));
            else if (program.running > 0) parts.append(QObject::tr("запущена"));
            if (!program.service.isEmpty()) parts.append(QObject::tr("служба %1").arg(program.service));
            if (!program.path.isEmpty()) parts.append(program.path);
            return parts.join(QStringLiteral(" · "));
        }

        // The file that will really connect when this one is started.
        Program fromFile(const QString &chosen) {
            Program program;
            program.byHand = true;
#if defined(Q_OS_WIN)
            const QString real = Windows_FinalPath(chosen);
            program.path = real.isEmpty() ? QDir::toNativeSeparators(QFileInfo(chosen).absoluteFilePath()) : real;
#else
            QString file = chosen;
#if defined(Q_OS_MACOS)
            if (QFileInfo(file).isDir()) {
                const QSettings bundle(file + QStringLiteral("/Contents/Info.plist"), QSettings::NativeFormat);
                if (const auto inside = bundle.value(QStringLiteral("CFBundleExecutable")).toString(); !inside.isEmpty()) {
                    file += QStringLiteral("/Contents/MacOS/") + inside;
                }
            }
#endif
            const QFileInfo info(file);
            const QString real = info.canonicalFilePath();
            program.path = real.isEmpty() ? info.absoluteFilePath() : real;
            if (QFile script(program.path); script.open(QIODevice::ReadOnly) && script.read(2) == "#!")
                program.remark = QObject::tr("Это сценарий: в сеть выходит программа, которая его выполняет.");
#endif
            program.name = QFileInfo(program.path).fileName();
            return program;
        }

        class Picker final : public QDialog {
        public:
            Picker(QWidget *parent, SavedPrograms saved, ProgramsChosen chosen)
                : QDialog(parent), m_saved(std::move(saved)), m_chosen(std::move(chosen)) {
                setAttribute(Qt::WA_DeleteOnClose);
                setWindowTitle(QObject::tr("Выбрать программы"));
                dressDialog(this);
                auto *box = new QVBoxLayout(this);
                box->setContentsMargins(20, 18, 20, 18);
                box->setSpacing(10);
                box->addWidget(makeLabel(QObject::tr("Какие программы добавить?"), "heading", this));

                m_search = new QLineEdit(this);
                m_search->setPlaceholderText(QObject::tr("Найти программу"));
                m_search->setAccessibleName(m_search->placeholderText());
                m_search->setClearButtonEnabled(true);
                box->addWidget(m_search);

                m_list = new QListWidget(this);
                m_list->setAccessibleName(QObject::tr("Программы"));
                m_list->setIconSize({24, 24});
                m_list->setTextElideMode(Qt::ElideMiddle);
                m_list->setUniformItemSizes(true);
                m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
                box->addWidget(m_list, 1);

                m_system = new QCheckBox(QObject::tr("Показывать службы и программы системы"), this);
                box->addWidget(m_system);

                auto *by = new QHBoxLayout;
                by->addWidget(makeLabel(QObject::tr("Узнавать"), "muted", this));
                m_match = new Segments({{Glyph::Apps, QObject::tr("По имени"), QObject::tr("Где бы программа ни была установлена")},
                                        {Glyph::Link, QObject::tr("По файлу"), QObject::tr("Только этот файл")},
                                        {Glyph::Folder, QObject::tr("По папке"), QObject::tr("Всё, что лежит в папке программы")}},
                                       QObject::tr("Как узнавать программу"), false, this);
                by->addWidget(m_match);
                by->addStretch(1);
                box->addLayout(by);

                m_note = makeLabel({}, "muted", this);
                m_note->setWordWrap(true);
                box->addWidget(m_note);

                auto *row = new QHBoxLayout;
                row->setSpacing(10);
                auto *file = new QPushButton(QObject::tr("Выбрать файл…"), this);
                auto *again = new QPushButton(QObject::tr("Обновить"), this);
                auto *no = new QPushButton(QObject::tr("Отмена"), this);
                m_add = new QPushButton(QObject::tr("Добавить"), this);
                m_add->setObjectName("primary");
                m_add->setDefault(true);
                row->addWidget(file);
                row->addWidget(again);
                row->addStretch(1);
                row->addWidget(no);
                row->addWidget(m_add);
                box->addLayout(row);

                connect(m_search, &QLineEdit::textChanged, this, [this] { filter(); });
                connect(m_system, &QCheckBox::toggled, this, [this] { fill(ticked()); });
                connect(m_list, &QListWidget::itemChanged, this, [this] { explain(); });
                connect(m_match, &Segments::picked, this, [this](int index) {
                    m_match->setCurrent(index);
                    m_explicitMode = static_cast<ProgramMatch>(index);
                    fill(ticked());
                });
                connect(file, &QPushButton::clicked, this, [this] { chooseFile(); });
                connect(again, &QPushButton::clicked, this, [this] { load(); });
                connect(no, &QPushButton::clicked, this, &QDialog::reject);
                connect(m_add, &QPushButton::clicked, this, [this] {
                    QStringList paths;
                    const auto picked = values(&paths);
                    if (picked.isEmpty()) return;
                    const auto match = static_cast<ProgramMatch>(m_match->current());
                    accept();
                    m_chosen(match, picked, paths);
                });
                m_icons.setSingleShot(true);
                connect(&m_icons, &QTimer::timeout, this, [this] { loadIcons(); });
                connect(m_list->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { m_icons.start(0); });
                const QSize room = screen()->availableGeometry().size();
                resize(std::min(640, room.width() - 40), std::min(600, room.height() - 60));
                if (snapshot.age.isValid()) show(snapshot.result);
                if (!snapshot.age.isValid() || snapshot.age.elapsed() >= 3000 || !snapshot.result.problem.isEmpty()) load();
            }

        private:
            void load() {
                const int request = ++m_request;
                if (m_programs.isEmpty()) explain();
                snapshot.refresh([self = QPointer(this), request](const Found &found) {
                    if (self && self->m_request == request) self->show(found);
                });
            }

            void resizeEvent(QResizeEvent *event) override {
                QDialog::resizeEvent(event);
                m_icons.start(0);
            }

            using QDialog::show;
            void show(const Found &found) {
                if (m_programs == found.programs && m_problem == found.problem && !m_programs.isEmpty()) return;
                const int scroll = m_list->verticalScrollBar()->value();
                const auto kept = ticked();
                auto programs = found.programs;
                for (const auto &old : kept) {
                    const auto same = std::ranges::find_if(programs, [&old](const Program &p) { return p.path == old.path && p.name == old.name; });
                    if (same == programs.end()) programs.prepend(old);
                }
                m_programs = programs;
                m_problem = found.problem;
                fill(kept);
                m_list->verticalScrollBar()->setValue(scroll);
            }

            void fill(const QList<Program> &on) {
                const QSignalBlocker quiet(m_list);
                m_list->clear();
                m_visible.clear();
                for (int i = 0; i < m_programs.size(); ++i) {
                    const auto &program = m_programs.at(i);
                    const bool isOn = std::ranges::any_of(on, [&](const Program &p) { return p.path == program.path && p.name == program.name; });
                    if (!isOn && !m_system->isChecked() && program.belongsToSystem()) continue;
                    m_visible.append(i);
                    auto *item = new QListWidgetItem(program.name + u'\n' + describe(program), m_list);
                    if (const auto icon = m_iconCache.constFind(iconSource(program.path)); icon != m_iconCache.cend())
                        item->setIcon(icon.value());
                    item->setToolTip(program.path.isEmpty() ? QObject::tr("Где лежит программа, узнать не удалось.") : program.path);
                    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
                    item->setCheckState(isOn ? Qt::Checked : Qt::Unchecked);
                    m_saved.mark(item, program.name, program.path, m_explicitMode);
                }
                filter();
            }

            // Native icon lookup can be slow. Resolve only the viewport, a few icons
            // per event-loop turn, even when the process list has thousands of rows.
            void loadIcons() {
                if (!m_list->isVisible()) return;
                const QSignalBlocker quiet(m_list);
                const auto first = m_list->indexAt(QPoint(2, 2));
                if (!first.isValid()) return;
                int left = 3;
                for (int row = first.row(); row < m_list->count(); ++row) {
                    if (m_list->isRowHidden(row)) continue;
                    auto *item = m_list->item(row);
                    if (m_list->visualItemRect(item).top() >= m_list->viewport()->height()) break;
                    const auto &path = m_programs.at(m_visible.at(row)).path;
                    if (path.isEmpty() || !item->icon().isNull()) continue;
                    const auto shown = iconSource(path);
                    auto icon = m_iconCache.constFind(shown);
                    if (icon == m_iconCache.cend()) {
                        if (left-- == 0) {
                            m_icons.start(0);
                            break;
                        }
                        icon = m_iconCache.insert(shown, programIcon(shown));
                    }
                    item->setIcon(icon.value());
                }
            }

            void filter() {
                const auto wanted = m_search->text().trimmed();
                for (int row = 0; row < m_list->count(); ++row) {
                    const auto &program = m_programs.at(m_visible.at(row));
                    const bool isOn = SavedPrograms::pending(m_list->item(row));
                    const bool fits = wanted.isEmpty() || program.name.contains(wanted, Qt::CaseInsensitive)
                                      || program.path.contains(wanted, Qt::CaseInsensitive) || program.service.contains(wanted, Qt::CaseInsensitive);
                    const bool hide = !isOn && !fits;
                    if (m_list->isRowHidden(row) != hide) m_list->setRowHidden(row, hide);
                }
                if (m_list->count() > 0) m_icons.start(0);
                explain();
            }

            QList<Program> ticked() const {
                QList<Program> on;
                for (int row = 0; row < m_list->count(); ++row)
                    if (SavedPrograms::pending(m_list->item(row))) on.append(m_programs.at(m_visible.at(row)));
                return on;
            }

            QStringList values(QStringList *paths = nullptr) const {
                QStringList found;
                for (const auto &program : ticked()) {
                    const auto value = program.value(static_cast<ProgramMatch>(m_match->current()));
                    if (value.isEmpty()) continue;
                    const auto index = found.indexOf(value);
                    if (index < 0) {
                        found.append(value);
                        if (paths) paths->append(program.path);
                    } else if (paths && paths->at(index).isEmpty()) {
                        (*paths)[index] = program.path;
                    }
                }
                return found;
            }

            void explain() {
                using namespace Configs;
                const auto match = static_cast<ProgramMatch>(m_match->current());
                QStringList notes;
                if (!m_problem.isEmpty()) notes.append(m_problem);
                for (const auto &program : ticked()) {
                    if (!program.remark.isEmpty() && match != ProgramMatch::Folder) notes.append(program.remark);
                    if (ProcessRules::IsSharedHost(program.name))
                        notes.append(QObject::tr("%1 запускает много разных программ: правило затронет их все.").arg(program.name));
                    if (match == ProgramMatch::Name) continue;
                    if (program.path.isEmpty()) {
                        notes.append(QObject::tr("Где лежит %1, неизвестно: выберите «По имени».").arg(program.name));
                    } else if (match == ProgramMatch::File) {
                        if (ProcessRules::HasVersionedFolder(program.path))
                            notes.append(QObject::tr("В пути %1 есть номер версии: после обновления правило перестанет работать.").arg(program.name));
                    } else {
                        QString folder;
                        ProcessRules::FolderPattern(program.path, &folder);
                        if (ProcessRules::IsSharedFolder(folder))
                            notes.append(QObject::tr("В папке %1 много других программ: правило затронет их все.").arg(folder));
                    }
                }
                notes.removeDuplicates();
                m_note->setText(notes.first(std::min<qsizetype>(notes.size(), 3)).join(u'\n'));
                m_note->setVisible(!notes.isEmpty());
                m_add->setEnabled(!values().isEmpty());
            }

            void chooseFile() {
#if defined(Q_OS_WIN)
                const QString folder = qEnvironmentVariable("ProgramFiles"), kinds = QObject::tr("Программы (*.exe);;Все файлы (*)");
#elif defined(Q_OS_MACOS)
                const QString folder = QStringLiteral("/Applications"), kinds = QObject::tr("Программы (*.app);;Все файлы (*)");
#else
                const QString folder = QStringLiteral("/usr/bin"), kinds;
#endif
                chooseFiles(this, QObject::tr("Выбрать программу"), kinds, false, [self = QPointer(this)](const QStringList &files) {
                    if (self != nullptr) self->take(fromFile(files.first()));
                }, folder);
            }

            void take(const Program &program) {
                auto on = ticked();
                m_programs.removeIf([&](const Program &p) { return p.path == program.path; });
                m_programs.prepend(program);
                on.append(program);
                fill(on);
                m_list->scrollToTop();
            }

            SavedPrograms m_saved;
            std::optional<ProgramMatch> m_explicitMode;
            ProgramsChosen m_chosen;
            QLineEdit *m_search;
            QListWidget *m_list;
            QCheckBox *m_system;
            Segments *m_match;
            QLabel *m_note;
            QPushButton *m_add;
            QList<Program> m_programs;
            QList<int> m_visible; // materialise system processes only on request
            QString m_problem;
            QTimer m_icons;
            QHash<QString, QIcon> m_iconCache;
            int m_request = 0;
        };
    }

    void warmProgramPicker() {
        snapshot.refresh();
    }

    void pickPrograms(QWidget *parent, SavedPrograms saved, ProgramsChosen chosen) {
        (new Picker(parent, std::move(saved), std::move(chosen)))->open();
    }
} // namespace Fenosa
