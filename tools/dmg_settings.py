# dmgbuild settings for the Trak92 disk image (see tools/make_dmg.sh, which runs dmgbuild with this file):
#
#   dmgbuild -s tools/dmg_settings.py -D app=build/Trak92.app -D background=build/dmg-background.tiff -D icon=build/Trak92.app/Contents/Resources/AppIcon.icns "Trak92 0.1.0" out.dmg
#
# dmgbuild writes the window layout straight into the image (no Finder, no AppleScript), so it works without a desktop session. This file is exec'd by dmgbuild,
# which provides `defines`. The window size and the two icon positions must match the background that `trak92 --shot ... dmgbg` draws (src/main.c, dmg_background),
# which puts an arrow between them.

app_path = defines["app"]                      # noqa: F821 - provided by dmgbuild
background_path = defines["background"]        # noqa: F821
app_name = app_path.rstrip("/").split("/")[-1]  # "Trak92.app"

format = "UDZO"
files = [app_path]
symlinks = {"Applications": "/Applications"}
if "icon" in defines:                          # noqa: F821 - the volume's own icon
    icon = defines["icon"]                     # noqa: F821

background = background_path
window_rect = ((200, 120), (660, 400))         # (position on the screen), (width, height)
icon_size = 128
text_size = 14
icon_locations = {
    app_name: (170, 210),
    "Applications": (490, 210),
}

show_status_bar = False
show_tab_view = False
show_toolbar = False
show_pathbar = False
show_sidebar = False
default_view = "icon-view"
arrange_by = None
