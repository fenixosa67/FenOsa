"""Prints what is important of every crash report of Feno and moves it away."""
import glob, json, os, sys
found = sorted(glob.glob(os.path.expanduser("~/Library/Logs/DiagnosticReports/**/Feno*.ips"), recursive=True))
for path in found:
    text = open(path, encoding="utf-8", errors="replace").read()
    head, body = text.split("\n", 1)
    r = json.loads(body)
    print("\n#####", sys.argv[1], os.path.basename(path), {k: r.get(k) for k in ("procLaunch", "captureTime", "parentProc", "exception", "termination", "asi", "vmRegionInfo")})
    images = r.get("usedImages", [])
    def show(frames, count=45):
        for f in frames[:count]:
            image = images[f["imageIndex"]].get("name", "?") if f.get("imageIndex", -1) < len(images) else "?"
            print(f"   {image:28.28} {f.get('symbol', hex(f.get('imageOffset', 0)))[:170]} +{f.get('symbolLocation', 0)}")
    if r.get("lastExceptionBacktrace"):
        print("  exception"); show(r["lastExceptionBacktrace"])
    for n, t in enumerate(r.get("threads", [])):
        if t.get("triggered"):
            print("  thread", n, t.get("name", ""), t.get("queue", "")); show(t["frames"])
    os.makedirs("crashes", exist_ok=True)
    os.replace(path, f"crashes/{sys.argv[1]}-{os.path.basename(path)}")
print(f"{sys.argv[1]}: {len(found)} crash reports")
