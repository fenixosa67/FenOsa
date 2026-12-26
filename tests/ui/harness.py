# FenOsa · 2026-12-22 · GPL-3.0
"""Runs a built FenOsa on made-up data and drives it through the fenosadriver plugin (driver.cpp).

Nothing outside a temporary folder is touched: the program gets its own data folder, no real subscription, no Tun and no
system proxy. Servers of the test subscriptions are small SOCKS5 proxies of this script on 127.0.0.1.
"""
import hashlib, http.server, json, os, select, shutil, socket, socketserver, sqlite3, struct, subprocess, sys, tempfile, threading, time


class Fixtures:
    """Local web server (subscriptions, the latency address, a file for the speed test) and SOCKS5 servers."""

    def __init__(self):
        self.drip = set()
        self.subscriptions = {}  # name -> (list of links or of Xray configurations, dict of headers)
        self.for_app = {}  # (name of a subscription, app) -> another list for this app
        self.only_for = {}  # name of a subscription -> the only app that gets it; the others get an error 502 without a word
        self.hits = {}  # path -> times of the requests
        self.user_agents = []
        self.headers = {}  # path -> names of the headers of each request
        self.release, self.package = None, b""  # what stands for the latest release of GitHub: its version, and the file for every system
        self.files = {}  # path -> what stands there
        self.release_sum = None  # of the package; None: the right one
        self.proxied = {}  # port of the SOCKS5 server -> list of targets
        self._servers = []
        fixtures = self

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, *_):
                pass

            def do_HEAD(self):
                self.do_GET()

            def do_GET(self):
                path = self.path.split("?")[0]
                fixtures.hits.setdefault(path, []).append(time.time())
                fixtures.user_agents.append(self.headers.get("User-Agent"))
                fixtures.headers.setdefault(path, []).append(list(self.headers))
                code, body, headers = 200, b"", {}
                app = (self.headers.get("User-Agent") or "").split("/")[0]
                if path.startswith("/sub/") and fixtures.only_for.get(path[5:], app) != app:
                    code = 502
                elif path.startswith("/sub/") and path[5:] in fixtures.subscriptions:
                    links, headers = fixtures.subscriptions[path[5:]]
                    links = fixtures.for_app.get((path[5:], app), links)
                    whole = links and isinstance(links[0], dict)
                    body = (json.dumps(links, ensure_ascii=False) if whole else "\n".join(links)).encode()
                elif path == "/generate_204":
                    code = 204
                elif path == "/releases/latest/download/SHA256SUMS" and fixtures.release:
                    code, headers = 302, {"Location": fixtures.url(f"/releases/download/v{fixtures.release}/SHA256SUMS")}
                elif path == f"/releases/download/v{fixtures.release}/SHA256SUMS":
                    digest = fixtures.release_sum or hashlib.sha256(fixtures.package).hexdigest()
                    body = "".join(f"{digest}  Feno-{system}.zip\n" for system in ("windows-amd64", "macos-arm64", "macos-amd64", "linux-amd64")).encode()
                elif path.startswith(f"/releases/download/v{fixtures.release}/"):
                    body = fixtures.package
                elif path in fixtures.files:
                    body = fixtures.files[path]
                elif path == "/file":
                    body = b"\0" * (2 << 20)
                else:
                    code = 404
                self.send_response(code)
                for key, value in headers.items():
                    self.send_header(key, value)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                if self.command == "GET":
                    if path in fixtures.drip:
                        for byte in body:
                            self.wfile.write(bytes([byte]))
                            time.sleep(0.75)
                    else:
                        self.wfile.write(body)

        class Web(socketserver.ThreadingMixIn, http.server.HTTPServer):
            daemon_threads = True

            def handle_error(self, request, client_address):
                pass  # The program may hang up whenever it likes.

        self.web = Web(("127.0.0.1", 0), Handler)
        self.port = self.web.server_address[1]
        threading.Thread(target=self.web.serve_forever, daemon=True).start()

    def url(self, path):
        return f"http://127.0.0.1:{self.port}{path}"

    def times(self, path):
        return len(self.hits.get(path, []))

    def server(self, delay=0.0, dead=False):
        """A SOCKS5 server; `delay` seconds are added to every request, a dead one never answers."""
        listener = socket.create_server(("127.0.0.1", 0))
        port = listener.getsockname()[1]
        self.proxied[port] = []

        def relay(client):
            try:
                with client:
                    client.settimeout(30)
                    if dead:
                        while client.recv(4096):
                            pass
                        return
                    client.recv(1)
                    client.recv(client.recv(1)[0])
                    client.sendall(b"\x05\x00")
                    kind = client.recv(4)
                    if kind[3] == 1:
                        host = socket.inet_ntoa(client.recv(4))
                    elif kind[3] == 3:
                        host = client.recv(client.recv(1)[0]).decode()
                    else:
                        host = socket.inet_ntop(socket.AF_INET6, client.recv(16))
                    target = (host, struct.unpack("!H", client.recv(2))[0])
                    self.proxied[port].append(target)
                    # Only this computer: a test must not reach the internet.
                    if host not in ("127.0.0.1", "localhost") or kind[1] != 1:
                        client.sendall(b"\x05\x02\x00\x01" + b"\0" * 6)
                        return
                    with socket.create_connection(target, 10) as upstream:
                        client.sendall(b"\x05\x00\x00\x01" + b"\0" * 6)
                        while True:
                            ready, _, _ = select.select([client, upstream], [], [], 30)
                            if not ready:
                                return
                            for side in ready:
                                data = side.recv(65536)
                                if not data:
                                    return
                                if side is client:
                                    time.sleep(delay)
                                (upstream if side is client else client).sendall(data)
            except (OSError, IndexError):
                pass

        def accept():
            while True:
                try:
                    client, _ = listener.accept()
                except OSError:
                    return
                threading.Thread(target=relay, args=(client,), daemon=True).start()

        threading.Thread(target=accept, daemon=True).start()
        self._servers.append(listener)
        return port


def through(port, host, seconds=5):
    """Asks for http://host/ through the local port of FenOsa; what comes back does not matter, the servers note who came."""
    try:
        with socket.create_connection(("127.0.0.1", port), seconds) as s:
            s.settimeout(seconds)
            s.sendall(b"\x05\x01\x00")
            if s.recv(2) != b"\x05\x00":
                raise AssertionError("the local port wants a password")
            name = host.encode()
            s.sendall(b"\x05\x01\x00\x03" + bytes([len(name)]) + name + struct.pack("!H", 80))
            s.recv(10)
            s.sendall(f"GET / HTTP/1.0\r\nHost: {host}\r\n\r\n".encode())
            s.recv(1024)
    except OSError:
        pass


def link(port, name):
    from urllib.parse import quote
    return f"socks5://127.0.0.1:{port}#{quote(name)}"


# A packed Feno.app brings only the window system of the Mac along: FENOSA_PLATFORM=cocoa.
PLATFORM = os.environ.get("FENOSA_PLATFORM", "offscreen")


class App:
    def __init__(self, exe, data=None, args=(), platform=PLATFORM, env=None):
        self.data = data or tempfile.mkdtemp(prefix="fenosa-test-")
        self._listener = socket.create_server(("127.0.0.1", 0))
        environment = dict(os.environ, QT_QPA_PLATFORM=platform, QT_LOGGING_TO_CONSOLE="1", QT_QPA_FONTDIR=os.environ.get("QT_QPA_FONTDIR", "C:/Windows/Fonts" if sys.platform == "win32" else ""),
                           QT_QPA_GENERIC_PLUGINS=f"fenosadriver:{self._listener.getsockname()[1]}", **(env or {}))
        self.output = open(os.path.join(self.data, "output.txt"), "ab")
        self.started = time.time()
        self.stopped = False  # by kill(), not by itself
        self.process = subprocess.Popen([exe, "-appdata", self.data, *args], env=environment, stdout=self.output,
                                        stderr=self.output, stdin=subprocess.DEVNULL)
        self._listener.settimeout(60)
        self._socket, _ = self._listener.accept()
        self._reader = self._socket.makefile("r", encoding="utf-8")
        self._id = 0

    def send(self, op, timeout=30, **args):
        self._id += 1
        self._socket.settimeout(timeout)
        self._socket.sendall((json.dumps({"op": op, "id": self._id, **args}) + "\n").encode())
        while True:
            line = self._reader.readline()
            if not line:
                raise ConnectionError("the program has gone")
            answer = json.loads(line)
            if answer["id"] == self._id:
                if not answer["ok"]:
                    raise AssertionError(f"{op} {args}: {answer['error']}")
                return answer.get("value")

    def find(self, **sel):
        return self.send("find", sel=sel)

    def wait(self, timeout=15, **sel):
        """Waits until a matching widget is shown and returns it."""
        return self.until(lambda: self.find(**sel), timeout, f"widget {sel}")[0]

    def gone(self, timeout=15, **sel):
        self.until(lambda: not self.find(**sel), timeout, f"no widget {sel}")

    @staticmethod
    def until(check, timeout=15, what="condition"):
        end = time.time() + timeout
        while True:
            value = check()
            if value:
                return value
            if time.time() > end:
                raise AssertionError(f"timed out after {timeout} s: {what}")
            time.sleep(0.1)

    def click(self, timeout=15, **sel):
        self.wait(timeout, **sel)
        self.send("click", sel=sel)
        time.sleep(0.15)

    def menu(self, text=None, timeout=15):
        """The items of the open popup menu, or a click on one of them."""
        end = time.time() + timeout
        while True:
            try:
                return self.send("menu", **({"text": text} if text else {}))
            except AssertionError:
                if time.time() > end:
                    raise
                time.sleep(0.1)

    def key(self, keys, **sel):
        self.send("key", keys=keys, **({"sel": sel} if sel else {}))

    def type(self, text, **sel):
        self.wait(**sel)
        return self.send("type", text=text, sel=sel)

    def text(self, **sel):
        return self.wait(**sel)["text"]

    def rows(self, limit=20, **sel):
        return self.send("rows", sel=sel or {"name": "servers"}, limit=limit)

    def grab(self, path, **sel):
        return self.send("grab", sel=sel or {"cls": "QMainWindow"}, path=path)

    def alive(self):
        return self.process.poll() is None

    def wait_exit(self, timeout=30):
        return self.process.wait(timeout)

    def database(self):
        config = next(os.path.join(d, f) for d, _, files in os.walk(self.data) for f in files if f == "fenosa.db")
        return sqlite3.connect(config)

    def setting(self, key):
        with self.database() as db:
            row = db.execute("SELECT value FROM settings WHERE key = ?", (key,)).fetchone()
        return row and row[0]

    def kill(self):
        """Stops only the process this object started."""
        if self.alive():
            self.stopped = True
            self.process.kill()
            self.process.wait(10)
        self.output.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.kill()


def change_settings(data, **values):
    """Edits the settings of a stopped program."""
    path = next(os.path.join(d, f) for d, _, files in os.walk(data) for f in files if f == "fenosa.db")
    db = sqlite3.connect(path)
    with db:
        for key, value in values.items():
            db.execute("INSERT INTO settings(key, value) VALUES(?, ?) ON CONFLICT(key) DO UPDATE SET value = excluded.value", (key, str(value)))
    db.close()


class Processes:
    """Processes held from now on: once one has ended, Windows gives its number to the next program that starts."""

    def __init__(self, pids):
        self.pids = pids
        if sys.platform == "win32":
            import ctypes
            from ctypes import wintypes
            self.kernel = ctypes.WinDLL("kernel32")
            self.kernel.OpenProcess.restype = wintypes.HANDLE
            self.kernel.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
            self.kernel.CloseHandle.argtypes = [wintypes.HANDLE]
            self.handles = {pid: self.kernel.OpenProcess(0x100000, False, pid) for pid in pids}  # SYNCHRONIZE

    def running(self):
        if sys.platform == "win32":
            return [pid for pid, handle in self.handles.items() if handle and self.kernel.WaitForSingleObject(handle, 0) == 0x102]
        return [pid for pid in self.pids if subprocess.run(["ps", "-p", str(pid)], capture_output=True).returncode == 0]

    def __del__(self):
        for handle in getattr(self, "handles", {}).values():
            if handle:
                self.kernel.CloseHandle(handle)


def children_of(pid):
    """Process ids started by `pid` (the core), for the check that they end with it."""
    if sys.platform != "win32":
        out = subprocess.run(["ps", "-eo", "pid=,ppid="], capture_output=True, text=True).stdout
        return [int(a) for a, b in (line.split() for line in out.splitlines()) if int(b) == pid]
    import ctypes
    from ctypes import wintypes

    class Entry(ctypes.Structure):
        _fields_ = [("size", wintypes.DWORD), ("usage", wintypes.DWORD), ("pid", wintypes.DWORD), ("heap", ctypes.c_void_p),
                    ("module", wintypes.DWORD), ("threads", wintypes.DWORD), ("parent", wintypes.DWORD), ("priority", wintypes.LONG),
                    ("flags", wintypes.DWORD), ("exe", ctypes.c_char * 260)]

    kernel = ctypes.WinDLL("kernel32")
    kernel.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    kernel.Process32First.argtypes = kernel.Process32Next.argtypes = [wintypes.HANDLE, ctypes.POINTER(Entry)]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    snapshot = kernel.CreateToolhelp32Snapshot(2, 0)
    entry = Entry(size=ctypes.sizeof(Entry))
    found = []
    more = kernel.Process32First(snapshot, ctypes.byref(entry))
    while more:
        if entry.parent == pid:
            found.append(entry.pid)
        more = kernel.Process32Next(snapshot, ctypes.byref(entry))
    kernel.CloseHandle(snapshot)
    return found


def memory_mb(pid):
    """Private memory of a process in megabytes (Windows) or its resident size elsewhere."""
    if sys.platform != "win32":
        return int(subprocess.run(["ps", "-o", "rss=", "-p", str(pid)], capture_output=True, text=True).stdout) / 1024
    import ctypes
    from ctypes import wintypes

    class Counters(ctypes.Structure):
        _fields_ = [("cb", wintypes.DWORD), ("faults", wintypes.DWORD)] + [(n, ctypes.c_size_t) for n in (
            "peak_ws", "ws", "peak_paged", "paged", "peak_nonpaged", "nonpaged", "pagefile", "peak_pagefile", "private")]

    kernel = ctypes.WinDLL("kernel32")
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.K32GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.POINTER(Counters), wintypes.DWORD]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    process = kernel.OpenProcess(0x1000, False, pid)
    counters = Counters(cb=ctypes.sizeof(Counters))
    kernel.K32GetProcessMemoryInfo(process, ctypes.byref(counters), counters.cb)
    kernel.CloseHandle(process)
    return counters.private / 1048576


def remove(folder):
    """Deletes a data folder made by App."""
    if os.path.basename(folder).startswith("fenosa-test-"):
        shutil.rmtree(folder, ignore_errors=True)
