// FenOsa · 2026-12-23 · GPL-3.0
// FenOsa, 2026-12-21. The original FenOsa updater owns parsing, reconciliation and persistence.
#include "include/ui/fenosa/Subscriptions.h"

#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/engine/services/GroupService.h"
#include "include/validation/Validation.h"
#include "include/ui/fenosa/Dialogs.h"
#include "include/ui/fenosa/Widgets.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QUrl>
#include <QTimer>
#include "include/sys/KillSwitch.hpp"
#include <QVBoxLayout>

namespace {
    using Completion = std::function<void(int, QString)>;
    using Outcome = Subscription::UpdateOutcome;

    class SubscriptionDialog final : public QDialog {
        Q_DECLARE_TR_FUNCTIONS(FenosaSubscriptions)

        QLineEdit *link = new QLineEdit(this);
        QLineEdit *name = new QLineEdit(this);
        QLabel *provider = new QLabel(this);
        bool wasPlain = false;
        QCheckBox *identity = new QCheckBox(tr("Передавать ID устройства (HWID)"), this);
        QLabel *hint = new QLabel(this);
        QPushButton *submit = new QPushButton(tr("Добавить"), this);
        int existing = -1;
        bool newConsent = true;

        static std::shared_ptr<Configs::Group> matchingGroup(const QUrl &url) {
            const auto &repo = Configs::dataManager->groupsRepo;
            for (const int id : repo->GetGroupsTabOrder()) {
                const auto group = repo->GetGroup(id);
                if (group && !group->archive && !group->url.isEmpty()
                    && url.matches(QUrl(group->url), QUrl::RemoveFragment)) return group;
            }
            return {};
        }

        // Server keys (vless://, ss://…) instead of a subscription; several may come in one paste.
        static bool isKeys(const QString &text) {
            static const QRegularExpression key(R"(^(vless|vmess|trojan|ss|ssr|hysteria|hysteria2|hy2|tuic|anytls|wireguard|wg|naive\+https|mieru|socks|socks5|ssh)://\S+)");
            return key.match(text).hasMatch();
        }

        // Where keys go: the first group without a link, made when there is none.
        static int manualGroup() {
            const auto &repo = Configs::dataManager->groupsRepo;
            const auto title = tr("Мои серверы");
            for (const int id : repo->GetGroupsTabOrder()) {
                const auto group = repo->GetGroup(id);
                if (!group || group->archive || !group->url.isEmpty()) continue;
                // The engine's own empty first group takes the name.
                if (group->Profiles().isEmpty() && group->name != title) {
                    group->name = title;
                    if (Engine::GroupService::Save(group)) return -1;
                }
                return id;
            }
            auto group = Configs::GroupsRepo::NewGroup();
            group->name = title;
            return Engine::GroupService::Add(group) ? -1 : group->id;
        }

        void saveKeys(const std::function<void(int)> &started, const Completion &done) {
            const int id = manualGroup();
            if (id < 0) {
                hint->setText(tr("Не удалось сохранить серверы."));
                return;
            }
            const auto text = link->text().split(QRegularExpression("\\s+"), Qt::SkipEmptyParts).join('\n');
            const auto before = Configs::dataManager->groupsRepo->GetGroup(id)->Profiles().size();
            QPointer<QWidget> owner(parentWidget());
            accept();
            started(id);
            Subscription::updater()->ImportTextTo(id, text, [owner, done, id, before](const Outcome &result) {
                if (!owner) return;
                const auto group = Configs::dataManager->groupsRepo->GetGroup(id);
                const auto added = group ? group->Profiles().size() - before : 0;
                if (result.ok() && added > 0) done(id, tr("Добавлено серверов: %1").arg(added));
                else if (result.ok()) done(id, tr("Эти серверы уже есть в списке."));
                else done(-1, tr("Ключ не прочитался. Скопируйте его целиком."));
            });
        }

        void validate() {
            const auto text = link->text().trimmed();
            const bool keys = isKeys(text);
            for (auto *widget : {static_cast<QWidget *>(name), static_cast<QWidget *>(identity)}) widget->setEnabled(!keys);
            if (keys) {
                existing = -1;
                provider->show();
                provider->setText(tr("Это ключ сервера, а не подписка. Он появится в «Моих серверах»."));
                hint->setText({});
                submit->setText(tr("Добавить"));
                submit->setEnabled(true);
                return;
            }
            const QUrl url(text, QUrl::StrictMode);
            const bool valid = url.isValid() && url.userInfo().isEmpty()
                && Validation::Url(text, {"https", "http"}, Validation::Empty::Required).isEmpty();
            const auto group = valid ? matchingGroup(url) : nullptr;
            const int id = group ? group->id : -1;
            if (existing != id) {
                if (existing < 0 && identity->isEnabled()) newConsent = identity->isChecked();
                existing = id;
                bool enabled = newConsent;
                if (group) {
                    const auto saved = group->sub_options.send_hwid;
                    enabled = saved == Configs::sendHwid::keepDefault ? Configs::dataManager->settingsRepo->sub_send_hwid
                                                                      : saved == Configs::sendHwid::on;
                }
                identity->setChecked(enabled);
            }

            name->setEnabled(!group);
            name->setPlaceholderText(group && !group->name.contains(url.host(), Qt::CaseInsensitive) ? group->name : tr("Автоматически от провайдера"));
            submit->setText(group ? tr("Обновить") : tr("Добавить"));
            const bool insecure = valid && !fenosaLinkProblem(text).isEmpty();
            // The engine never sends the ID over plain HTTP, and says so by failing.
            const bool plain = valid && url.scheme() == "http";
            identity->setEnabled(!plain);
            if (plain) identity->setChecked(false);
            else if (!group && !wasPlain) newConsent = identity->isChecked();
            else if (!group) identity->setChecked(newConsent);
            wasPlain = plain;
            const bool badName = !group && name->text().contains("://");
            submit->setEnabled(valid && !badName && !insecure);
            if (valid) {
                provider->setText(group ? tr("Подписка уже добавлена. Обновим её без дубликата.") : QString());
            } else {
                provider->setText(text.isEmpty() ? tr("Ссылка загрузится сразу после вставки. Можно добавить и ключ сервера.")
                                                 : tr("Проверьте ссылку: она должна начинаться с https://"));
            }
            provider->setVisible(!provider->text().isEmpty());
            if (insecure) {
                hint->setText(fenosaLinkProblem(text));
            } else if (badName) {
                hint->setText(tr("Укажите название без ссылки. Оно будет видно на главном экране."));
            } else if (plain) {
                hint->setText(tr("По ссылке http:// ID не передаётся: она не защищена."));
            } else if (identity->isChecked()) {
                hint->setText(tr("Провайдер получит ID устройства, модель и версию системы."));
            } else {
                hint->setText(tr("Некоторые провайдеры требуют ID для загрузки серверов."));
            }
        }

        void save(const std::function<void(int)> &started, Completion done) {
            if (isKeys(link->text().trimmed())) return saveKeys(started, done);
            const auto reviewedId = existing;
            validate();
            // A group added or removed in another window must not change consent on the submit click.
            if (reviewedId != existing || !submit->isEnabled()) return;
            const auto consent = identity->isChecked() ? Configs::sendHwid::on : Configs::sendHwid::off;
            int id = existing;
            if (id >= 0) {
                auto group = Configs::dataManager->groupsRepo->GetGroup(id);
                if (!group || Subscription::updater()->IsBusy(id)) {
                    hint->setText(tr("Подписка сейчас занята. Дождитесь обновления и повторите."));
                    return;
                }
                const auto previous = group->sub_options.send_hwid;
                group->sub_options.send_hwid = consent;
                if (Engine::GroupService::Save(group)) {
                    group->sub_options.send_hwid = previous;
                    hint->setText(tr("Не удалось сохранить настройки подписки."));
                    return;
                }
            } else {
                auto group = Configs::GroupsRepo::NewGroup();
                group->url = link->text().trimmed();
                group->import_sub_route = true;
                group->name = name->text().trimmed();
                if (group->name.isEmpty()) group->name = QStringLiteral("Подписка");
                group->sub_options.send_hwid = consent;
                if (Engine::GroupService::Add(group)) {
                    hint->setText(tr("Не удалось сохранить подписку."));
                    return;
                }
                id = group->id;
            }
            auto *owner = parentWidget();
            const auto submitted = link->text().trimmed();
            accept();
            started(id);
            // Only roll back a new, still-empty placeholder. A failed refresh must
            // never discard an existing subscription or a concurrent manual import.
            fenosaRefreshSubscription(id, owner, [id, submitted, created = reviewedId < 0, done](int gid, const QString &message) {
                if (created && gid < 0) {
                    const auto group = Configs::dataManager->groupsRepo->GetGroup(id);
                    if (group && group->url == submitted && group->sub_last_update == 0 && group->Profiles().isEmpty())
                        Engine::GroupService::Delete(id);
                }
                done(gid, message);
            });
        }

    public:
        SubscriptionDialog(QWidget *parent, const QString &prefill, const QString &title, std::function<void(int)> started, Completion done)
            : QDialog(parent) {
            setAttribute(Qt::WA_DeleteOnClose);
            setWindowTitle(tr("Feno"));
            Fenosa::dressDialog(this);
            setMinimumWidth(420);
            auto *layout = new QVBoxLayout(this);
            layout->setContentsMargins(26, 24, 26, 24);
            layout->setSpacing(10);
            auto *heading = new QLabel(tr("Новая подписка"), this);
            heading->setObjectName("heading");
            layout->addWidget(heading);
            if (!prefill.isEmpty()) {
                auto *origin = new QLabel(tr("Эту подписку предложила ссылка, которую вы открыли. Добавляйте, только если доверяете провайдеру."), this);
                origin->setObjectName("muted");
                origin->setWordWrap(true);
                layout->addWidget(origin);
            }
            layout->addSpacing(6);

            const auto field = [layout](QLineEdit *edit, const QString &title) {
                auto *label = new QLabel(title);
                label->setBuddy(edit);
                edit->setAccessibleName(title);
                layout->addWidget(label);
                layout->addWidget(edit);
            };
            field(link, tr("Ссылка или ключ от провайдера"));
            link->setPlaceholderText("https://");
            link->setClearButtonEnabled(true);
            link->setInputMethodHints(Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase);
            for (auto *label : {provider, hint}) {
                label->setObjectName("muted");
                label->setWordWrap(true);
                label->setTextFormat(Qt::PlainText);
            }
            layout->addWidget(provider);
            layout->addSpacing(4);
            field(name, tr("Название (необязательно)"));
            name->setMaxLength(80);
            layout->addSpacing(8);
            identity->setChecked(true);
            layout->addWidget(identity);
            layout->addWidget(hint);
            layout->addSpacing(12);
            auto *actions = new QHBoxLayout;
            auto *cancel = new QPushButton(tr("Отмена"), this);
            cancel->setAutoDefault(false);
            submit->setDefault(true);
            submit->setObjectName("primary");
            actions->addStretch();
            actions->addWidget(cancel);
            actions->addWidget(submit);
            layout->addLayout(actions);
            connect(link, &QLineEdit::textChanged, this, &SubscriptionDialog::validate);
            connect(name, &QLineEdit::textChanged, this, &SubscriptionDialog::validate);
            connect(identity, &QCheckBox::clicked, this, &SubscriptionDialog::validate);
            connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
            connect(this, &QDialog::rejected, this, [done] { done(-1, {}); });
            connect(submit, &QPushButton::clicked, this, [this, started, done] { save(started, done); });
            link->setText(prefill.trimmed());
            name->setText(title.trimmed().left(80));
            validate();
            // Room for the longest hint, so the window does not jump while it is filled in.
            hint->setMinimumHeight(hint->fontMetrics().lineSpacing() * 2);
            hint->setAlignment(Qt::AlignTop | Qt::AlignLeft);
            setFixedWidth(490);
            (prefill.isEmpty() ? static_cast<QWidget *>(link) : submit)->setFocus();
            // Only a whole, explicitly pasted HTTPS link. Typing, deep links, and keys
            // still use Enter or the button, and never submit a partially typed URL.
            connect(link, &QLineEdit::textEdited, this, [this, previous = link->text()](const QString &text) mutable {
                const bool pasted = previous.isEmpty() && text.size() > 8;
                previous = text;
                if (!pasted) return;
                QTimer::singleShot(0, this, [this, text] {
                    if (isVisible() && text == link->text() && readyToPaste()) submit->click();
                });
            });
        }

        bool readyToPaste() const {
            return submit->isEnabled() && link->text().trimmed().startsWith("https://", Qt::CaseInsensitive);
        }

        void present(bool pasted) {
            if (pasted && readyToPaste()) {
                // A failed save keeps the form available with its inline explanation.
                submit->click();
                if (result() == QDialog::Accepted) return;
            }
            open();
        }

        static QString failure(const Outcome &result) {
            const auto &device = result.deviceAnswer;
            if (device.limitReached) return tr("Достигнут лимит устройств. Удалите старое устройство у провайдера.");
            if (device.blocked) return tr("Провайдер заблокировал это устройство.");
            if (device.refused()) return result.sentDeviceId
                ? tr("Провайдер не принял ID устройства.")
                : tr("Провайдер требует ID устройства. Включите HWID для этой подписки.");
            if (device.status == 401 || device.status == 403) return tr("Доступ запрещён. Проверьте ссылку и срок подписки.");
            if (device.status == 404) return tr("Провайдер не нашёл подписку. Проверьте ссылку.");
            if (device.status == 429) return tr("Слишком много запросов. Повторите через минуту.");
            // Without the ID some providers answer as if they were broken.
            if (device.status >= 500 && !result.sentDeviceId) return tr("Провайдер не отдал подписку. Возможно, ему нужен ID устройства (HWID): включите его и повторите.");
            if (device.status >= 500) return tr("Сервис подписок временно недоступен. Повторите позже.");
            if (result.failure == Outcome::Failure::Fetch && Sys::KillSwitch::BlocksAppTraffic())
                return tr("Защита от обрыва ограничивает доступ к сети. Проверьте подключение.");
            if (result.failure == Outcome::Failure::Fetch && Configs::dataManager->settingsRepo->net_use_proxy)
                return tr("Для загрузки через прокси нужно действующее подключение. Проверьте настройки сети.");
            switch (result.failure) {
            case Outcome::Failure::Empty: return tr("Нет доступных серверов. Проверьте формат подписки и фильтры.");
            case Outcome::Failure::Fetch: return tr("Не удалось загрузить подписку. Проверьте сеть и ссылку.");
            case Outcome::Failure::NoGroup: return tr("Подписка удалена или в архиве.");
            case Outcome::Failure::Database: return tr("Не удалось сохранить изменения в базе данных.");
            default: return tr("Не удалось обновить подписку.");
            }
        }

        static QString summary(const Configs::Group &group) {
            const auto &info = group.sub_info;
            QStringList parts{tr("Готово, серверов: %1").arg(group.Profiles().size())};
            const QLocale locale(QLocale::Russian);
            if (info.has_quota && info.total > 0) {
                parts << tr("осталось %1").arg(locale.formattedDataSize(info.remaining(), 1, QLocale::DataSizeTraditionalFormat));
            }
            if (info.expire > 0) parts << tr("до %1").arg(QDateTime::fromSecsSinceEpoch(info.expire).toString("dd.MM.yyyy"));
            return parts.join("  ·  ");
        }
    };
}

void fenosaAddSubscription(QWidget *parent, const QString &link, const QString &name, std::function<void(int)> started, Completion done, bool pasted) {
    (new SubscriptionDialog(parent, link, name, std::move(started), std::move(done)))->present(pasted);
}

QString fenosaLinkProblem(const QString &link) {
    return Subscription::TransportProblem(link.trimmed());
}

void fenosaRefreshSubscription(int groupId, QWidget *parent, Completion done) {
    const auto refusal = Engine::GroupService::Update(groupId, [owner = QPointer<QWidget>(parent), done](const Outcome &result) {
        if (!owner) return;
        if (!result.ok()) {
            done(-1, SubscriptionDialog::failure(result));
            return;
        }
        const auto group = Configs::dataManager->groupsRepo->GetGroup(result.gid);
        if (group) done(result.gid, SubscriptionDialog::summary(*group));
        else done(-1, QCoreApplication::translate("FenosaSubscriptions", "Подписка удалена."));
    });
    if (refusal) done(-1, QCoreApplication::translate("FenosaSubscriptions", "Выберите доступную подписку для обновления."));
}
