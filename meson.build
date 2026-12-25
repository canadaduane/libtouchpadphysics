project(
  'libtouchpadphysics',
  'c',
  version : '0.1.0',
  license : 'MIT',
  default_options : [
    'c_std=c11',
    'warning_level=3',
    'werror=true',
    'buildtype=release',
  ],
)

cc = meson.get_compiler('c')
m_dep = cc.find_library('m', required : false)

inc_dir = include_directories('include')
src_dir = include_directories('src')

warn_args = [
  '-Wall',
  '-Wextra',
  '-Werror',
]

lib_c_args = warn_args + [
  '-fvisibility=hidden',
  '-DTPP_BUILDING_SHARED',
]

lib_sources = files(
  'src/physics_model.c',
  'src/resampler.c',
  'src/tap_click.c',
  'src/engine.c',
  'src/evdev_decoder.c',
)

libtouchpadphysics = both_libraries(
  'touchpadphysics',
  lib_sources,
  include_directories : inc_dir,
  c_args : lib_c_args,
  dependencies : [m_dep],
  version : meson.project_version(),
  soversion : '0',
  install : true,
)

install_headers(
  'include/touchpadphysics.h',
  'include/touchpadphysics-tuning.h',
  'include/touchpadphysics-evdev.h',
  'include/touchpadphysics-evdev-linux.h',
)

pkg = import('pkgconfig')
pkg.generate(
  libtouchpadphysics,
  name : 'touchpadphysics',
  filebase : 'touchpadphysics',
  description : 'Zero-syscall C11 touchpad physics, VSync resampling, and evdev decoding library',
  url : 'https://linuxtouchpad.org',
)

libtouchpadphysics_dep = declare_dependency(
  include_directories : inc_dir,
  link_with : libtouchpadphysics.get_shared_lib(),
)

test_evdev_decoder = executable(
  'test_evdev_decoder',
  files('tests/test_evdev_decoder.c'),
  include_directories : inc_dir,
  c_args : warn_args,
  link_with : libtouchpadphysics.get_shared_lib(),
  dependencies : [m_dep],
)
test('evdev_decoder_and_abi', test_evdev_decoder)

test_physics_model = executable(
  'test_physics_model',
  files('tests/test_physics_model.c', 'src/physics_model.c'),
  include_directories : [inc_dir, src_dir],
  c_args : warn_args,
  dependencies : [m_dep],
)
test('physics_model_and_rates', test_physics_model)

test_resampler = executable(
  'test_resampler',
  files('tests/test_resampler.c', 'src/resampler.c'),
  include_directories : [inc_dir, src_dir],
  c_args : warn_args,
  dependencies : [m_dep],
)
test('resampler_vsync_contract', test_resampler)

test_tap_click = executable(
  'test_tap_click',
  files('tests/test_tap_click.c', 'src/tap_click.c'),
  include_directories : [inc_dir, src_dir],
  c_args : warn_args,
  dependencies : [m_dep],
)
test('tap_click_fsm_contract', test_tap_click)

test_engine = executable(
  'test_engine',
  files('tests/test_engine.c'),
  include_directories : inc_dir,
  c_args : warn_args,
  link_with : libtouchpadphysics.get_shared_lib(),
  dependencies : [m_dep],
)
test('engine_wayland_contract', test_engine)

if get_option('b_sanitize') == 'none'
  python3 = find_program('python3', required : true)
  test(
    'zero_syscalls',
    python3,
    args : [
      files('tests/check_zero_syscalls.py'),
      libtouchpadphysics.get_shared_lib().full_path(),
    ],
  )
endif

if get_option('trace_replay')
  shared_library(
    'tpp_model_test',
    files('src/physics_model.c'),
    include_directories : inc_dir,
    c_args : warn_args,
    dependencies : [m_dep],
    install : false,
  )
endif
