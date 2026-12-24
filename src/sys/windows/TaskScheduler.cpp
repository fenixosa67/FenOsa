// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/windows/TaskScheduler.h"

#include <QStringList>

#include "include/sys/windows/Handles.h"

#include <taskschd.h>

namespace Sys::Tasks {
    namespace {
        // One element per line, two spaces per level: the form in which these tasks have always been registered.
        class TaskXml {
        public:
            void open(const QString &tag) {
                line(u'<' + tag + u'>');
                m_open << tag.section(u' ', 0, 0);
            }
            void close() {
                const QString tag = m_open.takeLast();
                line(QStringLiteral("</") + tag + u'>');
            }
            void put(const QString &tag, const QString &value) {
                line(QStringLiteral("<%1>").arg(tag) + value + QStringLiteral("</%1>").arg(tag));
            }
            [[nodiscard]] QString text() const {
                return QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-16\"?>\n") + m_lines.join(u'\n');
            }

        private:
            void line(const QString &content) { m_lines << QString(m_open.size() * 2, u' ') + content; }

            QStringList m_lines;
            QStringList m_open;
        };

        struct TaskSetting {
            const char *name;
            const char *autoRun;
            const char *core; // nullptr: left to Windows
        };

        // The priority matters: the core inherits it, and the 7 that Windows gives by itself is below normal.
        constexpr TaskSetting kSettings[] = {
            {"MultipleInstancesPolicy", "IgnoreNew", "Parallel"},
            {"DisallowStartIfOnBatteries", "false", "false"},
            {"StopIfGoingOnBatteries", "false", "false"},
            {"AllowHardTerminate", "false", "true"},
            {"StartWhenAvailable", "false", nullptr},
            {"RunOnlyIfNetworkAvailable", "false", nullptr},
            {"IdleSettings/StopOnIdleEnd", "true", nullptr},
            {"IdleSettings/RestartOnIdle", "false", nullptr},
            {"AllowStartOnDemand", "true", "true"},
            {"Enabled", "true", "true"},
            {"Hidden", "false", "false"},
            {"RunOnlyIfIdle", "false", nullptr},
            {"WakeToRun", "false", nullptr},
            {"ExecutionTimeLimit", "PT0S", "PT0S"},
            {"Priority", "5", "5"},
        };

        void putSettings(TaskXml &xml, Kind kind) {
            QString group;
            for (const auto &setting : kSettings) {
                const char *value = kind == Kind::Core ? setting.core : setting.autoRun;
                if (value == nullptr) continue;
                const QString path = QString::fromLatin1(setting.name);
                const QString parent = path.contains(u'/') ? path.section(u'/', 0, 0) : QString();
                if (parent != group) {
                    if (!group.isEmpty()) xml.close();
                    if (!parent.isEmpty()) xml.open(parent);
                    group = parent;
                }
                xml.put(path.section(u'/', -1), QString::fromLatin1(value));
            }
        }

        class ComText {
        public:
            explicit ComText(const QString &text)
                : m_text(SysAllocStringLen(reinterpret_cast<const OLECHAR *>(text.utf16()), static_cast<UINT>(text.size()))) {}
            ~ComText() { SysFreeString(m_text); }
            ComText(const ComText &) = delete;
            ComText &operator=(const ComText &) = delete;
            operator BSTR() const { return m_text; }

        private:
            BSTR m_text;
        };

        // Calls a getter that returns an object; nothing if it fails.
        template <typename Part, typename Whole>
        Win::Com<Part> partOf(Whole &whole, HRESULT (STDMETHODCALLTYPE Whole::*getter)(Part **)) {
            Part *part = nullptr;
            const HRESULT result = (whole.*getter)(&part);
            return Win::Com<Part>(SUCCEEDED(result) ? part : nullptr);
        }

        bool firesAtLogon(ITrigger &trigger) {
            TASK_TRIGGER_TYPE2 type = TASK_TRIGGER_EVENT;
            VARIANT_BOOL enabled = VARIANT_FALSE;
            return SUCCEEDED(trigger.get_Type(&type)) && type == TASK_TRIGGER_LOGON && SUCCEEDED(trigger.get_Enabled(&enabled)) && enabled;
        }

        // Someone may have switched the task or its trigger off in Task Scheduler itself.
        bool startsAtLogon(IRegisteredTask &task, ITaskDefinition &definition) {
            VARIANT_BOOL enabled = VARIANT_FALSE;
            if (FAILED(task.get_Enabled(&enabled)) || !enabled) return false;
            const auto triggers = partOf(definition, &ITaskDefinition::get_Triggers);
            LONG count = 0;
            if (!triggers || FAILED(triggers->get_Count(&count))) return false;
            for (LONG i = 1; i <= count; ++i) {
                ITrigger *trigger = nullptr;
                if (FAILED(triggers->get_Item(i, &trigger))) continue;
                if (firesAtLogon(*Win::Com<ITrigger>(trigger))) return true;
            }
            return false;
        }

        QString authorOf(ITaskDefinition &definition) {
            const auto about = partOf(definition, &ITaskDefinition::get_RegistrationInfo);
            BSTR author = nullptr;
            if (!about || FAILED(about->get_Author(&author))) return {};
            const QString text = QString::fromWCharArray(author, SysStringLen(author));
            SysFreeString(author);
            return text;
        }

        std::optional<bool> runsAsAdministrator(ITaskDefinition &definition) {
            const auto principal = partOf(definition, &ITaskDefinition::get_Principal);
            TASK_RUNLEVEL_TYPE level = TASK_RUNLEVEL_LUA;
            if (!principal || FAILED(principal->get_RunLevel(&level))) return {};
            return level == TASK_RUNLEVEL_HIGHEST;
        }

        std::optional<int> priorityOf(ITaskDefinition &definition) {
            const auto settings = partOf(definition, &ITaskDefinition::get_Settings);
            int priority = 0;
            if (!settings || FAILED(settings->get_Priority(&priority))) return {};
            return priority;
        }
    }

    QString Description::xml() const {
        const bool atLogon = kind == Kind::AutoRun;
        TaskXml xml;
        xml.open(QStringLiteral("Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\""));
        xml.open(QStringLiteral("RegistrationInfo"));
        xml.put(QStringLiteral("Author"), author.toHtmlEscaped());
        xml.close();
        if (atLogon) {
            xml.open(QStringLiteral("Triggers"));
            xml.open(QStringLiteral("LogonTrigger"));
            xml.put(QStringLiteral("Enabled"), QStringLiteral("true"));
            xml.put(QStringLiteral("UserId"), userSid.toHtmlEscaped());
            xml.close();
            xml.close();
        }
        xml.open(QStringLiteral("Principals"));
        xml.open(QStringLiteral("Principal id=\"Author\""));
        xml.put(QStringLiteral("UserId"), userSid.toHtmlEscaped());
        xml.put(QStringLiteral("LogonType"), QStringLiteral("InteractiveToken"));
        xml.put(QStringLiteral("RunLevel"), administrator ? QStringLiteral("HighestAvailable") : QStringLiteral("LeastPrivilege"));
        xml.close();
        xml.close();
        xml.open(QStringLiteral("Settings"));
        putSettings(xml, kind);
        xml.close();
        xml.open(QStringLiteral("Actions Context=\"Author\""));
        xml.open(QStringLiteral("Exec"));
        xml.put(QStringLiteral("Command"), u'"' + program.toHtmlEscaped() + u'"');
        if (!arguments.isEmpty()) xml.put(QStringLiteral("Arguments"), arguments);
        xml.close();
        xml.close();
        xml.close();
        return xml.text();
    }

    bool Answer::denied() const { return code == E_ACCESSDENIED; }

    QString Answer::text() const {
        const QString words = Win::wordsFor(static_cast<DWORD>(code));
        const QString number = QStringLiteral("(0x%1)").arg(QString::number(static_cast<quint32>(code), 16).toUpper());
        return words.isEmpty() ? number : words + u' ' + number;
    }

    // In this order, so that COM goes last.
    struct Folder::Connection {
        Win::ComThread com;
        Win::Com<ITaskService> service;
        Win::Com<ITaskFolder> folder;

        HRESULT open() {
            ITaskService *newService = nullptr;
            HRESULT result = CoCreateInstance(__uuidof(TaskScheduler), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&newService));
            if (FAILED(result)) return result;
            service.reset(newService);
            result = service->Connect(VARIANT{}, VARIANT{}, VARIANT{}, VARIANT{});
            if (FAILED(result)) return result;
            ITaskFolder *top = nullptr;
            result = service->GetFolder(ComText(QStringLiteral("\\")), &top);
            if (SUCCEEDED(result)) folder.reset(top);
            return result;
        }

        [[nodiscard]] Win::Com<IRegisteredTask> find(const QString &name) const {
            IRegisteredTask *task = nullptr;
            const HRESULT result = folder->GetTask(ComText(name), &task);
            return Win::Com<IRegisteredTask>(SUCCEEDED(result) ? task : nullptr);
        }
    };

    Folder::Folder() : m_connection(std::make_unique<Connection>()) { m_opened.code = m_connection->open(); }

    Folder::~Folder() = default;

    bool Folder::contains(const QString &name) const { return m_connection->find(name) != nullptr; }

    std::optional<Existing> Folder::read(const QString &name) const {
        const auto task = m_connection->find(name);
        if (!task) return {};
        Existing found;
        const auto definition = partOf(*task, &IRegisteredTask::get_Definition);
        if (!definition) return found;
        found.author = authorOf(*definition);
        found.startsAtLogon = startsAtLogon(*task, *definition);
        found.administrator = runsAsAdministrator(*definition);
        found.priority = priorityOf(*definition);
        return found;
    }

    Answer Folder::save(const QString &name, const QString &xml) const {
        IRegisteredTask *made = nullptr;
        const HRESULT result = m_connection->folder->RegisterTask(ComText(name), ComText(xml), TASK_CREATE_OR_UPDATE, VARIANT{}, VARIANT{},
                                                                  TASK_LOGON_INTERACTIVE_TOKEN, VARIANT{}, &made);
        const Win::Com<IRegisteredTask> hold(made);
        return {result};
    }

    Answer Folder::remove(const QString &name) const { return {m_connection->folder->DeleteTask(ComText(name), 0)}; }
}
