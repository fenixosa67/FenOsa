# FenOsa · GPL-3.0 · What the window of the disk image looks like. script/build_dmg.sh hands this file to dmgbuild.
import os

app = defines["app"]
art = defines["art"]

format = "ULMO"  # small, and known since macOS 10.15
filesystem = "HFS+"
files = [app]
symlinks = {"Applications": "/Applications"}
icon = defines["icon"]

# The picture is 640 x 440 points, and its double is next to it. The arrow in it lies between these two places.
background = os.path.join(art, "mac.png")
# With the bar of the title, which takes 22 to 32 points: the window ends inside the picture on every macOS.
window_rect = ((200, 140), (640, 448))
icon_locations = {os.path.basename(app): (170, 212), "Applications": (470, 212)}
default_view = "icon-view"
icon_size = 112
text_size = 13
show_status_bar = show_tab_view = show_toolbar = show_pathbar = show_sidebar = False
