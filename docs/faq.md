---
title: FAQ
nav_order: 10
has_children: false
---

# FAQ

### What is MeowMenu?

MeowMenu is a standalone Xfce panel launcher with presets, Places, flexible
layouts, keyboard navigation, and an optional Calculator. It originated as a
fork of Whisker Menu, but it has its own settings and release cycle.

### Which release should I test?

Choose a release candidate for a more stable experience. Choose a regular
0.x.x release for the latest features and improvements. See
[Support and compatibility](support) for current details.

### The plugin doesn't appear in 'Add New Items' after install.

Restart the panel with `xfce4-panel -r` and look for **Meow Menu**.
For a source install, check both installed paths from the source directory.

```bash
grep -E '/(meowmenu\.desktop|libmeowmenu\.so)$' build/meson-logs/install-log.txt
```

Compare them with the panel module and descriptor directories shown during
setup. If an older build used a different prefix or library directory,
follow [Upgrading a source install](installation#upgrading-a-source-install).

### My custom preset isn't loading.

Check three things: (1) the file is in `~/.local/share/meowmenu/presets/`;
(2) the filename stem matches the `Id` field inside the file (e.g.,
`my-preset.meowpreset` must contain `Id=my-preset`); (3) you restarted the
panel with `xfce4-panel -r` after placing the file.

### My favourites disappeared after testing a development build. Can they be recovered?

MeowMenu preserves the favourite identifiers that are still stored, including
applications that are temporarily unavailable. It cannot reconstruct choices
that an earlier development build already erased. Restore a saved preset that
contains the missing favourites, or add the applications again manually.

### Can I contribute a translation?

Yes — edit the relevant `po/<lang>.po` file, run
`msgfmt --check --check-format -o /dev/null po/<lang>.po`, and open a pull request.
The status page separates technical validity, accepted coverage, the English
fallback, and fluent review. No language is marked fluent-reviewed until a
maintainer records that review. See [translation status](translations).
