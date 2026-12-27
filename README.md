# MeowMenu: a modern and configurable XFCE application launcher

<p align="center">
  <a href="https://github.com/matteobonanomi/xfce4-meowmenu-plugin/actions/workflows/ci.yml"><img src="https://github.com/matteobonanomi/xfce4-meowmenu-plugin/actions/workflows/ci.yml/badge.svg?branch=main" alt="CI"></a>
</p>

![MeowMenu demo](docs/assets/images/demo.gif)

<p align="center"><strong><a href="https://github.com/matteobonanomi/xfce4-meowmenu-plugin/releases">Releases</a></strong> | <strong><a href="https://matteobonanomi.github.io/xfce4-meowmenu-plugin/">Documentation</a></strong> | <strong><a href="https://aur.archlinux.org/packages/xfce4-meowmenu-plugin">AUR</a></strong></p>

MeowMenu is a native Xfce panel launcher and a standalone fork of
[Whisker Menu](https://gitlab.xfce.org/panel-plugins/xfce4-whiskermenu-plugin).
It adds saved presets, Places integration, flexible docked, centered, and
full-screen layouts, drag-and-drop actions, and an optional inline Calculator
while keeping a familiar launcher workflow.

It is fully keyboard-driven: Tab switches Applications and Places, ordinary
arrows follow the visible arrangement without wrapping. See
[keyboard navigation](https://matteobonanomi.github.io/xfce4-meowmenu-plugin/keyboard-navigation).

## Install

Check [GitHub Releases](https://github.com/matteobonanomi/xfce4-meowmenu-plugin/releases)
for native packages for Ubuntu 26.04, Debian 13, and Fedora, the matching
source archive and `SHA256SUMS` manifest. The Fedora 45 filename
`xfce4-meowmenu-plugin-VERSION-1.fc45.x86_64.rpm` is an example.
Verify the download using the installation guide before installing. Arch
packaging is validated separately and is not attached as a binary; Arch users
can use the maintainer-published
[AUR package](https://aur.archlinux.org/packages/xfce4-meowmenu-plugin).
Follow the [installation guide](https://matteobonanomi.github.io/xfce4-meowmenu-plugin/installation) for package commands,
checksum verification, dependencies, source builds, removal, and full cleanup.

After installation, restart the panel with `xfce4-panel -r`, then add
**MeowMenu** through **Add New Items**.

## Release channels

See [Support and compatibility](https://matteobonanomi.github.io/xfce4-meowmenu-plugin/support) to choose between the latest
release and a release candidate.

## Support and compatibility

MeowMenu supports Xfce 4.16 through 4.21. Xfce 4.20 on X11 is the primary
supported setup. Wayland support is experimental.

- [Support and compatibility](https://matteobonanomi.github.io/xfce4-meowmenu-plugin/support)
- [Known limitations](https://matteobonanomi.github.io/xfce4-meowmenu-plugin/known-limitations)
- [Testing](https://matteobonanomi.github.io/xfce4-meowmenu-plugin/testing)
- [Translation status](https://matteobonanomi.github.io/xfce4-meowmenu-plugin/translations)

## Build from source

Install the dependencies in the
[source-build guide](https://matteobonanomi.github.io/xfce4-meowmenu-plugin/installation#build-from-source).
Fresh native builds use the panel's installation directories, usually under
`/usr`. Remove any packaged copy of MeowMenu first. For an existing source
build, follow the
[upgrade instructions](https://matteobonanomi.github.io/xfce4-meowmenu-plugin/installation#upgrading-a-source-install).

```bash
git clone https://github.com/matteobonanomi/xfce4-meowmenu-plugin.git
cd xfce4-meowmenu-plugin
meson setup build
meson compile -C build
meson test -C build --print-errorlogs
sudo meson install -C build
```

## Configure

Right-click the panel button and choose **Properties**. Four built-in presets
ship with MeowMenu: Classic, Modern, Full Screen, and Minimal. Settings live in
Xfconf and can be changed through the graphical preferences. See the
[preset guide](https://matteobonanomi.github.io/xfce4-meowmenu-plugin/presets) and
[configuration reference](https://matteobonanomi.github.io/xfce4-meowmenu-plugin/configuration).

## Contribute and report

- [Contributing guide](CONTRIBUTING.md)
- [Ordinary bug reports](https://github.com/matteobonanomi/xfce4-meowmenu-plugin/issues/new?template=bug-report.yml)
- [Compatibility reports](https://github.com/matteobonanomi/xfce4-meowmenu-plugin/issues/new?template=compatibility-report.yml)
- [Security policy](.github/SECURITY.md)
- [Translation review](https://matteobonanomi.github.io/xfce4-meowmenu-plugin/translations)

MeowMenu includes 56 gettext catalogs. Technical validity, accepted translation
coverage, the English fallback, and fluent review are reported separately.
Italian and British English are pending maintainer fluent review; review by
fluent speakers is welcome for every language.

## License and credits

MeowMenu is distributed under the [GNU General Public License v2](COPYING), or
any later version. Original Whisker Menu was created by Graeme Gott; its
[source remains available from Xfce](https://gitlab.xfce.org/panel-plugins/xfce4-whiskermenu-plugin).

MeowMenu was developed with AI assistance; every change is maintainer-reviewed.
[AI Policy](https://matteobonanomi.github.io/xfce4-meowmenu-plugin/ai-policy).
