# Contents and window of the disk image, for dmgbuild. SPDX-License-Identifier: MIT
app = defines["app"]
files = [app]
symlinks = {"Applications": "/Applications"}
icon = app + "/Contents/Resources/AppIcon.icns"
background = defines["background"]
format = "UDZO"
filesystem = "HFS+"
# Tall enough for the names to show even with every bar of the Finder visible.
window_rect = ((200, 200), (560, 430))
default_view = "icon-view"
show_status_bar = show_tab_view = show_toolbar = show_pathbar = show_sidebar = False
icon_size = 112
text_size = 13
icon_locations = {"Twintune.app": (150, 165), "Applications": (410, 165)}
