---
layout: default
title: Known limitations
nav_order: 6
---

# Known limitations

Check [support](support#supported-systems) before reporting a problem.

- **Wayland** is experimental. X11 resizes live, while Wayland applies the constrained size on release and restores the original size on cancellation.
- **Architecture** checks cover x86_64 (amd64). Other architectures require an unverified source build.
- **Xfce** desktop checks cover 4.20. On 4.16, copied launchers may prompt for trust on first use.
- **Wayland positioning** falls back to GTK if gtk-layer-shell is missing or outdated.
- **AccountsService** is disabled in packages and optional in [source builds](installation#build-from-source).
- **Automated tests** cannot confirm panel placement or compositor behavior.
- **Translations** fall back to English for missing text. Check [wording reviews](translations) separately from coverage.
- **Calculator** needs bc, qalc or gcalccmd. Without an engine, ordinary search still works.
- **Visual checks** are incomplete for dark themes, scaled displays, vertical panels and multiple monitors.

[Report a reproducible defect](https://github.com/matteobonanomi/xfce4-meowmenu-plugin/issues/new?template=bug-report.yml) with your environment and steps.
