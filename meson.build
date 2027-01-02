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

lib_c_args = [
  '-fvisibility=hidden',
  '-DTPP_BUILDING_SHARED',
]

lib_sources = files(
  'src/physics_model.c',
  'src/resampler.c',
  'src/tap_click.c',
  'src/engine.c',
  'src/evdev_decoder.c',
  'src/log.c',
  'src/config_overrides.c',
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
  'include/touchpadphysics-log.h',
  'include/touchpadphysics-log-fmt.h',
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
  link_with : libtouchpadphysics.get_shared_lib(),
  dependencies : [m_dep],
)
test('evdev_decoder_and_abi', test_evdev_decoder)

test_physics_model = executable(
  'test_physics_model',
  files('tests/test_physics_model.c', 'src/physics_model.c'),
  include_directories : [inc_dir, src_dir],
  dependencies : [m_dep],
)
test('physics_model_and_rates', test_physics_model)

test_resampler = executable(
  'test_resampler',
  files('tests/test_resampler.c', 'src/resampler.c'),
  include_directories : [inc_dir, src_dir],
  dependencies : [m_dep],
)
test('resampler_vsync_contract', test_resampler)

test_tap_click = executable(
  'test_tap_click',
  files('tests/test_tap_click.c', 'src/tap_click.c'),
  include_directories : [inc_dir, src_dir],
  dependencies : [m_dep],
)
test('tap_click_fsm_contract', test_tap_click)

test_engine = executable(
  'test_engine',
  files('tests/test_engine.c'),
  include_directories : inc_dir,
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
    depends : [libtouchpadphysics.get_shared_lib()],
  )
endif

if get_option('hardware_assist')
  hw_inc_dir = include_directories('hardware/include')
  hw_src_dir = include_directories('hardware/src')
  pixart_inc_dir = include_directories('hardware/drivers/pixart')
  hw_sources = files(
    'hardware/src/heatmap.c',
    'hardware/src/assist_timing.c',
    'hardware/src/assist_registry.c',
    'hardware/drivers/pixart/pixart_protocol.c',
  )
  if host_machine.system() == 'linux'
    hw_sources += files('hardware/drivers/pixart/pixart_hidraw_linux.c')
  endif
  threads_dep = dependency('threads')

  libtouchpadphysics_hardware = both_libraries(
    'touchpadphysics-hardware',
    hw_sources,
    include_directories : [inc_dir, src_dir, hw_inc_dir],
    c_args : lib_c_args,
    dependencies : [libtouchpadphysics_dep, m_dep, threads_dep],
    version : meson.project_version(),
    soversion : '0',
    install : true,
  )

  install_headers(
    'hardware/include/touchpadphysics-heatmap.h',
    'hardware/include/touchpadphysics-assist.h',
  )

  pkg.generate(
    libtouchpadphysics_hardware,
    name : 'touchpadphysics-hardware',
    filebase : 'touchpadphysics-hardware',
    requires : [libtouchpadphysics],
    description : 'Optional hardware sensor assist and 2D heatmap segmentation for libtouchpadphysics',
    url : 'https://linuxtouchpad.org',
  )

  test_heatmap = executable(
    'test_heatmap',
    files('tests/test_heatmap.c', 'hardware/src/heatmap.c'),
    include_directories : [inc_dir, hw_inc_dir],
    dependencies : [m_dep],
  )
  test('hardware_heatmap_segmentation', test_heatmap)

  test_assist_timing = executable(
    'test_assist_timing',
    files('tests/test_assist_timing.c'),
    include_directories : [inc_dir, src_dir, hw_inc_dir, hw_src_dir],
    link_with : libtouchpadphysics_hardware.get_shared_lib(),
    dependencies : [m_dep],
  )
  test('hardware_assist_timing_and_registry', test_assist_timing)

  test_assist_internals = executable(
    'test_assist_internals',
    files('tests/test_assist_internals.c'),
    include_directories : [inc_dir, src_dir, hw_inc_dir, hw_src_dir],
    link_with : [libtouchpadphysics_hardware.get_static_lib(), libtouchpadphysics.get_static_lib()],
    dependencies : [m_dep, threads_dep],
  )
  test('hardware_assist_internals', test_assist_internals)

  test_pixart_protocol = executable(
    'test_pixart_protocol',
    files('tests/test_pixart_protocol.c'),
    include_directories : [inc_dir, hw_inc_dir, pixart_inc_dir],
    link_with : [libtouchpadphysics_hardware.get_static_lib(), libtouchpadphysics.get_static_lib()],
    dependencies : [m_dep, threads_dep],
  )
  test('hardware_pixart_protocol', test_pixart_protocol)
endif

if get_option('client_compat')
  compat_inc_dir = include_directories('compat/include')
  compat_sources = files(
    'compat/src/compat_builtin.c',
    'compat/src/compat_table.c',
    'compat/src/compat_parser.c',
    'compat/src/compat_adapter.c',
  )

  libtouchpadphysics_compat = both_libraries(
    'touchpadphysics-compat',
    compat_sources,
    include_directories : [inc_dir, src_dir, compat_inc_dir],
    c_args : lib_c_args,
    dependencies : [m_dep],
    version : meson.project_version(),
    soversion : '0',
    install : true,
  )

  install_headers(
    'compat/include/touchpadphysics-compat.h',
  )

  pkg.generate(
    libtouchpadphysics_compat,
    name : 'touchpadphysics-compat',
    filebase : 'touchpadphysics-compat',
    requires : [libtouchpadphysics],
    description : 'Optional zero-syscall client scroll compatibility library for libtouchpadphysics',
    url : 'https://linuxtouchpad.org',
  )

  test_compat = executable(
    'test_compat',
    files('tests/test_compat.c'),
    include_directories : [inc_dir, compat_inc_dir],
    link_with : libtouchpadphysics_compat.get_shared_lib(),
    dependencies : [m_dep],
  )
  test('client_compat_rules_and_quantization', test_compat)

  if get_option('b_sanitize') == 'none'
    test(
      'compat_zero_syscalls',
      python3,
      args : [
        files('tests/check_zero_syscalls.py'),
        libtouchpadphysics_compat.get_shared_lib().full_path(),
      ],
      depends : [libtouchpadphysics_compat.get_shared_lib()],
    )
    test(
      'compat_symbol_prefix',
      python3,
      args : [
        files('tests/check_symbol_prefix.py'),
        libtouchpadphysics_compat.get_shared_lib().full_path(),
        'tpp_compat_',
      ],
      depends : [libtouchpadphysics_compat.get_shared_lib()],
    )
  endif
endif

if get_option('linux_runtime') and host_machine.system() == 'linux'
  linux_inc_dir = include_directories('linux/include')
  linux_src_dir = include_directories('linux/src')
  linux_sources = files(
    'linux/src/linux_logic.c',
    'linux/src/linux_device.c',
  )
  linux_c_args = lib_c_args
  linux_inc_dirs = [inc_dir, src_dir, linux_inc_dir]
  linux_deps = [libtouchpadphysics_dep, m_dep]
  linux_pkg_requires = [libtouchpadphysics]
  linux_test_static_libs = [libtouchpadphysics.get_static_lib()]
  linux_test_deps = [m_dep]

  if get_option('hardware_assist')
    linux_c_args += ['-DTPP_LINUX_HAS_HARDWARE_ASSIST=1']
    linux_inc_dirs += [hw_inc_dir]
    linux_deps += [declare_dependency(link_with : libtouchpadphysics_hardware.get_shared_lib())]
    linux_pkg_requires += [libtouchpadphysics_hardware]
    linux_test_static_libs += [libtouchpadphysics_hardware.get_static_lib()]
    linux_test_deps += [threads_dep]
  else
    linux_c_args += ['-DTPP_LINUX_HAS_HARDWARE_ASSIST=0']
  endif

  if get_option('client_compat')
    linux_c_args += ['-DTPP_LINUX_HAS_COMPAT=1']
    linux_sources += files(
      'linux/src/linux_compat_logic.c',
      'linux/src/linux_compat_probe.c',
    )
    linux_inc_dirs += [compat_inc_dir]
    linux_deps += [declare_dependency(link_with : libtouchpadphysics_compat.get_shared_lib())]
    linux_pkg_requires += [libtouchpadphysics_compat]
    linux_test_static_libs += [libtouchpadphysics_compat.get_static_lib()]
  else
    linux_c_args += ['-DTPP_LINUX_HAS_COMPAT=0']
  endif

  libtouchpadphysics_linux = both_libraries(
    'touchpadphysics-linux',
    linux_sources,
    include_directories : linux_inc_dirs,
    c_args : linux_c_args,
    dependencies : linux_deps,
    version : meson.project_version(),
    soversion : '0',
    install : true,
  )

  install_headers(
    'linux/include/touchpadphysics-linux.h',
  )

  pkg.generate(
    libtouchpadphysics_linux,
    name : 'touchpadphysics-linux',
    filebase : 'touchpadphysics-linux',
    requires : linux_pkg_requires,
    description : 'Optional Linux single-fd epoll runtime for libtouchpadphysics',
    url : 'https://linuxtouchpad.org',
  )

  test_linux_device = executable(
    'test_linux_device',
    files('tests/test_linux_device.c'),
    include_directories : linux_inc_dirs + [linux_src_dir],
    c_args : linux_c_args,
    link_with : [libtouchpadphysics_linux.get_static_lib()] + linux_test_static_libs,
    dependencies : linux_test_deps,
  )
  test('linux_device_reactor', test_linux_device)

  if get_option('b_sanitize') == 'none'
    test(
      'linux_symbol_prefix',
      python3,
      args : [
        files('tests/check_symbol_prefix.py'),
        libtouchpadphysics_linux.get_shared_lib().full_path(),
        'tpp_linux_',
      ],
      depends : [libtouchpadphysics_linux.get_shared_lib()],
    )
  endif
endif

if get_option('trace_recorder')
  trace_inc_dir = include_directories('trace/include')
  libtouchpadphysics_trace = both_libraries(
    'touchpadphysics-trace',
    files('trace/src/trace_recorder.c'),
    include_directories : [inc_dir, trace_inc_dir],
    c_args : lib_c_args,
    dependencies : [libtouchpadphysics_dep, m_dep],
    version : meson.project_version(),
    soversion : '0',
    install : true,
  )

  install_headers(
    'trace/include/touchpadphysics-trace.h',
  )

  pkg.generate(
    libtouchpadphysics_trace,
    name : 'touchpadphysics-trace',
    filebase : 'touchpadphysics-trace',
    requires : [libtouchpadphysics],
    description : 'Optional OS-independent rolling JSONL trace recorder for libtouchpadphysics',
    url : 'https://linuxtouchpad.org',
  )

  test_trace_recorder = executable(
    'test_trace_recorder',
    files('tests/test_trace_recorder.c'),
    include_directories : [inc_dir, trace_inc_dir],
    link_with : [libtouchpadphysics_trace.get_shared_lib(), libtouchpadphysics.get_shared_lib()],
    dependencies : [m_dep],
  )
  test('trace_recorder_jsonl', test_trace_recorder)

  if get_option('b_sanitize') == 'none'
    test(
      'trace_symbol_prefix',
      python3,
      args : [
        files('tests/check_symbol_prefix.py'),
        libtouchpadphysics_trace.get_shared_lib().full_path(),
        'tpp_trace_',
      ],
      depends : [libtouchpadphysics_trace.get_shared_lib()],
    )
  endif

  if get_option('linux_runtime') and host_machine.system() == 'linux'
    install_headers(
      'trace/include/touchpadphysics-linux-trace.h',
    )

    test_linux_trace_bridge = executable(
      'test_linux_trace_bridge',
      files('tests/test_linux_trace_bridge.c'),
      include_directories : linux_inc_dirs + [linux_src_dir, trace_inc_dir],
      c_args : linux_c_args,
      link_with : [
        libtouchpadphysics_linux.get_static_lib(),
        libtouchpadphysics_trace.get_shared_lib(),
      ] + linux_test_static_libs,
      dependencies : linux_test_deps,
    )
    test('linux_trace_bridge', test_linux_trace_bridge)
  endif
endif

if get_option('trace_replay')
  shared_library(
    'tpp_model_test',
    files('src/physics_model.c'),
    include_directories : inc_dir,
    dependencies : [m_dep],
    install : false,
  )
endif
