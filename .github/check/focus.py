"""focus.py <Feno executable>: does Ctrl+Q arrive while another program is the active one?"""
import os, subprocess, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../tests/ui"))
from checks import Case, open_sites  # noqa: E402


def front():
    asn = subprocess.run(["lsappinfo", "front"], capture_output=True, text=True).stdout.strip()
    return subprocess.run(["lsappinfo", "info", "-only", "name", asn], capture_output=True, text=True).stdout.strip()


for other in (False, True):
    t = Case(os.path.abspath(sys.argv[1]))
    try:
        app = t.start(t.data())
        open_sites(app, "Через VPN")
        app.click(cls="QPlainTextEdit", a11y="Адреса сайтов, по одному на строку")
        if other:
            subprocess.run(["open", "-a", "Calculator"])
            time.sleep(4)
        print("another program is active:", other, front())
        app.key("Ctrl+Q", cls="QPlainTextEdit", a11y="Адреса сайтов, по одному на строку")
        try:
            print("   it ends with the code", app.wait_exit(8))
        except subprocess.TimeoutExpired:
            print("   it goes on")
    finally:
        t.close()
        subprocess.run(["pkill", "-x", "Calculator"])
