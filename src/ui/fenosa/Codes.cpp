// FenOsa · 2026-12-23 · GPL-3.0
#include "include/ui/fenosa/Settings.h"

#include "include/database/DatabaseManager.h"
#include "include/database/OtpProfilesRepo.h"
#include "include/ui/fenosa/Dialogs.h"
#include "include/ui/fenosa/Documents.h"
#include "include/ui/fenosa/Files.h"
#include "include/ui/fenosa/Sheet.h"
#include "include/ui/fenosa/Widgets.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QTimer>

namespace Fenosa {
    namespace {
        constexpr int kCodeRowHeight = 60;

        Configs::OtpProfilesRepo *codesRepo() { return Configs::dataManager->otpProfilesRepo.get(); }

        // 123 456: easier to read and to type.
        QString inTwoParts(const QString &code) {
            if (code.size() < 6) return code;
            const auto half = code.size() / 2;
            return code.left(half) + QChar(0x2009) + code.mid(half);
        }

        // Name, code, and how long the code will do.
        class CodeRow final : public QStyledItemDelegate {
        public:
            using QStyledItemDelegate::QStyledItemDelegate;

            [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return {200, kCodeRowHeight}; }

            void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
                const auto profile = codesRepo()->GetOtpProfile(index.data(Qt::UserRole).toInt());
                if (profile == nullptr) return;
                const auto &c = colors();
                p->save();
                p->setRenderHint(QPainter::Antialiasing);
                const QRectF row = QRectF(option.rect).adjusted(1, 2, -1, -2);
                const bool selected = option.state.testFlag(QStyle::State_Selected);
                const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
                p->setPen(Qt::NoPen);
                p->setBrush(selected ? c.accentSoft : hovered ? c.hover : c.surface);
                p->drawRoundedRect(row, 10, 10);

                const bool timed = profile->type == OTP::Type::TOTP;
                const QRectF dial(row.right() - 36, row.center().y() - 10, 20, 20);
                if (timed) {
                    const int left = profile->SecondsRemaining();
                    p->setBrush(Qt::NoBrush);
                    p->setPen(QPen(c.stroke, 2.4));
                    p->drawEllipse(dial);
                    p->setPen(QPen(left <= 5 ? c.bad : c.accent, 2.4, Qt::SolidLine, Qt::RoundCap));
                    p->drawArc(dial, 90 * 16, int(360 * 16 * double(left) / std::max(1, profile->period)));
                }

                p->setFont(font(21, QFont::DemiBold, true));
                p->setPen(c.accentText);
                const auto code = inTwoParts(profile->CurrentCode());
                const qreal codeWidth = p->fontMetrics().horizontalAdvance(code);
                const QRectF codeRect(dial.left() - 14 - codeWidth, row.top(), codeWidth + 2, row.height());
                p->drawText(codeRect, Qt::AlignVCenter | Qt::AlignLeft, code);

                const qreal textWidth = codeRect.left() - row.left() - 28;
                const bool twoLines = !profile->issuer.isEmpty() && !profile->name.isEmpty();
                const auto line = [&](const QRectF &where, const QString &text) {
                    p->drawText(where, Qt::AlignVCenter | Qt::AlignLeft, p->fontMetrics().elidedText(text, Qt::ElideRight, int(textWidth)));
                };
                p->setFont(font(14, QFont::DemiBold));
                p->setPen(c.text);
                const QRectF whole(row.left() + 14, row.top(), textWidth, row.height());
                line(twoLines ? whole.adjusted(0, 8, 0, -row.height() / 2) : whole, twoLines ? profile->issuer : profile->DisplayName());
                if (twoLines) {
                    p->setFont(font(12.5));
                    p->setPen(c.muted);
                    line(whole.adjusted(0, row.height() / 2, 0, -8), profile->name);
                }
                p->restore();
            }
        };

        class Codes final : public QObject {
        public:
            explicit Codes(Sheet *sheet) : QObject(sheet), m_sheet(sheet) {
                m_input = sheet->field(tr("Новый код"), {}, tr("Ссылка otpauth://… или секретный ключ"));
                m_input->setClearButtonEnabled(true);
                auto *add = sheet->button(tr("Добавить"));
                auto *paste = sheet->button(tr("Из буфера обмена"));
                auto *file = sheet->button(tr("Из файла или картинки…"));
                connect(m_input, &QLineEdit::returnPressed, this, [this] { addTyped(); });
                connect(add, &QPushButton::clicked, this, [this] { addTyped(); });
                connect(paste, &QPushButton::clicked, this, [this] { addCopied(); });
                connect(file, &QPushButton::clicked, this, [this] { addFiles(); });

                m_empty = sheet->hint(tr("Пока пусто. Добавьте ключ, который показал сайт при включении входа с кодом: ссылкой, текстом или картинкой с QR-кодом."));
                m_list = new QListWidget(sheet);
                m_list->setAccessibleName(tr("Одноразовые коды"));
                m_list->setItemDelegate(new CodeRow(m_list));
                m_list->setMouseTracking(true);
                m_list->setUniformItemSizes(true);
                m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
                m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
                m_list->setContextMenuPolicy(Qt::CustomContextMenu);
                m_list->setMinimumHeight(kCodeRowHeight * 4);
                sheet->add(m_list, 1);
                connect(m_list, &QListWidget::itemClicked, this, [this](const QListWidgetItem *item) { copy(idOf(item)); });
                connect(m_list, &QListWidget::itemActivated, this, [this](const QListWidgetItem *item) { copy(idOf(item)); });
                connect(m_list, &QWidget::customContextMenuRequested, this, [this](const QPoint &at) { showMenu(at); });

                auto *clock = new QTimer(this);
                connect(clock, &QTimer::timeout, this, [this] {
                    m_list->viewport()->update();
                    describe();
                });
                clock->start(1000);
                read();
            }

        private:
            static int idOf(const QListWidgetItem *item) { return item != nullptr ? item->data(Qt::UserRole).toInt() : -1; }

            void read(int select = -1) {
                m_list->clear();
                for (const auto &profile : codesRepo()->GetAllOtpProfiles()) {
                    auto *item = new QListWidgetItem(m_list);
                    item->setData(Qt::UserRole, profile->id);
                    if (profile->id == select) m_list->setCurrentItem(item);
                }
                m_list->setVisible(m_list->count() > 0);
                m_empty->setVisible(m_list->count() == 0);
                describe();
            }

            // What a screen reader says; the rows are painted.
            void describe() {
                for (int i = 0; i < m_list->count(); ++i) {
                    const auto profile = codesRepo()->GetOtpProfile(idOf(m_list->item(i)));
                    if (profile != nullptr) m_list->item(i)->setData(Qt::AccessibleTextRole, tr("%1, код %2").arg(profile->DisplayName(), profile->CurrentCode()));
                }
            }

            void copy(int id) {
                const auto profile = codesRepo()->GetOtpProfile(id);
                if (profile == nullptr) return;
                const auto code = profile->CurrentCode();
                if (code.isEmpty()) return m_sheet->say(tr("Не удалось получить код: %1").arg(profile->Validate()));
                QGuiApplication::clipboard()->setText(code);
                m_sheet->say(tr("Код для «%1» скопирован.").arg(profile->DisplayName()), false);
                if (profile->type != OTP::Type::HOTP) return;
                // Such a code works once; the next one is made from the next number.
                ++profile->counter;
                codesRepo()->Save(profile);
            }

            void showMenu(const QPoint &at) {
                const int id = idOf(m_list->itemAt(at));
                const auto profile = codesRepo()->GetOtpProfile(id);
                if (profile == nullptr) return;
                auto *menu = makeMenu(m_list);
                menu->addAction(tr("Скопировать код"), this, [this, id] { copy(id); });
                menu->addAction(tr("Переименовать…"), this, [this, id] { rename(id); });
                menu->addAction(tr("Скопировать ссылку с ключом"), this, [this, id] {
                    const auto profile = codesRepo()->GetOtpProfile(id);
                    if (profile == nullptr) return;
                    QGuiApplication::clipboard()->setText(profile->ExportToLink());
                    m_sheet->say(tr("Ссылка скопирована. По ней любой получит такие же коды: никому её не отправляйте."), false);
                });
                menu->addSeparator();
                menu->addAction(tr("Удалить…"), this, [this, id] { askToDelete(id); });
                menu->popup(m_list->viewport()->mapToGlobal(at));
            }

            void rename(int id) {
                const auto profile = codesRepo()->GetOtpProfile(id);
                if (profile == nullptr) return;
                auto *sheet = new Sheet(m_sheet, tr("Название кода"));
                auto *issuer = sheet->field(tr("Сайт или программа"), profile->issuer);
                auto *name = sheet->field(tr("Учётная запись"), profile->name);
                sheet->saveWith([this, id, issuer, name]() -> QString {
                    const auto profile = codesRepo()->GetOtpProfile(id);
                    if (profile == nullptr) return tr("Этого кода больше нет.");
                    if (issuer->text().trimmed().isEmpty() && name->text().trimmed().isEmpty()) return tr("Введите название.");
                    profile->issuer = issuer->text().trimmed();
                    profile->name = name->text().trimmed();
                    if (!codesRepo()->Save(profile)) return tr("Не удалось сохранить название.");
                    read(id);
                    return {};
                });
                sheet->present();
            }

            void askToDelete(int id) {
                const auto profile = codesRepo()->GetOtpProfile(id);
                if (profile == nullptr) return;
                ask(m_sheet, tr("Удалить «%1»?").arg(profile->DisplayName()),
                    tr("Восстановить ключ нельзя. Если вход с кодом на этом сайте ещё включён, без ключа вы туда не попадёте."), tr("Удалить"), true, [this, id] {
                        codesRepo()->DeleteOtpProfile(id);
                        read();
                        m_sheet->say(tr("Код удалён."), false);
                    });
            }

            // --- Adding

            void addTyped() {
                const auto text = m_input->text().trimmed();
                if (text.isEmpty()) return m_sheet->say(tr("Вставьте ссылку или секретный ключ."));
                if (addAll({text})) m_input->clear();
            }

            void addCopied() {
                const auto *data = QGuiApplication::clipboard()->mimeData();
                if (data != nullptr && data->hasImage()) {
                    const auto codes = readQrCodes(QGuiApplication::clipboard()->image());
                    if (codes.isEmpty()) return m_sheet->say(tr("На картинке в буфере обмена нет QR-кода."));
                    addAll(codes);
                    return;
                }
                const auto text = QGuiApplication::clipboard()->text().trimmed();
                if (text.isEmpty()) return m_sheet->say(tr("Буфер обмена пуст."));
                addAll({text});
            }

            void addFiles() {
                chooseFiles(m_sheet, tr("Файлы с ключами"), tr("Картинки и текст (*.png *.jpg *.jpeg *.bmp *.webp *.gif *.txt *.json);;Все файлы (*)"), true,
                            [this](const QStringList &files) {
                                QStringList texts, problems;
                                for (const auto &file : files) {
                                    const auto document = readDocument(file);
                                    texts << document.texts;
                                    if (!document.problem.isEmpty()) problems << document.problem;
                                }
                                addAll(texts, problems);
                            });
            }

            static bool isKnown(const OTP::Entry &entry) {
                for (const auto &known : codesRepo()->GetAllOtpProfiles()) {
                    if (known->secret == entry.secret && (entry.name.isEmpty() || known->name == entry.name)) return true;
                }
                return false;
            }

            static QString freeName() {
                QStringList taken;
                for (const auto &known : codesRepo()->GetAllOtpProfiles()) taken << known->DisplayName();
                for (int i = 1;; ++i) {
                    const auto name = i == 1 ? tr("Код") : tr("Код %1").arg(i);
                    if (!taken.contains(name)) return name;
                }
            }

            bool addAll(const QStringList &texts, QStringList problems = {}) {
                int added = 0, known = 0, last = -1;
                for (const auto &text : texts) {
                    for (auto entry : OTP::ParseAny(text, &problems)) {
                        if (const auto problem = OTP::Validate(entry); !problem.isEmpty()) {
                            problems << problem;
                            continue;
                        }
                        entry.secret = OTP::NormalizeSecret(entry.secret);
                        if (isKnown(entry)) {
                            ++known;
                            continue;
                        }
                        if (entry.name.isEmpty() && entry.issuer.isEmpty()) entry.name = freeName();
                        const auto profile = std::make_shared<Configs::OtpProfile>(entry);
                        if (!codesRepo()->AddOtpProfile(profile)) {
                            problems << tr("«%1» не удалось сохранить.").arg(profile->DisplayName());
                            continue;
                        }
                        last = profile->id;
                        ++added;
                    }
                }
                if (added > 0) read(last);

                QStringList story;
                if (added > 0) story << tr("Добавлено: %1.").arg(plural(added, tr("код"), tr("кода"), tr("кодов")));
                if (known > 0) story << tr("Уже есть: %1.").arg(plural(known, tr("код"), tr("кода"), tr("кодов")));
                problems.removeDuplicates();
                if (story.isEmpty() && problems.isEmpty()) problems << tr("Здесь нет ключа для одноразовых кодов.");
                story << problems.mid(0, 4);
                m_sheet->say(story.join(u'\n'), added == 0);
                return added > 0;
            }

            Sheet *m_sheet;
            QLineEdit *m_input;
            QLabel *m_empty;
            QListWidget *m_list;
        };
    } // namespace

    void openCodes(QWidget *window) {
        auto *sheet = new Sheet(window, QObject::tr("Одноразовые коды"),
                                QObject::tr("Коды для входа на сайты и в VPN, которые спрашивают второй пароль. Нажмите на код, чтобы скопировать его."));
        new Codes(sheet);
        sheet->closeOnly();
        sheet->present({560, 560});
    }
} // namespace Fenosa
