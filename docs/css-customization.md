---
layout: default
title: CSS Customization
nav_order: 4
---

# CSS Customization

This guide is for experienced users familiar with GTK 3 CSS.
For layout changes, start with [MeowMenu’s graphical preferences](configuration).

Choose [Classic](presets) for a traditional launcher. Use Preferences to
switch between list and grid, move the sidebar, or show Places, Profile
and Session controls.

## Find the right selector

MeowMenu uses the active GTK theme. In GTK Inspector, `#` identifies a
widget by name and `.` selects a style class. The panel button lives outside
the menu window, so a rule scoped to the window cannot reach the button.
Whisker Menu selectors such as `#whiskermenu-button` and `#whiskermenu-window`
do not target MeowMenu.

### Panel and menu

| Selector | Target |
|---|---|
| `#meowmenu-button` | Panel button that opens the menu. |
| `#meowmenu-window` | Open menu window. Use this name to scope rules for its children. |
| `.meowmenu` | Style class on that same window. MeowMenu sets its background to control opacity. |
| `.meowmenu .contents` | Stack holding the main content below the header. |
| `.meowmenu .applications-area` | Stack for Favorites, Recent, applications, search results and Places. |

### Search, categories and Places

| Selector | Target |
|---|---|
| `.meowmenu .search-area` | Container around the search field. Use `.meowmenu .search-area entry` for the text entry itself. |
| `.meowmenu .categories` | Category strip. Its position follows the sidebar setting. |
| `.meowmenu .category-button` | One category button. Its background can cover the strip beneath it. |
| `.meowmenu .places-mode-selector` | Container for the Applications and Places toggles when the switch is visible. Use `.meowmenu .places-mode-selector button` for the individual toggles. |

### Application results

Both views use `.meowmenu .launchers`. To change only one view, match the
widget type and class together.

| Selector | Target |
|---|---|
| `.meowmenu treeview.launchers` | List view. Rows share the tree view’s rendering. |
| `.meowmenu iconview.launchers` | Grid view. A list row rule misses these icons. |

### Profile and session

| Selector | Target |
|---|---|
| `.meowmenu .title-area` | Header container. Its contents depend on the layout. |
| `.meowmenu .profile-picture` | Profile image when shown. Text color may leave the image unchanged. |
| `.meowmenu .profile-username` | Label showing the user’s name. |
| `.meowmenu .commands-area` | Container for session commands grouped in the header. |
| `.meowmenu .command-button` | Individual command button. Use this when commands move outside the header. |

## Check a rule that has no effect

User CSS takes precedence over theme CSS. MeowMenu also sets backgrounds
and draws focus indicators, so a rule in a theme can behave differently
when moved into your personal stylesheet. Keep focus, hover and selection
distinct, especially when changing backgrounds.

Inspect the active widget in GTK Inspector. A container and its children
can paint separate backgrounds. Prefer the names and classes above to paths
like `frame > stack > box`, which can break when the layout changes.
X11 is the officially supported session. Wayland support is experimental.

## Try and undo a change

1. Back up `~/.config/gtk-3.0/gtk.css` if it exists. Add one rule between
   distinctive opening and closing comments at the end of that file.
2. Restart the panel and reopen the menu. Check that GTK 3 loaded
   `gtk-3.0/gtk.css`. GTK 4 uses a separate file. Check for syntax errors,
   confirm the `meowmenu` name and inspect the active list or grid.
3. Check keyboard focus, selection and hover. To undo, remove only your marked
   block, restart the panel and confirm your previous styles still apply.
