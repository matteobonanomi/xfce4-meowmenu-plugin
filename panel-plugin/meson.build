plugin_sources = [
  'config/xfce-helpers.cpp',
  'launcher/applications-page.cpp',
  'launcher/application-load-generation.cpp',
  'launcher/favorite-projection.cpp',
  'presets/preset.cpp',
  'presets/preset-builtins.cpp',
  'presets/preset-io.cpp',
  'launcher/category.cpp',
  'launcher/category-activation.cpp',
  'launcher/category-button.cpp',
  'launcher/command-interpreter.cpp',
  'launcher/command.cpp',
  'ui/command-edit.cpp',
  'launcher/element.cpp',
  'launcher/favorites-page.cpp',
  'places/favourites-section.cpp',
  'places/history-section.cpp',
  'places/home-search-worker.cpp',
  'places/home-section.cpp',
  'places/home-shortcuts.cpp',
  'ui/grid-cell-metrics.cpp',
  'ui/grid-presentation.cpp',
  'ui/icon-renderer.cpp',
  'ui/icon-size.cpp',
  'ui/image-menu-item.h',
  'launcher/launcher.cpp',
  'launcher/launcher-safety.cpp',
  'ui/launcher-icon-view.cpp',
  'ui/launcher-tree-view.cpp',
  'launcher/page.cpp',
  'places/places-item.cpp',
  'places/places-page.cpp',
  'core/category-lifetime.cpp',
  'core/desktop-drag.cpp',
  'core/drag-to-favourites.cpp',
  'core/interactive-resize.cpp',
  'core/menu-mode-state.cpp',
  'core/menu-composition.cpp',
  'core/opacity-model.cpp',
  'core/plugin.cpp',
  'core/sidebar-layout.cpp',
  'core/theme-fallback.cpp',
  'core/layout-mode.cpp',
  'core/user-session-relayout.cpp',
  'core/window-size-clamp.cpp',
  'core/window-frame.cpp',
  'profile.cpp',
  'search/query.cpp',
  'launcher/recent-page.cpp',
  'core/register-plugin.c',
  'core/resizer.cpp',
  'search/run-action.cpp',
	'calculator/calculator-engine.cpp',
	'calculator/calculator-evaluator.cpp',
	'calculator/calculator-output.cpp',
	'search/calculator-result.cpp',
  'search/search-action.cpp',
  'config/usage-stats.cpp',
  'search/search-page.cpp',
  'settings-reload-intent.cpp',
  'settings.cpp',
  'settings-bindings.cpp',
  'settings-defaults.cpp',
  'settings-dialog.cpp',
  'ui/properties/common.cpp',
  'ui/properties/preset-sync.cpp',
  'ui/properties/general.cpp',
  'ui/properties/user-session.cpp',
  'ui/properties/search-bar.cpp',
  'ui/properties/search-bar-aliases.cpp',
  'ui/properties/search-bar-actions.cpp',
  'ui/properties/results-view.cpp',
  'ui/properties/sidebar.cpp',
  'ui/properties/places.cpp',
	'ui/properties/extras.cpp',
  'ui/slot.h',
  'ui/switch-icons.cpp',
  'core/window.cpp',
  'core/window-geometry.cpp',
  'core/window-keyboard.cpp',
  'core/window-pages.cpp',
  xfce_revision_h,
  meowmenu_version_h,
]

if exo.found()
  xfce_helper_cpp_args = ['-DMEOWMENU_XFCE_SUCCESSOR=0']
else
  xfce_helper_cpp_args = ['-DMEOWMENU_XFCE_SUCCESSOR=1']
endif

plugin_install_subdir = 'xfce4' / 'panel' / 'plugins'
plugin_module_dir = get_option('prefix') / get_option('libdir') / plugin_install_subdir
plugin_desktop_dir = get_option('prefix') / get_option('datadir') / plugin_install_subdir
message('Panel module directory: ' + plugin_module_dir)
message('Panel descriptor directory: ' + plugin_desktop_dir)

# Existing builds retain their original options. Check the actual dependency
# and session, leaving custom packaging and staging paths under user control.
if not meson.is_cross_build()
  panel_prefix = libxfce4panel.get_variable(pkgconfig: 'prefix', default_value: '')
  panel_libdir = libxfce4panel.get_variable(pkgconfig: 'libdir', default_value: '')
  panel_dataroot = libxfce4panel.get_variable(pkgconfig: 'datarootdir', default_value: panel_prefix / 'share')
  panel_datadir = libxfce4panel.get_variable(pkgconfig: 'datadir', default_value: panel_dataroot)
  discovery = run_command(
    python3, panel_paths_py,
    '--check', plugin_module_dir, plugin_desktop_dir,
    '--panel', panel_prefix, panel_libdir, panel_datadir, libxfce4panel.version(),
    check: false,
  )
  if discovery.returncode() != 0 and discovery.stderr() != ''
    error(discovery.stderr().strip())
  elif discovery.returncode() != 0
    warning(discovery.stdout().strip())
  endif
endif

plugin_lib = shared_module(
  'meowmenu',
  plugin_sources,
  gnu_symbol_visibility: 'hidden',
  cpp_args: xfce_helper_cpp_args + [
    '-DG_LOG_DOMAIN="@0@"'.format('xfce4-meowmenu-plugin'),
    '-DSETTINGS_MENUFILE="@0@"'.format(get_option('sysconfdir') / 'xdg' / 'menus' / 'xfce-settings-manager.menu'),
  ],
  include_directories: [
    include_directories('..'),
    include_directories('.'),
  ],
  dependencies: [
    accountsservice,
    exo,
    garcon,
    gio,
    glib,
    gtk,
    gtk_layer_shell,
    libxfce4panel,
    libxfce4ui,
    libxfce4util,
    xfconf,
  ],
  install: true,
  install_dir: plugin_module_dir,
)

if get_option('enable_tests')
  # Direct-construction tests reuse the real runtime sources through one static
  # archive. Normal static extraction keeps each executable limited to the
  # production objects reached by its public entry points.
  meowmenu_test_runtime = static_library(
    'meowmenu-test-runtime',
    plugin_sources,
    cpp_args: xfce_helper_cpp_args + [
      '-DSETTINGS_MENUFILE="' + get_option('sysconfdir') / 'xdg' / 'menus' / 'xfce-settings-manager.menu' + '"',
    ],
    include_directories: [
      include_directories('..'),
      include_directories('.'),
    ],
    dependencies: [
      accountsservice,
      exo,
      garcon,
      gio,
      glib,
      gtk,
      gtk_layer_shell,
      libxfce4panel,
      libxfce4ui,
      libxfce4util,
      xfconf,
    ],
  )
endif

popup_meowmenu_sources = [
  'core/xfce4-popup-meowmenu.cpp',
  xfce_revision_h,
]

popup_meowmenu = executable(
  'xfce4-popup-meowmenu',
  popup_meowmenu_sources,
  dependencies: [
    gio,
    glib,
    xfconf,
  ],
  install: true,
  install_dir: get_option('prefix') / get_option('bindir'),
)

i18n.merge_file(
  input: 'meowmenu.desktop.in',
  output: 'meowmenu.desktop',
  po_dir: '..' / 'po',
  type: 'desktop',
  install: true,
  install_dir: plugin_desktop_dir,
)

install_man('core/xfce4-popup-meowmenu.1')
