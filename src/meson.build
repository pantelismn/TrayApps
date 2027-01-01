trayapps_sources = [
  'main.c',
  'trayapps-application.c',
  'trayapps-window.c',
  'trayapps-preferences-window.c',
  'trayapps-autostart.c',
  'status-notifier-watcher.c',
]

trayapps_deps = [
  dependency('gtk4'),
  dependency('libadwaita-1', version: '>= 1.4'),
]

trayapps_sources += gnome.compile_resources('trayapps-resources',
  'trayapps.gresource.xml',
  c_name: 'trayapps'
)

executable('trayapps', trayapps_sources,
  dependencies: trayapps_deps,
       install: true,
)
