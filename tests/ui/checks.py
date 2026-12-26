# FenOsa · 2026-12-22 · GPL-3.0
"""Checks of a whole built FenOsa, see docs/dev/TESTING.md.  python checks.py <FenOsa executable> [name of a check ...] [--jobs N]"""
import atexit, base64, concurrent.futures, json, os, re, shutil, signal, socket, sqlite3, struct, subprocess, sys, tempfile, threading, time, traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import PLATFORM, App, Fixtures, Processes, change_settings, children_of, link, memory_mb, remove, through  # noqa: E402

CHECKS = {}
KEYS = {"url": "test_url", "timeout": "url_test_timeout_ms", "parallel": "test_concurrent", "speed": "speed_test_timeout_ms",
        "auto": "sub_auto_update", "respect": "sub_respect_server_interval"}
OPTIONS = "Проверки и обновления"


def check(function):
    CHECKS[function.__name__] = function
    return function


class Case:
    """One check: its own local servers, data folder and list of results."""
    template = None
    template_lock = threading.Lock()

    def __init__(self, exe):
        self.exe, self.fx, self.notes, self.failures, self.folders, self.apps = exe, Fixtures(), [], [], [], []

    def expect(self, ok, what):
        (self.notes if ok else self.failures).append(what)
        return ok

    def note(self, text):
        self.notes.append(text)

    def data(self, **settings):
        """A data folder with a fresh database that never touches the system proxy (mode "only the port")."""
        with Case.template_lock:
            if Case.template is None:
                app = App(self.exe)
                app.wait(a11y="Вставьте ссылку на подписку")
                time.sleep(1)
                app.kill()
                Case.template = app.data
                atexit.register(remove, app.data)
        folder = tempfile.mkdtemp(prefix="fenosa-test-")
        shutil.copytree(Case.template, folder, dirs_exist_ok=True)
        change_settings(folder, **{"fenosa_mode": 2, "system_proxy_enabled": "false", "fenosa_https_only": "false",
                                   # Its list comes from the internet, the local servers do not go there.
                                   "adblock_enable": "false",
                                   # Several copies run at once: each listens on ports of its own.
                                   "inbound_socks_port": free_port(), "core_dns_in_port": free_port(),
                                   "test_url": self.fx.url("/generate_204"), **settings})
        self.folders.append(folder)
        return folder

    def start(self, folder, *args, **kw):
        app = App(self.exe, folder, args, **kw)
        self.apps.append(app)
        app.wait(30, cls="Fenosa::NavButton", text="Настройки")
        # The guard for the owner's computer: never the system proxy, never Tun.
        assert app.setting("fenosa_mode") == "2", "the test must not use the system proxy"
        return app

    def subscribe(self, app, name, title=None, links=None, headers=None):
        if links is not None:
            self.fx.subscriptions[name] = (links, {"profile-title": "base64:" + base64.b64encode((title or name).encode()).decode(), **(headers or {})})
        if app.find(a11y="Вставьте ссылку на подписку"):
            app.type(self.fx.url("/sub/" + name), a11y="Вставьте ссылку на подписку")
            app.click(cls="Fenosa::PillButton", text="Вручную")
        else:
            app.click(cls="Fenosa::SubscriptionButton")
            app.menu("Добавить подписку")
        app.type(self.fx.url("/sub/" + name), cls="QLineEdit", a11y="Ссылка или ключ от провайдера")
        app.click(cls="QPushButton", name="primary")
        app.until(lambda: self.fx.times("/sub/" + name), what="the subscription is requested")
        count = len(self.fx.subscriptions[name][0])
        app.until(lambda: app.find(name="servers") and app.rows(limit=0)["count"] == count, 60, f"{count} servers are listed")

    def close(self):
        for app in self.apps:
            app.kill()
            if not app.stopped and app.process.returncode != 0:  # a crash on the way out is otherwise seen by nobody
                self.failures.append(f"the program ended with the code {app.process.returncode}")
        for folder in self.folders:
            for where, _, files in os.walk(folder):
                for name in files:
                    if name.endswith(".log") or name == "headless.txt":
                        with open(os.path.join(where, name), encoding="utf-8", errors="replace") as log:
                            self.failures += [f"in {name}: {line.strip()[:300]}" for line in log if "DB error" in line or "notice: Database error" in line]
            remove(folder)


# The button of a question that means yes.
YES = {"cls": "QPushButton", "name": "primary", "in": "Fenosa::Question"}


def free_port():
    """Free for TCP and for UDP: the core needs both, and Windows keeps whole ranges of UDP ports for itself."""
    while True:
        with socket.socket() as tcp, socket.socket(type=socket.SOCK_DGRAM) as udp:
            tcp.bind(("127.0.0.1", 0))
            try:
                udp.bind(tcp.getsockname())
            except OSError:
                continue
            return tcp.getsockname()[1]


def names(app, limit=20):
    return [row["display"] for row in app.rows(limit)["rows"]]


def groups(app):
    with app.database() as db:
        return {name: dict(id=i, updated=u, skip=s, options=json.loads(o), url=url) for i, name, u, s, o, url in db.execute(
            "SELECT id, name, sub_last_update, skip_auto_update, sub_options_json, url FROM groups WHERE url <> ''")}


def edit_group(folder, name, **values):
    db = sqlite3.connect(next(os.path.join(d, "fenosa.db") for d, _, files in os.walk(folder) if "fenosa.db" in files))
    with db:
        for column, value in values.items():
            assert db.execute(f"UPDATE groups SET {column} = ? WHERE name = ?", (value, name)).rowcount == 1
    db.close()


def options_dialog(app):
    app.click(cls="Fenosa::NavButton", text="Настройки")
    app.click(name="probeOptions")
    app.wait(cls="QDialog", window=OPTIONS)
    read = lambda name: app.text(cls="QLineEdit", a11y=name)
    return {"url": read("Адрес для проверки"), "timeout": read("Ждать ответ, мс"), "parallel": read("Серверов одновременно"),
            "speed": read("Таймаут замера скорости, мс"), "minutes": read("Интервал автообновления в минутах"),
            "auto": app.wait(cls="QCheckBox", text="Обновлять все подписки автоматически")["checked"],
            "respect": app.wait(cls="QCheckBox", text="Учитывать интервал, который сообщает провайдер")["checked"]}


def stop(app, timeout=30):
    """An ordinary exit through the program's own command."""
    app.send("action", name="quit")
    return app.wait_exit(timeout)


@check
def options(t):
    """1. The dialog "Проверки и обновления": values, limits, saving, a restart."""
    folder = t.data(test_url="http://cp.cloudflare.com/")
    app = t.start(folder)
    shown = options_dialog(app)
    t.expect(shown == {"url": "http://cp.cloudflare.com/", "timeout": "5000", "parallel": "20", "speed": "5000", "minutes": "5",
                       "auto": True, "respect": False}, f"values of a new database: {shown}")
    t.expect(bool(app.find(cls="QLabel", text="HTTP GET через сервер")), "the method shown is HTTP GET through the server")
    save = dict(cls="QPushButton", text="Сохранить")
    for bad in ("", "example.com", "ftp://example.com/", "http://", "http://user:pass@example.com/", "http://exa mple.com/"):
        app.type(bad, a11y="Адрес для проверки")
        app.click(**save)
        refused = bool(app.find(cls="QDialog", window=OPTIONS)) and bool(app.find(cls="QLabel", has="Введите полный адрес"))
        if not t.expect(refused and app.setting("test_url") == "http://cp.cloudflare.com/", f"the address {bad!r} is refused"):
            if not app.find(cls="QDialog", window=OPTIONS):
                options_dialog(app)
    app.type("https://example.com/check?x=1", a11y="Адрес для проверки")
    for field, bad, message in (("Ждать ответ, мс", "", "0 до 60"), ("Серверов одновременно", "", "0 до 499"),
                                ("Таймаут замера скорости, мс", "0", "от 1 до"), ("Интервал автообновления в минутах", "4", "от 5 до")):
        good = app.text(a11y=field)
        app.type(bad, a11y=field)
        app.click(**save)
        t.expect(bool(app.find(cls="QLabel", has=message)), f"{field}: {bad!r} is refused")
        app.type(good, a11y=field)
    app.type("0", a11y="Ждать ответ, мс")
    app.type("0", a11y="Серверов одновременно")
    app.type("7000", a11y="Таймаут замера скорости, мс")
    app.type("45", a11y="Интервал автообновления в минутах")
    app.click(cls="QCheckBox", text="Учитывать интервал, который сообщает провайдер")
    app.click(**save)
    app.gone(cls="QDialog", window=OPTIONS)
    stored = {k: app.setting(v) for k, v in KEYS.items()}
    t.expect(stored["url"] == "https://example.com/check?x=1" and stored["timeout"] == "0" and stored["parallel"] == "0" and
             stored["speed"] == "7000" and stored["auto"] == "45" and stored["respect"] in ("1", "true"), f"saved: {stored}")
    t.expect(stop(app) == 0, "exit code 0")
    app = t.start(folder)
    again = options_dialog(app)
    t.expect(again == {"url": "https://example.com/check?x=1", "timeout": "0", "parallel": "0", "speed": "7000", "minutes": "45",
                       "auto": True, "respect": True}, f"after a restart: {again}")
    app.click(cls="QCheckBox", text="Обновлять все подписки автоматически")
    app.click(**save)
    app.gone(cls="QDialog", window=OPTIONS)
    t.expect(app.setting("sub_auto_update") == "-45", "switched off, the interval is remembered")
    again = options_dialog(app)
    t.expect(not again["auto"] and again["minutes"] == "45", "the switch is off in a reopened dialog")
    app.click(cls="QPushButton", text="По умолчанию")
    app.click(cls="QPushButton", text="Отмена")
    app.gone(cls="QDialog", window=OPTIONS)
    t.expect(app.setting("sub_auto_update") == "-45", "Cancel saves nothing")


@check
def migration(t):
    """2. A clean database updates every 5 minutes; the old default -30 becomes 5, other values stay."""
    folder = t.data()
    app = t.start(folder)
    t.expect(app.setting("sub_auto_update") == "5", "a clean database: 5 minutes")
    app.kill()
    for before, after in (("-30", "5"), ("-45", "-45"), ("60", "60")):
        # As left by a version from before the migration: without its mark.
        change_settings(folder, sub_auto_update=before)
        db = sqlite3.connect(os.path.join(folder, "config", "fenosa.db"))
        with db:
            assert db.execute("DELETE FROM markers WHERE key = 'migration.sub_auto_update_5m'").rowcount == 1
        db.close()
        app = t.start(folder)
        t.expect(app.setting("sub_auto_update") == after, f"{before} becomes {app.setting('sub_auto_update')}")
        app.kill()


@check
def auto_update(t):
    """2. Two subscriptions with their own schedules, the provider's interval, a clock that was set back."""
    port = t.fx.server()
    folder = t.data()
    app = t.start(folder)
    for i in range(1, 6):
        t.subscribe(app, f"s{i}", f"Подписка-{i}", [link(port, f"Сервер {i}")], {"profile-update-interval": "12"} if i == 3 else None)
    listed = groups(app)
    t.expect(len(listed) == 5, f"five subscriptions: {sorted(listed)}")
    app.kill()
    now = int(time.time())
    edit_group(folder, "Подписка-1", sub_last_update=now - 6 * 60)                        # the common 5 minutes: due
    edit_group(folder, "Подписка-2", sub_last_update=now - 6 * 60, sub_options_json=json.dumps({"update_interval": 60}))  # hourly: not due
    edit_group(folder, "Подписка-3", sub_last_update=now - 6 * 60)                        # the provider asks for 12 hours
    edit_group(folder, "Подписка-4", sub_last_update=now - 6 * 60, skip_auto_update=1)    # switched off
    edit_group(folder, "Подписка-5", sub_last_update=now + 86400)                         # the clock was a day ahead then
    change_settings(folder, sub_respect_server_interval="true")
    t.fx.hits.clear()
    app = t.start(folder)
    app.until(lambda: t.fx.times("/sub/s1"), 80, "the due subscription is updated")
    t.note(f"first automatic update {t.fx.hits['/sub/s1'][0] - app.started:.0f} s after the start")
    time.sleep(8)
    t.expect(not t.fx.times("/sub/s2"), "an hourly subscription is not touched after 6 minutes")
    t.expect(not t.fx.times("/sub/s3"), "the provider's 12 hours are respected")
    t.expect(not t.fx.times("/sub/s4"), "a switched off subscription is not touched")
    t.expect(t.fx.times("/sub/s5") == 1, "a subscription dated in the future is updated, not postponed for a day")
    t.expect(t.fx.times("/sub/s1") == 1, "the due one is updated once")
    stamp = groups(app)["Подписка-5"]["updated"]
    t.expect(abs(stamp - time.time()) < 60, "its date is repaired")
    app.kill()
    now = int(time.time())
    edit_group(folder, "Подписка-1", sub_last_update=now - 6 * 60)
    edit_group(folder, "Подписка-3", sub_last_update=now - 6 * 60)
    change_settings(folder, sub_respect_server_interval="false")
    t.fx.hits.clear()
    app = t.start(folder)
    app.until(lambda: t.fx.times("/sub/s3"), 80, "without the provider's interval its subscription follows the common one")
    t.expect(True, "the provider's interval can be ignored")
    app.kill()
    edit_group(folder, "Подписка-1", sub_last_update=now - 6 * 60)
    change_settings(folder, sub_auto_update="-5")
    t.fx.hits.clear()
    app = t.start(folder)
    time.sleep(25)
    t.expect(not any(t.fx.hits.values()), f"switched off for all: no requests ({dict(t.fx.hits)})")


def animation_ticks(app):
    """Flips a switch there and back and counts the steps of the animation clock."""
    if not app.find(cls="Fenosa::Toggle", a11y="Только защищённые подписки"):
        app.click(name="moreProtection")
    app.send("events")
    for _ in range(2):
        app.click(cls="Fenosa::Toggle", a11y="Только защищённые подписки")
        time.sleep(0.5)
    return app.send("events")["timers"].get("QDefaultAnimationDriver", 0)


def less_motion():
    """Whether this Mac is set to "Reduce motion", as those of GitHub are."""
    if sys.platform != "darwin":
        return False
    asked = subprocess.run(["defaults", "read", "com.apple.universalaccess", "reduceMotion"], capture_output=True, text=True)
    return asked.stdout.strip() == "1"


@check
def animations(t):
    """3. "Плавные анимации" works at once, survives a restart, and a hidden window stays quiet."""
    folder = t.data()
    app = t.start(folder)
    t.expect(app.setting("ui_animations") in ("1", "true"), "on in a new database")
    app.click(cls="Fenosa::NavButton", text="Настройки")
    toggle = dict(cls="Fenosa::Toggle", a11y="Плавные анимации")
    t.expect(app.wait(**toggle)["checked"], "the switch is on")
    app.click(**toggle)
    t.expect(not app.wait(**toggle)["checked"] and app.setting("ui_animations") in ("0", "false"), "switched off and saved")
    off = animation_ticks(app)
    t.expect(off <= 2, f"no animation while switched off: {off} ticks of the animation clock for a switch moved twice")
    stop(app)
    app = t.start(folder)
    app.click(cls="Fenosa::NavButton", text="Настройки")
    t.expect(not app.wait(**toggle)["checked"], "still off after a restart")
    app.click(**toggle)
    t.expect(app.wait(**toggle)["checked"] and app.setting("ui_animations") in ("1", "true"), "on again")
    on = animation_ticks(app)
    if less_motion():
        t.expect(on <= 2, f"the system wants less motion, and gets it: {on} ticks")
    else:
        t.expect(on > 5, f"animated while switched on: {on} ticks")
    app.click(cls="Fenosa::NavButton", text="Настройки")
    time.sleep(1)
    app.send("events")
    time.sleep(8)
    idle = app.send("events")
    t.note(f"8 s of an idle window: timers {idle['timers']}, paints {idle['paints']}")
    app.send("prop", sel={"cls": "QMainWindow"}, name="visible", value=False)
    app.send("events")
    time.sleep(8)
    hidden = app.send("events")
    t.expect(not hidden["paints"], f"a hidden window paints nothing: {hidden}")
    app.send("prop", sel={"cls": "QMainWindow", "hidden": True}, name="visible", value=True)
    t.expect(bool(app.wait(**toggle)), "the window comes back")
    t.expect(stop(app) == 0, "exit code 0")


def connect(t, app, row=0, seconds=40):
    app.send("row", sel={"name": "servers"}, n=row, x=120)
    app.click(cls="Fenosa::PowerButton")
    app.wait(seconds, cls="Fenosa::Hero", has="Подключено")
    return names(app)[row]


@check
def connection(t):
    """4. Connecting shows the latency and no country, and asks no third party where the server is."""
    port = t.fx.server(0.02)
    folder = t.data()
    app = t.start(folder)
    t.subscribe(app, "one", "Локальная", [link(port, "Сервер А"), link(port, "Сервер Б")])
    core = children_of(app.process.pid)
    t.expect(len(core) >= 1, f"the core runs: {core}")
    connect(t, app)
    hero = app.wait(cls="Fenosa::Hero")["a11y"]
    t.expect("мс" in hero, f"the card: {hero}")
    app.click(cls="Fenosa::PowerButton")
    app.wait(20, cls="Fenosa::Hero", has="Отключено")
    app.click(cls="Fenosa::PowerButton")
    hero = app.wait(20, cls="Fenosa::Hero", has="Проверяем ответ")["a11y"]
    t.expect("мс" not in hero, f"connected again, the old latency is gone: {hero}")
    app.wait(20, cls="Fenosa::Hero", has="Подключено")
    time.sleep(3)
    app.send("events")
    time.sleep(9)
    paints = app.send("events")["paints"]
    t.expect(paints.get("Fenosa::Hero", 0) > 0 and paints.get("Fenosa::PowerButton", 0) <= 1,
             f"traffic updates leave the power button idle: {paints}")
    hero = app.wait(cls="Fenosa::Hero")["a11y"]
    t.expect("Сервер А" in hero, f"after 12 s: {hero}")
    strangers = sorted({h for h, _ in t.fx.proxied[port]} - {"127.0.0.1"})
    t.expect(not strangers, f"through the server went only the local check address, others: {strangers}")
    app.click(cls="Fenosa::NavButton", text="Настройки")
    app.click(name="moreProtection")
    words = " ".join(w["text"] + " " + w["a11y"] for w in app.find())
    t.expect(not re.search(r"стран|город|country|city", words, re.I), "the simple settings have no country or city switch")
    app.click(cls="Fenosa::NavButton", text="Подключение")
    app.click(cls="Fenosa::PowerButton")
    app.wait(20, cls="Fenosa::Hero", has="Отключено")
    t.expect(True, "disconnected")
    t.expect(stop(app) == 0, "exit code 0")


@check
def core_crash(t):
    """A core that ends by itself is started again with the server; twice in a row, and the server is left out."""
    port = t.fx.server(0.02)
    app = t.start(t.data())
    t.subscribe(app, "one", "Локальная", [link(port, "Сервер А"), link(port, "Сервер Б")])
    connect(t, app)

    def crash():
        core = children_of(app.process.pid)
        t.expect(len(core) == 1, f"one core runs: {core}")
        os.kill(core[0], signal.SIGTERM if os.name == "nt" else signal.SIGKILL)  # on Windows it is not asked, just ended
        app.until(lambda: set(children_of(app.process.pid)) - set(core), 20, "another core")

    crash()
    began = time.time()
    app.wait(20, cls="Fenosa::Hero", has="Подключено")
    before = len(t.fx.proxied[port])
    app.until(lambda: len(t.fx.proxied[port]) > before or "мс" in app.wait(cls="Fenosa::Hero")["a11y"], 20, "a connection through the server")
    t.expect(True, f"connected again with the new core: {app.wait(cls='Fenosa::Hero')['a11y']}")
    if time.time() - began < 9:
        crash()
        app.wait(20, cls="Fenosa::Hero", has="Отключено")
        t.expect(True, "after a second one at once it stays disconnected")
        time.sleep(3)
        connect(t, app, row=1)
        t.expect(True, f"another server is connected by hand: {app.wait(cls='Fenosa::Hero')['a11y']}")
    t.expect(stop(app) == 0, "exit code 0")


@check
def adblock(t):
    """Connecting works while the ad blocking list cannot be downloaded."""
    port = t.fx.server()
    app = t.start(t.data(adblock_enable="true"))
    t.subscribe(app, "one", "Локальная", [link(port, "Сервер А")])
    connect(t, app)
    t.expect(True, "connected although the server refuses the way to the list")
    asked = {h for h, _ in t.fx.proxied[port]} - {"127.0.0.1"}
    t.expect(bool(asked), f"the list is asked for in the background: {asked}")


@check
def refresh_recovery(t):
    """A slow response must release the queue. Automatic and manual updates must release the tile."""
    port = t.fx.server()
    folder = t.data(sub_auto_update="-5")
    app = t.start(folder)
    t.subscribe(app, "slow", "Local", [link(port, "Original")])
    app.wait(cls="Fenosa::ActionTile", has="Обновить подписку")
    app.kill()
    with app.database() as db:
        db.execute("UPDATE groups SET sub_options_json=json_set(sub_options_json, '$.refresh_on_start',json('true')) WHERE url<>''")
    t.fx.drip.add("/sub/slow")
    t.fx.subscriptions["slow"] = ([link(port, "Partial must not replace original")], {})
    app = t.start(folder)
    app.until(lambda: t.fx.times("/sub/slow") >= 2, what="automatic refresh started")
    app.wait(5, cls="Fenosa::ActionTile", has="Обновляем подписку")
    app.wait(25, cls="Fenosa::ActionTile", has="Обновить подписку")
    t.expect(names(app) == ["Original"], "the interrupted document was discarded")
    t.fx.drip.clear()
    t.fx.subscriptions["slow"] = ([link(port, "Updated")], {})
    app.click(cls="Fenosa::ActionTile", has="Обновить подписку")
    app.until(lambda: names(app) == ["Updated"], what="manual retry without restart")
    app.wait(cls="Fenosa::ActionTile", has="Обновить подписку")
    t.expect(t.fx.times("/sub/slow") == 3, "the same window accepted a fresh request")


@check
def early_test(t):
    """1. A latency test pressed before the core is ready still measures."""
    port = t.fx.server()
    folder = t.data(sub_auto_update="-5")
    app = t.start(folder)
    t.subscribe(app, "one", "Локальная", [link(port, "Сервер А")])
    app.kill()
    t.fx.hits.clear()
    app = App(t.exe, folder)
    t.apps.append(app)
    app.click(cls="Fenosa::ActionTile", has="Проверить задержку")
    try:
        app.until(lambda: t.fx.times("/generate_204"), 20, "a measurement")
        t.expect(True, f"measured {time.time() - app.started:.1f} s after the start")
    except AssertionError as error:
        t.expect(False, str(error))


def quit_case(t, connected, prepare, label):
    port = t.fx.server()
    folder = t.data()
    app = t.start(folder)
    t.subscribe(app, "one", "Локальная", [link(port, "Сервер А"), link(port, "Сервер Б")])
    if connected:
        connect(t, app)
    core = Processes(children_of(app.process.pid))
    prepare(app)
    pressed = time.time()
    app.key("Ctrl+Q")
    try:
        code = app.wait_exit(25)
    except subprocess.TimeoutExpired:
        return t.expect(False, f"{label}: Ctrl+Q does not end the program")
    t.expect(code == 0, f"{label}: ended in {time.time() - pressed:.1f} s, exit code {code}")
    time.sleep(0.5)
    left = core.running()
    t.expect(not left, f"{label}: the core ended too (left: {left})")
    t.expect(not os.path.exists(os.path.join(folder, "config", "logs", "running.marker")), f"{label}: a clean end is recorded")


@check
def quit_main(t):
    """5. Ctrl+Q in the main window."""
    quit_case(t, False, lambda app: None, "main window")


@check
def quit_connected(t):
    """5. Ctrl+Q with an active connection."""
    quit_case(t, True, lambda app: None, "connected")


@check
def quit_dialog(t):
    """5. Ctrl+Q while a dialog is open."""
    quit_case(t, True, options_dialog, "an open dialog, connected")


def open_sites(app, direction):
    app.click(cls="Fenosa::NavButton", text=direction)
    app.key("Right", cls="Fenosa::Segments", a11y="Тип правила")
    app.wait(cls="QPlainTextEdit", a11y="Адреса сайтов, по одному на строку")


@check
def quit_page(t):
    """5. Ctrl+Q on another page, with the caret in a field."""
    def open_page(app):
        open_sites(app, "Через VPN")
        app.click(cls="QPlainTextEdit", a11y="Адреса сайтов, по одному на строку")
    quit_case(t, False, open_page, "the page of sites")


@check
def quit_early(t):
    """5. The end right after the start, while the installed programs are still being looked up."""
    folder = t.data()
    codes = []
    for wait in (0, 0, 0.1, 0.2, 0.3, 0.5):
        app = t.start(folder)
        time.sleep(wait)
        codes.append(stop(app))
    t.expect(codes == [0] * 6, f"exit codes: {codes}")


XRAY = "vless://11111111-2222-3333-4444-555555555555@127.0.0.1:{port}?type=xhttp&path=%2Fx&security=none&encryption=none#{name}"


@check
def config(t):
    """6. The configuration of a server: whole, read-only, copied; with and without Xray; light and dark."""
    port = t.fx.server()
    links = [link(port, "Простой"), XRAY.format(port=port, name="Xhttp")]
    for scheme, row, tabs in ((1, 0, ["sing-box"]), (2, 1, ["sing-box", "Xray"])):
        app = t.start(t.data(fenosa_scheme=scheme))
        t.subscribe(app, "one", "Локальная", links)
        app.send("row", sel={"name": "servers"}, n=row, right=True)
        t.expect(not any("JSON" in i["text"] or "Изменить" in i["text"] for i in app.menu()), "no JSON editor in the menu")
        app.menu("Посмотреть конфигурацию…")
        app.wait(cls="QDialog", window="Конфигурация сервера")
        found = [w["a11y"].removeprefix("Конфигурация ") for w in app.find(cls="QPlainTextEdit", window="Конфигурация сервера", hidden=True)]
        t.expect(sorted(found) == sorted(tabs), f"tabs: {found}")
        box = dict(cls="QPlainTextEdit", a11y="Конфигурация sing-box")
        text = app.text(**box)
        parsed = json.loads(text)
        t.expect({"inbounds", "outbounds", "route", "dns"} <= set(parsed), f"a whole configuration: {sorted(parsed)}, {len(text)} characters")
        t.expect(app.send("prop", sel=box, name="readOnly") is True, "read-only")
        app.key("X", **box)
        t.expect(app.text(**box) == text, "typing changes nothing")
        t.note(f"scrolling: {app.send('scroll', sel=box)}")
        app.click(cls="QPushButton", text="Копировать")
        t.expect(bool(app.find(cls="QPushButton", text="Скопировано")), "the button confirms the copy")
        if row:
            app.send("prop", sel={"cls": "QTabWidget", "window": "Конфигурация сервера"}, name="currentIndex", value=1)
            xray = json.loads(app.text(cls="QPlainTextEdit", a11y="Конфигурация Xray"))
            t.expect("outbounds" in xray and "xhttp" in json.dumps(xray), f"the Xray part: {sorted(xray)}")
        shot(app, f"config-{row}", cls="QDialog", window="Конфигурация сервера")
        app.click(cls="QPushButton", text="Закрыть")
        app.gone(cls="QDialog", window="Конфигурация сервера")


def dumped(t, folder):
    """The configurations of all servers, (id, with Tun) -> what the cores would get. No core runs for them."""
    out, copy = tempfile.mkdtemp(prefix="fenosa-dump-"), tempfile.mkdtemp(prefix="fenosa-test-")
    t.folders += [out, copy]
    shutil.copytree(folder, copy, dirs_exist_ok=True, ignore=shutil.ignore_patterns("*.lock", "*.txt"))  # the program holds its own
    subprocess.run([t.exe, "-dump-configs", out, "-appdata", copy], check=True, timeout=60, capture_output=True,
                   env=dict(os.environ, QT_QPA_PLATFORM=PLATFORM))
    files = {}
    for name in sorted(os.listdir(out)):
        if match := re.fullmatch(r"profile-(\d+)(\.tun)?\.json", name):
            with open(os.path.join(out, name), encoding="utf-8") as file:
                files[int(match[1]), bool(match[2])] = json.load(file)
    return files


@check
def performance(t):
    """35. "Производительность": a new installation, the steps, saving, what the cores are told, the usual values."""
    port, title = t.fx.server(), "Производительность"
    folder = t.data()
    fresh = sqlite3.connect(next(os.path.join(d, f) for d, _, files in os.walk(Case.template) for f in files if f == "fenosa.db"))
    t.expect(fresh.execute("SELECT value FROM settings WHERE key = 'fenosa_mode'").fetchone() == ("1",), "a new installation is for all programs")
    fresh.close()
    keys = ("core_memory_mib", "core_memory_unlimited", "connection_idle_seconds", "tcp_connection_limit", "udp_connection_limit",
            "traffic_sniffing", "vpn_mtu")
    usual = ["2048", "false", "300", "0", "0", "true", "1500"]
    app = t.start(folder)
    t.subscribe(app, "one", "Локальная", [XRAY.format(port=port, name="Xhttp")])
    values = lambda: [app.setting(key) for key in keys]
    t.expect(values() == usual, f"values of a new database: {values()}")
    before = dumped(t, folder)

    def opened():
        app.click(cls="Fenosa::NavButton", text="Настройки")
        app.click(a11y=title, cls="QAbstractButton")
        app.wait(cls="QDialog", window=title)

    def save():
        app.click(cls="QPushButton", name="primary")
        app.gone(cls="QDialog", window=title)

    opened()
    shown = lambda what: app.wait(cls="QPushButton", a11y=what)["about"]
    t.expect((shown("Таймаут простоя: больше"), shown("TCP соединений: больше"), shown("MTU туннеля: больше")) == ("300 с", "Без лимита", "Авто"),
             "the usual values in words")
    t.expect(not app.wait(cls="QPushButton", a11y="MTU туннеля: больше")["enabled"], "nothing above the usual MTU")
    app.send("prop", sel={"cls": "QSlider"}, name="value", value=2)
    for button, times in (("Таймаут простоя: меньше", 4), ("TCP соединений: больше", 4), ("UDP соединений: больше", 2), ("MTU туннеля: меньше", 2)):
        for _ in range(times):
            app.click(cls="QPushButton", a11y=button)
    app.click(cls="Fenosa::Toggle", a11y="Анализ трафика")
    t.expect((shown("TCP соединений: больше"), shown("MTU туннеля: меньше")) == ("256", "1380"), "the steps lead to 256 and to 1380")
    save()
    t.expect(values() == ["256", "false", "180", "256", "128", "false", "1380"], f"saved: {values()}")

    after = dumped(t, folder)
    for state, files, seconds, sniffs in (("before", before, None, True), ("after", after, 180, False)):
        for (_, tun), config in files.items():
            box, xray = config["singbox"], config["xray"]
            where = f"{state}, {'Tun' if tun else 'the port'}"
            t.expect(xray.get("policy", {}).get("levels", {}).get("0", {}).get("connIdle") == seconds, f"{where}: Xray waits {seconds}")
            t.expect(all(i.get("udp_timeout") == (f"{seconds}s" if seconds else None) for i in box["inbounds"] if i["type"] in ("tun", "mixed")),
                     f"{where}: UDP waits {seconds}")
            t.expect(any(r.get("action") == "sniff" for r in box["route"]["rules"]) == sniffs, f"{where}: sniffing {sniffs}")
            t.expect(any(r.get("action") == "hijack-dns" for r in box["route"]["rules"]), f"{where}: DNS is answered")
            mtu = [i["mtu"] for i in box["inbounds"] if i["type"] == "tun"]
            t.expect(mtu == ([1500 if seconds is None else 1380] if tun else []), f"{where}: MTU {mtu}")

    opened()
    app.click(cls="Fenosa::Toggle", a11y="Режим «Без лимита»")
    t.expect(not app.wait(cls="QSlider")["enabled"], "without a limit there is nothing to slide")
    save()
    t.expect(app.setting("core_memory_unlimited") == "true", "no limit is saved")
    opened()
    app.click(cls="QPushButton", text="По умолчанию")
    save()
    t.expect(values() == usual, f"the usual values again: {values()}")


@check
def pins(t):
    """36. A certificate that no authority signed: the links do not tell how to know it, the whole configurations for Happ do."""
    user, pin = "11111111-2222-3333-4444-555555555555", "0f1e2d3c4b5a69788796a5b4c3d2e1f0" * 2
    links = [f"vless://{user}@127.0.0.1:4{n}443?type={kind}&security=tls&sni={site}&encryption=none#{name}" for n, kind, site, name in (
        (1, "xhttp", "own.example", "Свой Xray"), (2, "tcp", "own.example", "Свой sing-box"), (3, "xhttp", "open.example", "Обычный"))]

    def config(port, kind, site, **checked):
        return {"remarks": f"whole {port}", "outbounds": [{
            "tag": "proxy", "protocol": "vless",
            "settings": {"vnext": [{"address": "127.0.0.1", "port": port, "users": [{"id": user, "encryption": "none"}]}]},
            "streamSettings": {"network": kind, "security": "tls", "tlsSettings": {"serverName": site, **checked}}}]}

    t.fx.for_app["one", "Happ"] = [config(41443, "xhttp", "own.example", pinnedPeerCertSha256=pin),
                                   config(42443, "tcp", "own.example", pinnedPeerCertSha256=pin), config(43443, "xhttp", "open.example")]
    folder = t.data()
    app = t.start(folder)
    t.subscribe(app, "one", "Локальная", links)
    asked = [agent.split("/")[0] for agent in t.fx.user_agents if agent and agent.split("/")[0] in ("FenOsa", "INCY", "Happ")]
    t.expect(asked == ["FenOsa", "Happ"], f"asked as {asked}")
    t.expect(names(app) == ["Свой Xray", "Свой sing-box", "Обычный"], f"the names are those of the links: {names(app)}")
    # Xray writes it in hex, sing-box in base64.
    forms = (pin, base64.b64encode(bytes.fromhex(pin)).decode())
    found = [any(form in json.dumps(config) for form in forms) for (_, tun), config in sorted(dumped(t, folder).items()) if not tun]
    t.expect(found == [True, True, False], f"the certificates are known: {found}")


def whole(port, name, **rules):
    """An Xray configuration as providers send it, with rules of its own: direct=[...], block=[...], proxy=[...]."""
    return {"remarks": name,
            "outbounds": [{"tag": "proxy", "protocol": "socks", "settings": {"servers": [{"address": "127.0.0.1", "port": port}]}},
                          {"tag": "direct", "protocol": "freedom"}, {"tag": "block", "protocol": "blackhole"}],
            "routing": {"rules": [{"type": "field", "outboundTag": tag, "domain": [f"domain:{d}" for d in domains]}
                                  for tag, domains in rules.items()]}}


def paths(t, app, port, hosts):
    """host -> does a request for it leave through the server."""
    local = int(app.setting("inbound_socks_port"))
    result = {}
    for host in hosts:
        t.fx.proxied[port].clear()
        through(local, host)
        result[host] = any(h == host for h, _ in t.fx.proxied[port])
    return result


def shown_config(app, row):
    app.send("row", sel={"name": "servers"}, n=row, right=True)
    app.menu("Посмотреть конфигурацию…")
    app.wait(cls="QDialog", window="Конфигурация сервера")
    text = app.text(cls="QPlainTextEdit", a11y="Конфигурация sing-box")
    app.click(cls="QPushButton", text="Закрыть")
    app.gone(cls="QDialog", window="Конфигурация сервера")
    return json.loads(text)


@check
def app_services(t):
    """App-owned helpers, grouping and persistence without a VPN connection."""
    if sys.platform not in ("darwin", "win32"):
        return
    from pathlib import Path
    folder = t.data(sub_auto_update="-5")
    root = Path(folder).resolve()
    if sys.platform == "darwin":
        import plistlib
        bundle = root / "Sample.app"
        main = bundle / "Contents/MacOS/Sample"
        helper = bundle / "Contents/Helpers/Worker"
        main.parent.mkdir(parents=True)
        (bundle / "Contents/Info.plist").write_bytes(plistlib.dumps({"CFBundleExecutable": "Sample"}))
        original = "/usr/bin/true"
    else:
        main = root / "Sample/Sample.exe"
        helper = root / "Sample/Helpers/Worker.exe"
        main.parent.mkdir(parents=True)
        original = sys.executable
    helper.parent.mkdir(parents=True)
    for file in (main, helper, helper.with_name("Other" + helper.suffix), root / helper.name):
        shutil.copy(original, file)

    app = t.start(folder)
    t.subscribe(app, "local", "Локальная", [link(t.fx.server(), "Тест")])
    page = dict(cls="Fenosa::NavButton", text="Через VPN")
    apps = dict(cls="QListWidget", a11y="Приложения, которые идут через сервер")

    def rows():
        return app.rows(**apps)["rows"] if app.find(**apps) else []

    def click(n, x):
        app.send("row", sel=apps, n=n, x=x)
        time.sleep(0.2)

    app.click(**page)
    app.type(str(main), a11y="Имя программы или полный путь")
    app.click(cls="QPushButton", text="Добавить")
    app.until(lambda: len(rows()) == 3, what="only the two bundled helpers")
    t.expect(rows()[0]["4"] and not rows()[0]["5"], "collapsed initially")
    click(0, 100)
    t.expect(rows()[0]["5"], "opens on click")
    click(0, -30)
    t.expect(all(not r["3"] for r in rows()), "parent turns off all children")
    click(0, -30)
    click(1, -30)
    t.expect(not rows()[1]["3"] and rows()[2]["3"], "individual switch")
    click(2, -83)
    app.until(lambda: len(rows()) == 2, what="one service deleted")
    disabled = rows()[1]["0"]
    app.kill()
    # An update installs a new helper while FenOsa is closed.
    shutil.copy(original, helper.with_name("NewWorker" + helper.suffix))
    app = t.start(folder)
    app.click(**page)
    app.until(lambda: len(rows()) == 3 and rows()[0].get("4"), what="only the new service was added on restart")
    t.expect(not rows()[0]["5"], "collapsed after restart")
    t.expect({r["0"]: r["3"] for r in rows()[1:]} == {disabled: False, "NewWorker": True},
             "disabled and deleted choices survive discovery")


@check
def list_default(t):
    """New profiles start in full mode. Bulk operations affect only the current tab."""
    folder = t.data(sub_auto_update="-5")
    app = t.start(folder)
    t.subscribe(app, "one", "Local", [link(t.fx.server(), "Sample")])
    app.click(cls="Fenosa::NavButton", text="Через VPN")
    t.expect(app.wait(name="changeScope")["about"] == "Все", "full mode by default")
    app.key("Right", name="changeScope")
    t.expect(app.wait(name="changeScope")["about"] == "Только выбранные", "list mode without a prompt")
    app.wait(cls="QLabel", has="Пока ничего не включено")
    app.type("sample.exe", a11y="Имя программы или полный путь")
    app.click(cls="QPushButton", text="Добавить")
    app.wait(30, cls="QListWidget", a11y="Приложения, которые идут через сервер")
    app.wait(cls="QLabel", has="Только выбранные приложения")
    open_sites(app, "Через VPN")
    app.type("one.test\ntwo.test", a11y="Адреса сайтов, по одному на строку")
    app.click(cls="QPushButton", text="Добавить")
    app.wait(cls="QListWidget", a11y="Сайты, которые идут через сервер")
    sites = dict(cls="QListWidget", a11y="Сайты, которые идут через сервер")
    def states():
        return [r["3"] for r in app.rows(**sites)["rows"]]
    app.send("row", sel=sites, n=0, x=-30)
    app.until(lambda: states() == [False, True], what="mixed list")
    app.click(name="disableAll", text="Выключить все")
    app.until(lambda: states() == [False, False], what="disabled all sites")
    app.kill()
    app = t.start(folder)
    app.until(lambda: len(names(app)) == 1, what="profile restored")
    config = json.dumps(shown_config(app, 0)["route"])
    t.expect("sample.exe" in config and "one.test" not in config and "two.test" not in config, "only app stays routed")
    open_sites(app, "Через VPN")
    app.wait(cls="QListWidget", a11y="Сайты, которые идут через сервер")
    t.expect(states() == [False, False], "disabled sites retained after restart")
    app.click(name="disableAll", text="Включить все")
    app.until(lambda: states() == [True, True], what="enabled all sites")
    app.click(a11y="Удалить все")
    app.click(cls="QPushButton", text="Отмена")
    app.gone(cls="QDialog")
    t.expect(states() == [True, True], "cancel keeps all sites")
    app.click(a11y="Удалить все")
    app.click(cls="QPushButton", text="Удалить")
    app.gone(**sites)
    app.key("Left", cls="Fenosa::Segments", a11y="Тип правила")
    app.wait(cls="QListWidget", a11y="Приложения, которые идут через сервер")


@check
def program_picker(t):
    """Saved programs in the running picker belong to one direction and are never pending additions."""
    from pathlib import Path
    folder = t.data(sub_auto_update="-5")
    path = Path(folder).resolve() / "FenoPickerSample.exe"
    now = int(time.time())
    with sqlite3.connect(next(Path(folder).rglob("fenosa_stats.db"))) as db:
        db.execute("INSERT INTO app_meta (process_name, last_path, first_seen, last_seen) VALUES (?, ?, ?, ?)",
                   (path.name, str(path), now, now))
    db.close()
    app = t.start(folder)
    t.subscribe(app, "local", "Local", [link(t.fx.server(), "Sample")])
    app.click(cls="Fenosa::NavButton", text="Через VPN")
    app.type(str(path), a11y="Имя программы или полный путь")
    app.click(cls="QPushButton", text="Добавить")
    app.wait(30, cls="QListWidget", a11y="Приложения, которые идут через сервер")
    picker = dict(cls="QListWidget", a11y="Программы")
    add = dict(cls="QPushButton", name="primary", window="Выбрать программы")

    def open_sample():
        app.click(cls="Fenosa::PillButton", text="Запущенные и файлы")
        app.wait(**picker)
        app.type(path.name, a11y="Найти программу")
        return app.until(lambda: next(((i, row) for i, row in enumerate(app.rows(limit=5000, **picker)["rows"])
                                       if path.name in row["display"]), None), what="sample from traffic history")

    def cancel():
        app.click(cls="QPushButton", text="Отмена", window="Выбрать программы")
        app.gone(**picker)

    for label in ("Уже добавлено", "В списке · выключено"):
        if label == "В списке · выключено":
            app.click(name="disableAll", text="Выключить все")
            app.wait(name="disableAll", text="Включить все")
        index, row = open_sample()
        t.expect(label in row["display"] and row["checked"], f"saved checkmark: {label}")
        app.send("row", sel=picker, n=index)
        app.key("Space", **picker)
        t.expect(not app.wait(**add)["enabled"], "a saved program cannot be added twice")
        app.key("Right", a11y="Как узнавать программу")
        t.expect(app.rows(limit=5000, **picker)["rows"][index]["checked"] and not app.wait(**add)["enabled"],
                 "file mode recognizes the saved path")
        cancel()
    app.click(cls="Fenosa::NavButton", text="Без VPN")
    index, row = open_sample()
    t.expect(not row["checked"] and "Уже добавлено" not in row["display"] and "В списке" not in row["display"],
             "the other direction is independent")
    app.send("row", sel=picker, n=index)
    app.key("Space", **picker)
    t.expect(app.wait(**add)["enabled"], "selecting a new program enables Add")
    cancel()


@check
def route_lists(t):
    """Both destinations retain separate sites and apps across an update and restart."""
    a, b = t.fx.server(), t.fx.server()
    folder = t.data(sub_auto_update="-5")
    app = t.start(folder)
    def subscription(prefix):
        return [whole(port, "Server " + k, direct=[prefix + k + ".test"], block=["block-" + k + ".test"],
                      proxy=["vpn-" + k + ".test"]) for port, k in ((a, "a"), (b, "b"))]

    t.subscribe(app, "lists", "Local", subscription("initial-"))
    for direction, tag, apps, sites in (
            ("Через VPN", "proxy", "Приложения, которые идут через сервер", "Сайты, которые идут через сервер"),
            ("Без VPN", "direct", "Приложения без VPN", "Сайты без VPN")):
        app.click(cls="Fenosa::NavButton", text=direction)
        app.type("sample-" + tag + ".exe", a11y="Имя программы или полный путь")
        app.click(cls="QPushButton", text="Добавить")
        app.wait(30, cls="QListWidget", a11y=apps)
        for width, height in ((720, 640), (1170, 790)):
            app.send("resize", sel={"cls": "QMainWindow"}, w=width, h=height)
            count = app.wait(cls="QLabel", has="приложений:")
            selector = app.wait(a11y="Тип правила")["geometry"]
            actions = app.wait(name="disableAll")["geometry"]
            t.expect(not count["cut"] and count["geometry"][3] <= actions[3],
                     f"{direction}: app and service counts fit at {width}")
            t.expect(actions[1] == selector[1], f"{direction}: shared header row at {width}")
            top = app.wait(cls="QListWidget", a11y=apps)["geometry"][1]
            t.expect(0 <= top - (selector[1] + selector[3]) <= 12, f"{direction}: compact list spacing")
        open_sites(app, direction)
        app.type("own-" + tag + ".test\nshared.test", a11y="Адреса сайтов, по одному на строку")
        app.click(cls="QPushButton", text="Добавить")
        app.wait(cls="QListWidget", a11y=sites)
        shot(app, "sites-" + tag)
    app.click(cls="Fenosa::NavButton", text="Подключение")
    t.fx.subscriptions["lists"] = (subscription("new-"), t.fx.subscriptions["lists"][1])
    app.click(cls="Fenosa::ActionTile", has="Обновить подписку")
    app.until(lambda: "new-a.test" in json.dumps(shown_config(app, 0)["route"]), 20, "provider refresh")
    app.kill()
    app = t.start(folder)
    app.until(lambda: len(names(app)) == 2, what="both servers restored")
    for row, own, other in ((0, "a", "b"), (1, "b", "a")):
        config = shown_config(app, row)
        rules = config["route"]["rules"]
        for tag in ("direct", "proxy"):
            for attr, value in (("domain_suffix", "own-" + tag + ".test"), ("process_name", "sample-" + tag + ".exe")):
                matches = [r.get("outbound") for r in rules if value in r.get(attr, [])]
                t.expect(matches == [tag], f"{own}: {value} goes to {tag}: {matches}")
        for prefix, tag in (("new-", "direct"), ("vpn-", "proxy"), ("block-", "reject")):
            host = prefix + own + ".test"
            t.expect(any(host in json.dumps(r) and r.get("outbound", r.get("action")) == tag for r in rules),
                     f"{own}: {host} uses {tag}")
            t.expect(prefix + other + ".test" not in json.dumps(config["route"]), f"{own}: excludes other server's {prefix}")
        dns = json.dumps(config["dns"]["rules"])
        t.expect("own-direct.test" in dns and "new-" + own + ".test" in dns and "new-" + other + ".test" not in dns,
                 f"{own}: only applicable direct exceptions reach DNS")
        connect(t, app, row)
        got = paths(t, app, (a, b)[row], ["own-direct.test", "own-proxy.test", "shared.test"])
        t.expect(got == {"own-direct.test": False, "own-proxy.test": True, "shared.test": False},
                 f"{own}: personal bypass takes priority over personal VPN rules: {got}")
        app.click(cls="Fenosa::PowerButton")
        app.wait(cls="Fenosa::Hero", has="Отключено")


def this_program():
    """The file of the running Python. On a Mac python3 only starts the real one, which is in a bundle."""
    if sys.platform != "darwin":
        return sys.executable
    return subprocess.run(["ps", "-o", "comm=", "-p", str(os.getpid())], capture_output=True, text=True).stdout.strip()


@check
def bypass_first(t):
    """"Без VPN" is stronger than the rules of the provider and than "Через VPN", for sites and for apps, and it works
    in a running connection without a press on "Применить"."""
    port = t.fx.server()
    app = t.start(t.data(sub_auto_update="-5"))
    provider = ["messenger.test", "site.test", "both.test"]
    t.subscribe(app, "json", "Локальная", [whole(port, "Сервер А", proxy=provider, block=["blocked.test"])])
    app.click(cls="Fenosa::NavButton", text="Через VPN")
    app.key("Left", name="changeScope")
    app.click(cls="Fenosa::NavButton", text="Подключение")
    connect(t, app)
    hosts = provider + ["other.test"]
    got = paths(t, app, port, hosts)
    t.expect(all(got.values()), f"at first all goes through the server: {got}")

    def settles(want, what):
        got = {}
        end = time.time() + 30
        while time.time() < end:
            got = paths(t, app, port, list(want))
            if got == want:
                break
            time.sleep(0.5)
        t.expect(got == want, f"{what}: {got}")

    open_sites(app, "Без VPN")
    app.type("site.test\nboth.test", a11y="Адреса сайтов, по одному на строку")
    app.click(cls="QPushButton", text="Добавить")
    app.wait(cls="QListWidget", a11y="Сайты без VPN")
    settles({"site.test": False, "both.test": False, "messenger.test": True, "other.test": True}, "sites of the list go directly")
    open_sites(app, "Через VPN")
    app.type("both.test", a11y="Адреса сайтов, по одному на строку")
    app.click(cls="QPushButton", text="Добавить")
    app.wait(cls="QListWidget", a11y="Сайты, которые идут через сервер")
    time.sleep(4)
    settles({"both.test": False, "messenger.test": True}, "a site on both lists goes directly")

    # The connections of these checks come from this very program.
    for direction, apps in (("Через VPN", "Приложения, которые идут через сервер"), ("Без VPN", "Приложения без VPN")):
        app.click(cls="Fenosa::NavButton", text=direction)
        app.key("Left", cls="Fenosa::Segments", a11y="Тип правила")
        app.type(this_program(), a11y="Имя программы или полный путь")
        app.click(cls="QPushButton", text="Добавить")
        app.wait(30, cls="QListWidget", a11y=apps)
        shot(app, "bypass-" + ("apps" if direction == "Без VPN" else "vpn"))
        if direction == "Через VPN":
            time.sleep(4)
            settles({"messenger.test": True, "other.test": True, "site.test": False}, "the app is on the list of the VPN")
    settles({host: False for host in hosts}, "an app on both lists goes directly, also where the provider says otherwise")


@check
def with_provider(t):
    """The own lists and the rules of the provider work together: a list decides only about what is on it, the provider about the rest."""
    port, folder = t.fx.server(), t.data(sub_auto_update="-5")
    app = t.start(folder)
    t.subscribe(app, "json", "Локальная", [whole(port, "Сервер", direct=["direct.test", "wanted.test"], block=["block.test", "allowed.test"],
                                                 proxy=["vpn.test", "bypassed.test"])])
    for direction, sites, title in (("Без VPN", "bypassed.test\nallowed.test\nown-direct.test", "Сайты без VPN"),
                                    ("Через VPN", "own-vpn.test\nwanted.test", "Сайты, которые идут через сервер")):
        open_sites(app, direction)
        app.type(sites, a11y="Адреса сайтов, по одному на строку")
        app.click(cls="QPushButton", text="Добавить")
        app.wait(cls="QListWidget", a11y=title)
    app.click(cls="Fenosa::NavButton", text="Через VPN")
    app.key("Left", name="changeScope")
    app.click(cls="Fenosa::NavButton", text="Подключение")
    connect(t, app)
    local = int(app.setting("inbound_socks_port"))

    def answer(host):
        """Where the engine sends a request: the server notes what came, a refused one is hung up on at once."""
        t.fx.proxied[port].clear()
        try:
            connection = socket.create_connection(("127.0.0.1", local), 5)
        except ConnectionRefusedError:
            return "nowhere"  # new rules are being taken over
        with connection as s:
            s.settimeout(5)
            name = host.encode()
            s.sendall(b"\x05\x01\x00")
            s.recv(2)
            s.sendall(b"\x05\x01\x00\x03" + bytes([len(name)]) + name + struct.pack("!H", 80))
            try:
                s.recv(10)
                s.sendall(f"GET / HTTP/1.0\r\nHost: {host}\r\n\r\n".encode())
                s.recv(1024)
            except OSError:
                pass
        time.sleep(0.2)
        return "vpn" if any(h == host for h, _ in t.fx.proxied[port]) else "past it"

    def outbounds():
        """host -> what the rule that matches it first does"""
        rules = shown_config(app, 0)["route"]["rules"]
        return {host: next((r.get("outbound") or r["action"] for r in rules if any(host == v or host.endswith("." + v) for k in ("domain", "domain_suffix")
                                                                                 for v in (r.get(k) if isinstance(r.get(k), list) else [r.get(k)]) if v)), "final")
                for host in ("bypassed.test", "allowed.test", "own-direct.test", "own-vpn.test", "wanted.test", "direct.test", "block.test", "vpn.test", "other.test")}

    got = outbounds()
    t.expect({h: got[h] for h in ("bypassed.test", "allowed.test", "own-direct.test")} == {h: "direct" for h in ("bypassed.test", "allowed.test", "own-direct.test")},
             f"«Без VPN» wins for what is on it: {got}")
    t.expect((got["direct.test"], got["block.test"], got["vpn.test"]) == ("direct", "reject", "proxy"), "the provider decides about its other sites")
    t.expect((got["own-vpn.test"], got["wanted.test"], got["other.test"]) == ("proxy", "proxy", "final"),
             "a site on «Через VPN» goes there, also when the provider sends it directly; the rest has the default")
    dns = shown_config(app, 0)["dns"]["rules"]
    place = lambda site: next(i for i, r in enumerate(dns) if site in r.get("domain_suffix", []))
    t.expect("direct" in dns[place("bypassed.test")]["server"] and "remote" in dns[place("wanted.test")]["server"],
             f"names are looked up the same way: {dns[place('bypassed.test')]['server']}, {dns[place('wanted.test')]['server']}")

    def goes(vpn, what):
        got, end = {}, time.time() + 30
        while time.time() < end and got != (want := {host: "vpn" if host in vpn else "past it" for host in outside}):
            got = {host: answer(host) for host in outside}
        t.expect(got == want, f"{what}: through the VPN go {[h for h in got if got[h] == 'vpn']}")

    outside = list(got)
    goes(["own-vpn.test", "wanted.test", "vpn.test", "other.test"], "all but exceptions")
    open_sites(app, "Через VPN")
    shot(app, "provider-sites")
    app.key("Right", name="changeScope")
    t.expect(app.wait(name="changeScope")["about"] == "Только выбранные", "list mode without a confirmation")
    goes(["own-vpn.test", "wanted.test", "vpn.test"], "only what is chosen, by the user or the provider")
    # The connections of these checks come from this very program.
    app.key("Left", cls="Fenosa::Segments", a11y="Тип правила")
    app.type(this_program(), a11y="Имя программы или полный путь")
    app.click(cls="QPushButton", text="Добавить")
    app.wait(30, cls="QListWidget", a11y="Приложения, которые идут через сервер")
    goes(["own-vpn.test", "wanted.test", "vpn.test", "other.test"], "an app on «Через VPN» keeps the exceptions of both")
    shot(app, "provider-apps")


@check
def address_lists(t):
    """Rules of a provider with geosite: and geoip:. Both files come with the program; a missing one is loaded without a question."""
    inside = "../Resources/rule-sets" if sys.platform == "darwin" else "rule-sets"
    bundled = os.path.join(os.path.dirname(os.path.abspath(t.exe)), inside)
    names_of = ("geoip.dat", "geosite.dat")
    if not t.expect(all(os.path.isfile(os.path.join(bundled, n)) for n in names_of), f"the files are in {bundled}"):
        return
    port = t.fx.server()
    server = whole(port, "С правилами")
    server["routing"]["rules"] = [{"type": "field", "outboundTag": "direct", "domain": ["geosite:category-ru"]},
                                  {"type": "field", "outboundTag": "direct", "ip": ["geoip:ru"]}]
    with open(os.path.join(bundled, "geosite.dat"), "rb") as f:
        t.fx.files["/geosite.dat"] = f.read()

    def own(folder):
        return [os.path.join(folder, n) for n in names_of]

    def measured(app):
        app.click(cls="Fenosa::ActionTile", has="Проверить задержку")
        time.sleep(0.5)
        app.wait(60, cls="Fenosa::ActionTile", has="Проверить задержку")
        with app.database() as db:
            return db.execute("SELECT latency FROM profiles WHERE name = 'С правилами'").fetchone()[0]

    # As installed.
    folder = t.data(sub_auto_update="-5")
    app = t.start(folder)
    t.subscribe(app, "bundled", "Из комплекта", [server])
    ms = measured(app)
    t.expect(ms > 0, f"measured with the files of the program: {ms}")
    connect(t, app)
    t.expect(not any(os.path.exists(p) for p in own(folder)), "connected, and nothing was downloaded")
    stop(app)

    # One is missing: somebody has put only the other one into the folder of the settings.
    def without_geosite(title):
        folder = t.data(sub_auto_update="-5", xray_geosite_url=t.fx.url("/geosite.dat"))
        shutil.copy(os.path.join(bundled, "geoip.dat"), own(folder)[0])
        app = t.start(folder)
        t.subscribe(app, title, title, [server])
        return app, own(folder)[1]

    app, geosite = without_geosite("connecting")
    connect(t, app)
    t.expect(os.path.isfile(geosite) and t.fx.times("/geosite.dat") == 1, "the missing file was loaded and Feno connected by itself")
    t.expect(not app.find(cls="Fenosa::Question"), "without a question")
    stop(app)

    app, geosite = without_geosite("measuring")
    ms = measured(app)
    t.expect(ms == 0, f"a server that could not be asked is not marked as silent: {ms}")
    app.until(lambda: os.path.isfile(geosite), what="the missing file is loaded")
    time.sleep(1)
    ms = measured(app)
    t.expect(ms > 0, f"measured after that: {ms}")


@check
def shortcut(t):
    """A shortcut on the desktop of Windows: offered once, leads to the program in its folder, a switch in the settings, follows a move."""
    if sys.platform != "win32":
        return
    desktop = tempfile.mkdtemp(prefix="fenosa-test-")
    t.folders.append(desktop)
    file = os.path.join(desktop, "Feno.lnk")
    folder, env = t.data(sub_auto_update="-5"), {"FENOSA_DESKTOP": desktop}

    def shell(script):
        return subprocess.run(["powershell", "-NoProfile", "-Command", "$s = (New-Object -ComObject WScript.Shell).CreateShortcut($env:LNK); " + script],
                              capture_output=True, text=True, env=dict(os.environ, LNK=file)).stdout.split("\n")

    def leads():
        target, where, icon, *_ = shell("$s.TargetPath; $s.WorkingDirectory; $s.IconLocation") + ["", "", ""]
        same = lambda a, b: os.path.normcase(a.strip()) == os.path.normcase(b)
        return same(target, t.exe) and same(where, os.path.dirname(t.exe)) and same(icon.split(",")[0], t.exe)

    app = t.start(folder, env=env)
    app.wait(cls="QPushButton", text="Создать ярлык")
    shot(app, "shortcut-question", cls="Fenosa::Question")
    t.expect(not os.path.exists(file), "nothing is made without a yes")
    app.click(cls="QPushButton", text="Создать ярлык")
    app.until(lambda: os.path.exists(file), what="the shortcut is on the desktop")
    t.expect(leads(), "it leads to the program and starts it in its folder")
    app.kill()

    # The folder of the program was somewhere else before. A new file: Windows keeps the first target in an old one.
    os.remove(file)
    shell("$s.TargetPath = 'C:\\no such folder\\" + os.path.basename(t.exe) + "'; $s.WorkingDirectory = 'C:\\no such folder'; $s.Save()")
    t.expect(not leads(), "the shortcut leads to the old place")
    app = t.start(folder, env=env)
    app.until(leads, 20, "the shortcut leads to the program again")
    time.sleep(2)
    t.expect(not app.find(cls="QPushButton", text="Создать ярлык"), "the question comes once")

    switch = dict(cls="Fenosa::Toggle", a11y="Ярлык на рабочем столе")
    app.click(cls="Fenosa::NavButton", text="Настройки")
    shot(app, "shortcut-settings")
    app.click(**switch)
    app.until(lambda: not os.path.exists(file), what="switched off, the shortcut is gone")
    app.click(**switch)
    app.until(lambda: os.path.exists(file), what="switched on, it is back")
    t.expect(leads(), "and leads to the program")


@check
def updates(t):
    """The button for updates: nothing new, no answer, a new version, a damaged file; and what the program finds by itself."""
    button = dict(cls="Fenosa::NavButton", name="update")
    sums = "/releases/latest/download/SHA256SUMS"

    def answers(title, *buttons):
        app.wait(cls="Fenosa::Question")
        t.expect(bool(app.find(cls="QLabel", text=title)), f"it says «{title}»: {[w['text'] for w in app.find(cls='QLabel', **{'in': 'Fenosa::Question'})]}")
        for text in buttons:
            t.expect(bool(app.find(cls="QPushButton", text=text)), f"and offers «{text}»")

    def close(text="Понятно"):
        app.click(cls="QPushButton", text=text)
        app.gone(cls="Fenosa::Question")

    app = t.start(t.data(), env={"FENOSA_RELEASES": t.fx.url("/releases")})
    app.until(lambda: t.fx.times(sums) == 1, 20, "the program looks by itself")
    time.sleep(1)
    t.expect(not app.find(cls="Fenosa::Question"), "and keeps quiet when there is nothing to say")
    app.click(**button)
    answers("Не удалось проверить обновления")
    shot(app, "updates-failed", cls="Fenosa::Question")
    close()

    version = subprocess.run([t.exe, "--headless", "--version"], capture_output=True, text=True).stdout.split()[-1]
    t.fx.release = version
    app.click(**button)
    answers("У вас последняя версия")
    t.expect(bool(app.find(cls="QLabel", has=f"Feno {version}")), "it names the version")
    shot(app, "updates-latest", cls="Fenosa::Question")
    close()

    t.fx.release, t.fx.package, t.fx.release_sum = "99.0.0", b"not a program", "0" * 64
    for _ in range(2):
        app.click(**button)
        answers("Доступна Feno 99.0.0", "Обновить", "Позже")
        shot(app, "updates-found", cls="Fenosa::Question")
        close("Позже")
    app.click(**button)
    answers("Доступна Feno 99.0.0")
    app.click(cls="QPushButton", text="Обновить")
    app.wait(cls="QLabel", text="Не удалось обновить Feno")
    close()
    app.until(lambda: not [name for name in os.listdir(os.path.dirname(t.exe)) if name.startswith(".fenosa-update-")], 5,
              "a damaged file leaves nothing behind")
    for number, (width, height) in enumerate(((1120, 780), (720, 640))):
        app.send("resize", sel={"cls": "QMainWindow"}, w=width, h=height)
        time.sleep(0.3)
        t.expect(not [w for w in app.find(**button) if w["cut"]], f"the button fits at {width}x{height}")
        shot(app, f"updates-button-{number}")
    t.expect(stop(app) == 0, "exit code 0")

    app = t.start(t.data(), env={"FENOSA_RELEASES": t.fx.url("/releases")})
    app.wait(20, cls="Fenosa::Question")
    answers("Доступна Feno 99.0.0", "Обновить", "Позже")
    t.expect(stop(app) == 0, "exit code 0 with the question open")

    app = App(t.exe, t.data(), ["-tray"], env={"FENOSA_RELEASES": t.fx.url("/releases")})
    t.apps.append(app)
    time.sleep(7)
    t.expect(not app.find(cls="Fenosa::Question"), "started into the tray, it does not come up with a question")
    app.send("action", name="trayUpdate")
    answers("Доступна Feno 99.0.0", "Обновить", "Позже")


@check
def routes(t):
    """Rules of the provider for each server apart, in the route and in DNS; the own lists outlive an update."""
    a, b = t.fx.server(), t.fx.server()
    app = t.start(t.data(sub_auto_update="-5"))
    first = [whole(a, "Сервер А", direct=["direct-a.test"], block=["block-a.test"], proxy=["vpn-a.test"]),
             whole(b, "Сервер Б", direct=["direct-b.test"], block=["block-b.test"], proxy=["vpn-b.test"])]
    t.subscribe(app, "json", "Локальная", first)
    order = names(app)
    t.expect(order == ["Сервер А", "Сервер Б"], f"servers: {order}")
    hosts = [f"{kind}-{x}.test" for x in "ab" for kind in ("direct", "block", "vpn")] + ["other.test"]
    for row, port, own, foreign in ((0, a, "a", "b"), (1, b, "b", "a")):
        text = json.dumps({k: shown_config(app, row)[k]["rules"] for k in ("route", "dns")})
        parts = json.loads(text)
        for part in ("route", "dns"):
            t.expect(f"direct-{own}.test" in json.dumps(parts[part]), f"server {own}: its exclusion is in {part}")
            t.expect(f"-{foreign}.test" not in json.dumps(parts[part]), f"server {own}: nothing of the other one in {part}")
        connect(t, app, row)
        got = paths(t, app, port, hosts)
        want = {h: h not in (f"direct-{own}.test", f"block-{own}.test") for h in hosts}
        t.expect(got == want, f"server {own}, through the server: {[h for h in hosts if got[h]]}")
        app.click(cls="Fenosa::PowerButton")
        app.wait(cls="Fenosa::Hero", has="Отключено")

    open_sites(app, "Через VPN")
    app.type("own.test", a11y="Адреса сайтов, по одному на строку")
    app.click(cls="QPushButton", text="Добавить")
    sites = dict(cls="QListWidget", a11y="Сайты, которые идут через сервер")
    app.until(lambda: app.rows(**sites)["count"] == 1, what="the own site is listed")
    app.click(cls="Fenosa::NavButton", text="Подключение")
    t.fx.subscriptions["json"] = ([whole(a, "Сервер А", direct=["moved-a.test"]), whole(b, "Сервер Б", direct=["moved-b.test"])],
                                  t.fx.subscriptions["json"][1])
    seen = t.fx.times("/sub/json")
    app.click(cls="Fenosa::ActionTile", has="Обновить подписку")
    app.until(lambda: t.fx.times("/sub/json") > seen, what="the update")
    # The connections have measured both servers, and the faster one may be the first now.
    route_of_a = lambda: json.dumps(shown_config(app, names(app).index("Сервер А"))["route"])
    app.until(lambda: "moved-a.test" in route_of_a(), 20, "the new rules of the provider")
    text = route_of_a()
    t.expect("direct-a.test" not in text, "the old rules of the provider are gone")
    t.expect("own.test" in text, "the own site is still in the route after the update")
    open_sites(app, "Через VPN")
    t.expect(app.rows(**sites)["count"] == 1, "and still in the list")
    shot(app, "routes")


@check
def old_names(t):
    """Links and routing profiles shared by versions with the old name are still read; nothing on screen carries it."""
    add = lambda scheme, name: scheme + "://add/" + base64.b64encode(json.dumps(
        {"type": "socks", "tag": name, "server": "127.0.0.1", "server_port": 1}).encode()).decode()
    folder = t.data(sub_auto_update="-5")
    app = t.start(folder)
    t.subscribe(app, "old", "Ссылки", [add("throne", "Прежняя"), add("fenosa", "Новая")])
    t.expect(names(app) == ["Прежняя", "Новая"], f"both links of a server are read: {names(app)}")
    app.kill()
    for scheme, kind in (("fenosa", "fenosa-route-profile"), ("fenosa", "throne-route-profile")):
        title = "Маршрут " + kind
        body = {"kind": kind, "version": 1, "name": title, "rules": [{"name": "r", "domain_suffix": ["old.test"], "action": "route", "outbound": "direct"}]}
        app = t.start(folder, scheme + "://route/" + base64.urlsafe_b64encode(json.dumps(body).encode()).decode())
        app.wait(30, **YES)
        app.click(**YES)
        def saved():
            with app.database() as db:
                return db.execute("SELECT count(*) FROM route_profiles WHERE name = ?", (title,)).fetchone()[0]
        t.expect(app.until(saved, 10, f"the routing profile {kind} is added") == 1, f"a shared profile of the kind {kind} is added")
        t.expect(not app.find(has="Throne"), "no old name in the window")
        app.kill()


@check
def device_id(t):
    """2. A provider that answers with placeholders until it gets the device ID: they never become servers, the user learns why."""
    stub = "vless://00000000-0000-0000-0000-000000000000@0.0.0.0:1?encryption=none&type=tcp&security=none#"
    refusal = {"x-hwid-active": "true", "x-hwid-limit": "true", "x-hwid-not-supported": "true", "profile-title": "Test"}
    t.fx.subscriptions["locked"] = ([stub + "example.test", stub + "Support"], refusal)
    folder = t.data(sub_auto_update="-5")
    app = t.start(folder)

    def ask(url):
        if app.find(a11y="Вставьте ссылку на подписку"):
            app.type(url, a11y="Вставьте ссылку на подписку")
            app.click(cls="Fenosa::PillButton", text="Вручную")
        else:
            app.click(cls="Fenosa::SubscriptionButton")
            app.menu("Добавить подписку")
        app.type(url, cls="QLineEdit", a11y="Ссылка или ключ от провайдера")
        app.click(cls="QPushButton", name="primary")

    ask(t.fx.url("/sub/locked"))
    said = app.wait(cls="Fenosa::Toast")["about"]
    t.expect("требует ID устройства" in said, f"the refusal is explained: {said}")
    t.expect(not any(name.lower().startswith("x-hwid") for name in t.fx.headers["/sub/locked"][-1]), "the ID does not go over plain HTTP")
    app.gone(cls="Fenosa::Toast")
    with app.database() as db:
        left = db.execute("SELECT count(*) FROM profiles").fetchone()[0]
    t.expect(left == 0 and not groups(app), f"nothing was added: {left} servers, subscriptions {list(groups(app))}")

    # The same answer to a subscription that has servers must not take them away.
    port = t.fx.server()
    t.subscribe(app, "two", "Вторая", [link(port, "Сервер А"), link(port, "Сервер Б")])
    t.fx.subscriptions["two"] = ([stub + "example.test"], refusal)
    before = t.fx.times("/sub/two")
    ask(t.fx.url("/sub/two"))
    app.until(lambda: t.fx.times("/sub/two") > before, what="the second download")
    said = app.wait(cls="Fenosa::Toast")["about"]
    t.expect(sorted(names(app)) == ["Сервер А", "Сервер Б"], f"the servers stay after a refusal: {names(app)}; said: {said}")


@check
def known_names(t):
    """A provider that serves only the apps it knows by name is asked under such a name; the others see no difference."""
    port = t.fx.server()
    folder = t.data(sub_auto_update="-5")
    app = t.start(folder)

    def asked(name):
        """Under which names the servers of the subscription were asked for while it was added."""
        t.fx.user_agents.clear()
        if app.find(a11y="Вставьте ссылку на подписку"):
            app.type(t.fx.url("/sub/" + name), a11y="Вставьте ссылку на подписку")
            app.click(cls="Fenosa::PillButton", text="Вручную")
        else:
            app.click(cls="Fenosa::SubscriptionButton")
            app.menu("Добавить подписку")
        app.type(t.fx.url("/sub/" + name), cls="QLineEdit", a11y="Ссылка или ключ от провайдера")
        app.click(cls="QPushButton", name="primary")
        said = app.wait(cls="Fenosa::Toast")["about"]
        app.gone(cls="Fenosa::Toast")
        return [agent.split("/")[0] for agent in t.fx.user_agents if agent], said

    t.fx.only_for["closed"] = "Nobody"
    t.fx.subscriptions["closed"] = ([link(port, "Чужой")], {})
    agents, said = asked("closed")
    t.expect(agents == ["FenOsa", "INCY", "Happ"] and not groups(app), f"a provider that serves nobody: asked as {agents}, said: {said}")
    t.expect("нужен ID устройства" in said, f"the user hears what to try: {said}")

    t.fx.only_for["incy"] = "INCY"
    t.fx.subscriptions["incy"] = ([link(port, "Для INCY")], {"profile-title": "Known"})
    agents, said = asked("incy")
    t.expect(agents[:2] == ["FenOsa", "INCY"] and names(app) == ["Для INCY"], f"asked as {agents}, servers {names(app)}, said: {said}")

    t.fx.subscriptions["open"] = ([link(port, "Для всех")], {"profile-title": "Open"})
    agents, said = asked("open")
    t.expect(agents[0] == "FenOsa" and "INCY" not in agents, f"a provider that serves Feno is asked as {agents}")


def answer_routes(app, titles):
    """Says yes to the question about each shared routing profile and returns the ones that were added."""
    count = lambda: next(iter(app.database().execute("SELECT count(*) FROM route_profiles")))[0]
    for _ in titles:
        before = count()
        app.wait(30, **YES)
        app.click(**YES)
        app.until(lambda: count() > before, 10, "the routing profile is added")
    with app.database() as db:
        return [name for (name,) in db.execute("SELECT name FROM route_profiles ORDER BY id") if name in titles]


@check
def second_copy(t):
    """Everything opened with the program arrives: several links at once, and links and files given to a second copy."""
    def route(title):
        body = {"kind": "throne-route-profile", "version": 1, "name": title,  # every version reads this kind
                "rules": [{"name": "r", "domain_suffix": ["x.test"], "action": "route", "outbound": "direct"}]}
        return "fenosa://route/" + base64.urlsafe_b64encode(json.dumps(body).encode()).decode()
    folder = t.data(sub_auto_update="-5")
    app = t.start(folder, route("Первый"), route("Второй"))
    t.expect(answer_routes(app, ["Первый", "Второй"]) == ["Первый", "Второй"], "both links of the command line are asked about, in order")

    opened = tempfile.mkdtemp(prefix="fenosa-test-")
    t.folders.append(opened)
    with open(os.path.join(opened, "Мой сервер.txt"), "w", encoding="utf-8") as file:
        file.write(link(1, "Из файла"))
    environment = dict(os.environ, QT_QPA_PLATFORM=PLATFORM)
    # The file is named relative to the folder of the second copy, as a file manager or a terminal does.
    second = subprocess.run([t.exe, "-appdata", folder, route("Третий"), route("Четвёртый"), "Мой сервер.txt"], cwd=opened, env=environment,
                            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=30)
    t.expect(second.returncode == 0, f"the second copy leaves with the code {second.returncode}")
    t.expect(answer_routes(app, ["Третий", "Четвёртый"]) == ["Третий", "Четвёртый"], "both links of the second copy arrive, in order")

    def imported():
        with app.database() as db:
            return db.execute("SELECT count(*) FROM profiles WHERE name = ?", ("Из файла",)).fetchone()[0]
    t.expect(app.until(imported, 15, "the server of the file is added") == 1, "the file of the second copy is imported once")
    t.expect(app.alive(), "the first copy keeps running")
    stop(app)
    logs = b"".join(open(os.path.join(d, f), "rb").read() for d, _, files in os.walk(folder) for f in files if f.endswith((".log", ".txt")))
    t.expect(b"fenosa://route/" not in logs, "the links are not written to the log")


@check
def headless(t):
    """Without a window: answers --health, keeps the folder to itself, ends in order."""
    folder = t.data(sub_auto_update="-5")
    environment = {**os.environ, "QT_QPA_PLATFORM": PLATFORM}

    def command(*args, seconds=30):
        done = subprocess.run([t.exe, *args, "--data-dir", folder], env=environment, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                              stderr=subprocess.DEVNULL, timeout=seconds)
        return done.returncode, done.stdout.decode(errors="replace").strip()
    t.expect(command("--health")[0] == 2, "--health: nobody answers yet")
    with open(os.path.join(folder, "headless.txt"), "wb") as output:
        process = subprocess.Popen([t.exe, "--headless", "--data-dir", folder, "--no-resume", "--no-kill-switch", "--api-listen",
                                    f"127.0.0.1:{free_port()}"], env=environment, stdin=subprocess.DEVNULL, stdout=output, stderr=output)
    try:
        code, answer = App.until(lambda: next((a for a in [command("--health")] if a[0] == 0), None), 40, "--health answers")
        t.expect(json.loads(answer.splitlines()[-1]), f"--health: {answer[:200]}")
        code, answer = command("--print-connection")
        t.expect(code == 0 and "127.0.0.1" in answer, f"--print-connection: exit {code}, {len(answer.splitlines())} lines")
        code, _ = command("--headless", "--api-listen", "off")
        t.expect(0 < code < 128, f"a second one in the same folder refuses to start: exit {code}")
        # With -tray the window version explains itself only in stderr; a message on the screen would wait for a click.
        window = subprocess.run([t.exe, "-appdata", folder, "-tray"], env=environment, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                stderr=subprocess.PIPE, timeout=30)
        said = window.stderr.decode(errors="replace").strip()
        t.expect(window.returncode == 0 and str(process.pid) in said, f"the window version leaves the folder alone: {said[:160]}")
        t.expect(process.poll() is None, "the one without a window still runs")
        if sys.platform == "win32":  # without /F it is a polite request to this one process
            subprocess.run(["taskkill", "/PID", str(process.pid)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=20)
        else:
            process.terminate()
        t.expect(process.wait(30) == 0, f"it ends on request: exit {process.returncode}")
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(10)
    app = t.start(folder)
    t.expect(not app.find(cls="QMessageBox") and not app.find(cls="Fenosa::Question"), "the window version starts in the folder afterwards, without a question")
    logs = b"".join(open(os.path.join(d, f), "rb").read() for d, _, files in os.walk(folder) for f in files if f.endswith(".log"))
    t.expect(b" session start =====" in logs and b"did not shut down cleanly" not in logs, "it is not taken for a crash")
    stop(app)


SHOTS = None


def shot(app, name, **sel):
    if SHOTS:
        app.grab(os.path.join(SHOTS, name + ".png"), **sel)


@check
def lists(t):
    """7. Lists of 50, 500 and 5000 servers at 720x640 and 1120x780."""
    port = t.fx.server()
    folder = t.data(sub_auto_update="-5")
    app = t.start(folder)
    for count in (50, 500, 5000):
        links = [link(port, f"{('Германия', 'Нидерланды', 'Финляндия', 'Франция')[i % 4]} {i:04}") for i in range(count)]
        begin = time.time()
        t.subscribe(app, f"n{count}", f"Список {count}", links)
        t.note(f"{count}: loaded in {time.time() - begin:.1f} s, memory {memory_mb(app.process.pid):.0f} MB")
        for width, height in ((720, 640), (1120, 780)):
            app.send("resize", sel={"cls": "QMainWindow"}, w=width, h=height)
            clipped = [w for w in app.find() if w["windowClass"] == "Fenosa::Window" and w["geometry"][0] + w["geometry"][2] > width + 1]
            t.expect(not clipped, f"{count} at {width}x{height}: nothing beyond the edge {[w['class'] for w in clipped]}")
            scroll = app.send("scroll", sel={"name": "servers"})
            app.key("Ctrl+F")
            typed = app.type("фин", a11y="Найти сервер")
            found = app.rows(limit=0)["count"]
            cleared = app.type("", a11y="Найти сервер")
            t.expect(found == len([1 for i in range(count) if i % 4 == 2]), f"search finds {found}")
            t.note(f"{count} at {width}x{height}: scroll {scroll['average']:.1f} ms a frame, worst {scroll['worst']:.1f}; search {typed:.0f} ms, clearing {cleared:.0f} ms")
            app.key("Esc", a11y="Найти сервер")
            app.until(lambda: not app.find(a11y="Найти сервер"), what="search is dismissed")
            shot(app, f"list-{count}-{width}")
    before = memory_mb(app.process.pid)
    app.key("Ctrl+F")
    for _ in range(40):
        app.type("гер", a11y="Найти сервер")
        app.type("", a11y="Найти сервер")
    for page in ("Через VPN", "Без VPN", "Настройки", "Подключение") * 5:
        app.click(cls="Fenosa::NavButton", text=page)
    after = memory_mb(app.process.pid)
    t.expect(after - before < 25, f"40 searches and 20 page changes: memory {before:.0f} -> {after:.0f} MB")
    app.send("events")
    time.sleep(10)
    idle = app.send("events")
    t.expect(sum(idle["paints"].values()) < 40, f"10 s idle with 5000 servers: {idle}")


@check
def sections(t):
    """8. Every page and every window of the settings: light and dark, two sizes, saving, a restart."""
    port = t.fx.server()
    links = [link(port, f"{('Германия', 'Нидерланды', 'Финляндия', 'Франция')[i % 4]} {i + 1}") for i in range(8)]
    windows = {"Правила и DNS": "Правила и DNS", "Производительность": "Производительность", "Одноразовые коды": "Одноразовые коды", "Резервные копии": "Резервные копии",
               "Диагностика": "Диагностика", "Порты и ключи": "Локальный доступ", OPTIONS: OPTIONS}
    for scheme, look in ((1, "light"), (2, "dark")):
        app = t.start(t.data(fenosa_scheme=scheme, remote_api_port=free_port()))
        t.subscribe(app, "one", "Локальная", links)
        for width, height in ((1120, 780), (720, 640)):
            app.send("resize", sel={"cls": "QMainWindow"}, w=width, h=height)
            for number, page in enumerate(("Подключение", "Через VPN", "Без VPN", "Настройки")):
                app.click(cls="Fenosa::NavButton", text=page)
                time.sleep(0.3)
                clipped = [w["text"] for w in app.find(**{"in": "Fenosa::Window"}) if w["cut"]]
                t.expect(not clipped, f"{page} at {width}x{height}: texts that are cut off: {clipped}")
                shot(app, f"page-{number}-{width}-{look}")
        t.expect(app.send("squeeze", sel={"cls": "QLabel", "text": "Соединение"}, w=20, h=20), "a text that is cut off is noticed")
        app.click(name="moreProtection")
        app.click(a11y="Управление из других программ")
        app.send("scroll", sel={"cls": "QScrollArea"})
        shot(app, f"page-3-more-{look}")
        for button, title in windows.items():
            app.click(a11y=button, cls="QAbstractButton")
            app.wait(cls="QDialog", window=title)
            time.sleep(0.3)
            sheet = app.wait(cls="QDialog", window=title)
            # The made-up screen is 800 x 800. On a real one a sheet may be as high as it needs.
            highest = 720 if PLATFORM == "offscreen" else 960
            t.expect(sheet["geometry"][2] <= 780 and sheet["geometry"][3] <= highest, f"{title} fits a small screen: {sheet['geometry'][2:]}")
            clipped = [w["text"] for w in app.find(window=title) if w["cut"]]
            t.expect(not clipped, f"{title}: texts that are cut off: {clipped}")
            shot(app, f"sheet-{list(windows).index(button)}-{look}", cls="QDialog", window=title)
            app.key("Esc")
            app.gone(cls="QDialog", window=title)
    save = dict(cls="QPushButton", name="primary")

    app.click(a11y="Правила и DNS", cls="QAbstractButton")
    app.type("tls://9.9.9.9", cls="QLineEdit", a11y="Через VPN")
    app.send("click", sel={"cls": "QCheckBox", "text": "DNS по правилам"}, at=[10, 10])
    app.click(**save)
    app.gone(cls="QDialog", window="Правила и DNS")
    t.expect((app.setting("remote_dns"), app.setting("enable_dns_routing")) == ("tls://9.9.9.9", "false"),
             f"DNS is saved: {app.setting('remote_dns')}, {app.setting('enable_dns_routing')}")

    app.click(a11y="Порты и ключи", cls="QAbstractButton")
    before, other = app.text(a11y="Порт"), str(free_port())
    app.type("0", a11y="Порт")
    app.click(**save)
    t.expect(bool(app.find(cls="QDialog", window="Локальный доступ")) and app.setting("inbound_socks_port") == before, "port 0 is refused")
    app.type(other, a11y="Порт")
    app.click(**save)
    app.gone(cls="QDialog", window="Локальный доступ")
    t.expect(app.setting("inbound_socks_port") == other, "the port is saved")

    app.click(a11y="Одноразовые коды", cls="QAbstractButton")
    for _ in range(2):
        app.type("otpauth://totp/Пример:anna?secret=JBSWY3DPEHPK3PXP&issuer=Пример", a11y="Новый код")
        app.click(cls="QPushButton", text="Добавить", window="Одноразовые коды")
    t.expect(app.rows(a11y="Одноразовые коды", cls="QListWidget")["count"] == 1, "a code is added once")
    t.expect(bool(app.find(cls="QLabel", has="Уже есть")), "the second time it says so")
    shot(app, "sheet-code", cls="QDialog", window="Одноразовые коды")
    app.key("Esc")
    folder = app.data
    t.expect(stop(app) == 0, "exit code 0")
    app = t.start(folder)
    t.expect((app.setting("remote_dns"), app.setting("inbound_socks_port")) == ("tls://9.9.9.9", other), "the settings outlive a restart")
    app.click(cls="Fenosa::NavButton", text="Настройки")
    app.click(a11y="Одноразовые коды", cls="QAbstractButton")
    t.expect(app.rows(a11y="Одноразовые коды", cls="QListWidget")["count"] == 1, "so does the code")


@check
def latency(t):
    """1, 7. The latency test: HTTP GET through each server, the filter, "Самый быстрый", cancelling."""
    fast, slow, dead = t.fx.server(0.01), t.fx.server(0.5), t.fx.server(dead=True)
    folder = t.data(url_test_timeout_ms="0", sub_auto_update="-5")
    app = t.start(folder)
    links = [link(slow, "Медленный 1"), link(dead, "Мёртвый"), link(fast, "Быстрый"), link(slow, "Медленный 2")]
    t.subscribe(app, "one", "Локальная", links)
    app.click(cls="Fenosa::ActionTile", has="Проверить задержку")
    app.wait(20, cls="Fenosa::ActionTile", has="Остановить")
    app.wait(60, cls="Fenosa::ActionTile", has="Проверить задержку")
    t.expect(t.fx.times("/generate_204") >= 3, f"the web server got {t.fx.times('/generate_204')} requests through the servers")
    order = names(app)
    t.expect(order[0] == "Быстрый", f"sorted by latency: {order}")
    with app.database() as db:
        results = dict(db.execute("SELECT name, latency FROM profiles"))
    t.expect(results["Быстрый"] > 0 and results["Медленный 1"] > results["Быстрый"] and results["Мёртвый"] == -1, f"results: {results}")
    # The filter: the tile measures what is shown, "Самый быстрый" the whole subscription.
    app.key("Ctrl+F")
    app.type("Медленный", a11y="Найти сервер")
    seen = len(t.fx.proxied[fast])
    app.click(cls="Fenosa::ActionTile", has="Проверить задержку")
    time.sleep(0.5)
    app.wait(60, cls="Fenosa::ActionTile", has="Проверить задержку")
    t.expect(len(t.fx.proxied[fast]) == seen, "with a filter only the shown servers are measured")
    app.click(cls="Fenosa::PillButton", has="быстр")
    app.wait(60, cls="Fenosa::Hero", has="Подключено")
    hero = app.wait(cls="Fenosa::Hero")["a11y"]
    t.expect("Быстрый" in hero, f"the fastest of the whole subscription, though the filter hides it: {hero}")
    # Cancelling keeps the connection.
    app.type("", a11y="Найти сервер")
    app.click(cls="Fenosa::PillButton", has="быстр")
    app.click(cls="Fenosa::ActionTile", has="Остановить")
    app.wait(20, cls="Fenosa::ActionTile", has="Проверить задержку")
    time.sleep(1)
    hero = app.wait(cls="Fenosa::Hero")["a11y"]
    t.expect("Подключено" in hero and "Быстрый" in hero, f"after cancelling: {hero}")
    # Nobody answers: the connection stays too.
    t.fx.web.shutdown()
    t.fx.web.server_close()
    app.click(cls="Fenosa::PillButton", has="быстр")
    app.wait(20, cls="Fenosa::ActionTile", has="Остановить")
    app.wait(60, cls="Fenosa::ActionTile", has="Проверить задержку")
    time.sleep(1)
    hero = app.wait(cls="Fenosa::Hero")["a11y"]
    t.expect("Быстрый" in hero and "Отключено" not in hero, f"nobody answered: {hero}")


def run(name, exe):
    case = Case(exe)
    begin = time.time()
    try:
        CHECKS[name](case)
    except Exception as error:  # noqa: BLE001 - a broken check is a failed check
        case.failures.append(f"{type(error).__name__}: {error}")
        if not isinstance(error, AssertionError):
            case.failures.append(traceback.format_exc(limit=-3))
        for app in case.apps[-1:]:
            if app.alive():
                try:
                    shot(app, "failed-" + name)
                    case.failures.append("on screen: " + "; ".join(
                        w["text"] or w["a11y"] for w in app.find() if (w["text"] or w["a11y"]) and w["class"] not in ("Fenosa::NavButton",))[:900])
                except Exception as other:  # noqa: BLE001
                    case.failures.append(f"(no picture: {other})")
    finally:
        case.close()
    return name, case, time.time() - begin


def main():
    global SHOTS
    arguments = sys.argv[1:]
    jobs = 2 if PLATFORM == "offscreen" else 1  # on a real screen only one window at a time is the active one, which gets the keys
    if "--jobs" in arguments:
        at = arguments.index("--jobs")
        jobs = int(arguments[at + 1])
        del arguments[at:at + 2]
    if "--shots" in arguments:
        at = arguments.index("--shots")
        SHOTS = os.path.abspath(arguments[at + 1])
        os.makedirs(SHOTS, exist_ok=True)
        del arguments[at:at + 2]
    exe, wanted = os.path.abspath(arguments[0]), arguments[1:] or list(CHECKS)
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        for future in concurrent.futures.as_completed([pool.submit(run, name, exe) for name in wanted]):
            name, case, seconds = future.result()
            failed += bool(case.failures)
            print(f"{'FAIL' if case.failures else 'ok  '} {name} ({seconds:.0f} s) {(CHECKS[name].__doc__ or '').strip()}")
            for text in case.notes:
                print("       +", text)
            for text in case.failures:
                print("     !!!", text)
            sys.stdout.flush()
    print(f"{len(wanted) - failed} of {len(wanted)} checks passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
