# TechieVideoEditor website

A static product site and feature guide for TechieVideoEditor: downloads for macOS, Windows and Linux, plus every feature with screenshots, where to find it in the app, and steps to use it. Plain HTML, CSS and JavaScript with no build step and no backend.

- `index.html`: the editor window as a map; choose an area to see its features.
- `download.html`: customer product download page for macOS, Windows and Linux.
- `features.html`: every feature by topic, with search and area filters.
- `feature.html#<id>`: one feature.
- `shortcuts.html` and `start.html`: keyboard shortcuts, and installing and making your first edit.

## Publishing releases

Place only the latest build artifact in each platform folder before publishing the `web/` directory to any static host:

- `releases/mac/TechieVideoEditor.dmg`
- `releases/windows/TechieVideoEditor-Setup.exe`
- `releases/linux/TechieVideoEditor.AppImage`
- `releases/linux/TechieVideoEditor.deb`

Every link in the site is relative, so `web/` can be opened locally or hosted at any root or sub-path.
