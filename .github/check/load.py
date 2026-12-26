"""load.py <Feno executable> <seconds>: a connected Feno under load, with latency tests and reconnections in between. Everything stays on this computer."""
import asyncio, os, socket, struct, sys, threading, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../tests/ui"))
from checks import Case, connect, stop  # noqa: E402
from harness import children_of, link, memory_mb  # noqa: E402

exe, seconds = os.path.abspath(sys.argv[1]), int(sys.argv[2])
wrong = []


def expect(ok, what):
    print(("  +  " if ok else " !!! ") + what, flush=True)
    if not ok:
        wrong.append(what)


def server(web):
    """A SOCKS5 server that leads every name to the web server of the test."""
    ready = threading.Event()
    port = []

    async def pump(reader, writer):
        try:
            while data := await reader.read(262144):
                writer.write(data)
                await writer.drain()
        except OSError:
            pass
        finally:
            writer.close()

    async def client(reader, writer):
        try:
            await reader.readexactly((await reader.readexactly(2))[1])
            writer.write(b"\x05\x00")
            kind = (await reader.readexactly(4))[3]
            await reader.readexactly({1: 4, 4: 16}.get(kind) or (await reader.readexactly(1))[0])
            await reader.readexactly(2)
            up_reader, up_writer = await asyncio.open_connection("127.0.0.1", web)
            writer.write(b"\x05\x00\x00\x01" + b"\0" * 6)
            await asyncio.gather(pump(reader, up_writer), pump(up_reader, writer))
        except (OSError, asyncio.IncompleteReadError):
            writer.close()

    async def main():
        listener = await asyncio.start_server(client, "127.0.0.1", 0, backlog=512)
        port.append(listener.sockets[0].getsockname()[1])
        ready.set()
        await listener.serve_forever()

    threading.Thread(target=lambda: asyncio.run(main()), daemon=True).start()
    ready.wait(10)
    return port[0]


def ask(local, path, keep=False):
    """The bytes of http://load.test/<path> through Feno; with keep an open connection that carries nothing."""
    s = socket.create_connection(("127.0.0.1", local), 10)
    s.settimeout(20)
    s.sendall(b"\x05\x01\x00")
    if s.recv(2) != b"\x05\x00":
        raise OSError("refused")
    s.sendall(b"\x05\x01\x00\x03\x09load.test" + struct.pack("!H", 80))
    if s.recv(10)[1:2] != b"\0":
        raise OSError("no way")
    if keep:
        return s
    with s:
        s.sendall(f"GET {path} HTTP/1.1\r\nHost: load.test\r\nConnection: close\r\n\r\n".encode())
        head = b""
        while b"\r\n\r\n" not in head:
            more = s.recv(65536)
            if not more:
                raise OSError("ended early")
            head += more
        head, body = head.split(b"\r\n\r\n", 1)
        size = next(int(line.split(b":")[1]) for line in head.split(b"\r\n") if line.lower().startswith(b"content-length"))
        got = len(body)
        while got < size:
            more = s.recv(1 << 20)
            if not more:
                raise OSError(f"ended after {got} of {size}")
            got += len(more)
        return got


def choosing(port, name, question):
    """A configuration that chooses between three servers itself, as providers send it."""
    def out(tag, kind, **settings):
        return {"tag": tag, "protocol": kind, "settings": settings}
    way = {"servers": [{"address": "127.0.0.1", "port": port}]}
    return {"remarks": name, "outbounds": [out("proxy-1", "socks", **way), out("proxy-2", "socks", **way), out("proxy-3", "blackhole"), out("direct", "freedom")],
            "observatory": {"subjectSelector": ["proxy"], "probeUrl": question, "probeInterval": "1s", "enableConcurrency": True},
            "routing": {"balancers": [{"tag": "best", "selector": ["proxy"], "strategy": {"type": "leastPing"}, "fallbackTag": "proxy-3" if name.endswith("0") else "proxy-1"}],
                        "rules": [{"type": "field", "network": "tcp,udp", "balancerTag": "best"}]}}


def run(title, silent=0, **settings):
    print(f"== {title}", flush=True)
    t = Case(exe)
    try:
        t.fx.web.socket.listen(512)  # five are too few for so many at once
        port = server(t.fx.port)
        app = t.start(t.data(sub_auto_update="-5", **settings))
        servers = [choosing(port, f"Автовыбор {n}", t.fx.url("/generate_204")) for n in range(6)]
        t.subscribe(app, "one", "Нагрузка", servers)
        connect(t, app, row=0)
        core, local = children_of(app.process.pid), int(app.setting("inbound_socks_port"))
        expect(len(core) == 1, f"one core: {core}")
        end, total, errors, done, kept = time.time() + seconds, [0], [], [0], []
        for _ in range(silent):
            kept.append(ask(local, "", keep=True))

        def work(n):
            while time.time() < end:
                try:
                    total[0] += ask(local, "/file" if n % 3 else "/generate_204")
                    done[0] += 1
                except OSError as error:
                    errors.append(f"{time.time() - end + seconds:.1f} s, request {n}: {error}")
                    time.sleep(0.2)

        workers = [threading.Thread(target=work, args=(n,), daemon=True) for n in range(12)]
        for worker in workers:
            worker.start()
        memory, tests, began = [], 0, time.time()
        while time.time() < end:
            app.click(cls="Fenosa::ActionTile", has="Проверить задержку")
            app.wait(60, cls="Fenosa::ActionTile", has="Проверить задержку")
            tests += 1
            memory.append(memory_mb(core[0]))
            time.sleep(3)
        for worker in workers:
            worker.join(30)
        took = time.time() - began
        with app.database() as db:
            results = [ms for ms, in db.execute("SELECT latency FROM profiles")]
        expect(children_of(app.process.pid) == core, "the core is the same one")
        expect(done[0] > 100 and not errors, f"{done[0]} requests, {total[0] * 8 / took / 1e9:.2f} Gbit/s, {len(errors)} errors {errors[:3]}")
        expect(tests > 3 and all(ms > 0 for ms in results), f"{tests} latency tests, the last one: {results} ms")
        half = len(memory) // 2
        expect(max(memory[half:]) < max(memory[:half]) * 1.5 + 60, f"memory of the core, MB: {[round(m) for m in memory[::max(1, len(memory) // 12)]]}")
        if silent:
            closed = 0
            for s in kept:
                s.settimeout(0.05)
                try:
                    closed += not s.recv(1)
                except TimeoutError:
                    pass
                except OSError:
                    closed += 1
            expect(closed == silent, f"{closed} of {silent} silent connections were closed")
        for n in range(8):
            app.click(cls="Fenosa::PowerButton")
            app.wait(20, cls="Fenosa::Hero", has="Отключено")
            app.click(cls="Fenosa::PowerButton")
            app.wait(30, cls="Fenosa::Hero", has="Подключено")
        expect(ask(local, "/file") == 2 << 20, "connected again 8 times, and it still works")
        expect(children_of(app.process.pid) == core, "still the same core")
        expect(stop(app) == 0, "ended in order")
    except Exception as error:  # noqa: BLE001
        expect(False, f"{type(error).__name__}: {error}")
    finally:
        t.close()
        wrong.extend(t.failures)


run("the usual settings")
run("small limits", silent=30, core_memory_mib=128, tcp_connection_limit=40, connection_idle_seconds=30)
print(f"{len(wrong)} failures")
sys.exit(bool(wrong))
