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

c_args = [
  '-Wall',
  '-Wextra',
  '-Werror',
  '-fvisibility=hidden',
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
  c_args : c_args + ['-DTPP_BUILDING_SHARED'],
  dependencies : [m_dep],
  version : meson.project_version(),
  soversion : '0',
  install : true,
)

install_headers(
  'include/touchpadphysics.h',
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

# Test-only shared module exposing internal physics_model entry points for FSM conformance tests.
tpp_model_test_lib = shared_library(
  'tpp_model_test',
  files('src/physics_model.c'),
  include_directories : inc_dir,
  c_args : c_args + ['-DTPP_TEST_API=__attribute__((visibility("default")))'],
  dependencies : [m_dep],
  install : false,
)

test_evdev_decoder = executable(
  'test_evdev_decoder',
  files('tests/test_evdev_decoder.c'),
  include_directories : inc_dir,
  c_args : ['-Wall', '-Wextra', '-Werror'],
  link_with : libtouchpadphysics.get_shared_lib(),
  dependencies : [m_dep],
)
test('evdev_decoder_and_abi', test_evdev_decoder)

python3 = find_program('python3', required : true)

test(
  'zero_syscalls',
  python3,
  args : [
    files('tests/check_zero_syscalls.py'),
    libtouchpadphysics.get_shared_lib().full_path(),
  ],
)

test(
  'fsm_and_rates',
  python3,
  args : [
    files('tests/test_fsm_and_rates.py'),
    '--lib', tpp_model_test_lib.full_path(),
  ],
)

test(
  'engine_wayland_contract',
  python3,
  args : [
    files('tests/test_engine.py'),
    '--lib', libtouchpadphysics.get_shared_lib().full_path(),
  ],
)
