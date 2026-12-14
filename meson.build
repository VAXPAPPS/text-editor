project('text-editor', ['cpp'],
  version: '0.1.0',
  meson_version: '>= 0.62.0',
  default_options: [
    'warning_level=2',
    'werror=false',
    'cpp_std=c++20',
  ],
)

cpp = meson.get_compiler('cpp')

enki_dep    = dependency('enki', required: true)
threads_dep = dependency('threads', required: true)
dbus_dep    = dependency('dbus-1', required: false)
m_dep       = cpp.find_library('m', required: false)

vtext_deps = [
  enki_dep,
  threads_dep,
]
vtext_args = ['-Wno-missing-field-initializers']

if dbus_dep.found()
  vtext_deps += dbus_dep
  vtext_args += ['-DVTEXT_HAS_DBUS=1']
endif

if m_dep.found()
  vtext_deps += m_dep
endif

vtext_src = files(
  'src/main.cpp',
  'src/core/syntax_highlighter.cpp',
  'src/core/document.cpp',
  'src/core/global_menu_exporter.cpp',
  'src/core/native_file_dialog.cpp',
  'src/ui/code_canvas.cpp',
  'src/ui/editor_app.cpp',
)

vtext_inc = [
  include_directories('src', 'src/core', 'src/ui'),
]

executable('text-editor',
  vtext_src,
  include_directories: vtext_inc,
  dependencies: vtext_deps,
  cpp_args: vtext_args,
  install: true,
)

install_data('text-editor.desktop',
  install_dir: get_option('datadir') / 'applications'
)

install_subdir('locales',
  install_dir: get_option('datadir') / 'text-editor',
)

