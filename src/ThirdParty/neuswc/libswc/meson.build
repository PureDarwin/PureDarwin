install_headers('swc.h')

libswc_src = files(
  'accessibility.c',
  'bindings.c',
  'compositor.c',
  'data.c',
  'data_device.c',
  'data_device_manager.c',
  'decor.c',
  'input.c',
  'kde_decoration.c',
  'keyboard.c',
  'layer_shell.c',
  'output_management.c',
  'background_effect.c',
  'viewporter.c',
  'window_position.c',
  'surface_host.c',
  'launch.c',
  'mode.c',
  'output.c',
  'panel.c',
  'panel_manager.c',
  'pd_decoration.c',
  'pointer.c',
  'pointer_constraints.c',
  'primary_plane.c',
  'region.c',
  'screen.c',
  'select.c',
  'snap.c',
  'shell.c',
  'shell_surface.c',
  'shm.c',
  'subcompositor.c',
  'subsurface.c',
  'surface.c',
  'swc.c',
  'util.c',
  'view.c',
  'wayland_buffer.c',
  'window.c',
  'xdg_decoration.c',
  'xdg_output.c',
  'xdg_shell.c',

  input_backend == 'libinput' ? 'seat.c' : [],
  input_backend == 'darwin' ? 'seat-darwin.c' : [],
  input_backend == 'wscons' ? 'seat-ws.c' : [],

  xwayland.found() ? ['xserver.c', 'xwayland_shell.c', 'xwm.c', 'xwm_selection.c'] : [],

  video_backend == 'drm' ? ['dmabuf.c', 'drm.c', 'plane.c'] : [],
  framebuffer_backend == 'darwin' ? ['fb.c', 'fb_darwin.c', 'dmabuf_gl.c'] : [],
  framebuffer_backend == 'fbdev' ? ['fb.c', 'fb_fbdev.c'] : [],
  framebuffer_backend == 'wsdisplay' ? ['fb.c', 'fb_wsdisplay.c'] : [],
)
libswc_src += cursor
if os != 'darwin'
	libswc_src += launch_protocol
endif

foreach proto, proto_src : protos
	libswc_src += proto_src
endforeach

libswc_lib = library(
	'swc',
	libswc_src,
	dependencies: requires + requires_private + platform_deps,
	install: true,
	include_directories: include_directories('..'),
)

# Allows other meson projects to use libswc
libswc = declare_dependency(
	link_with: libswc_lib,
	dependencies: requires + requires_private + platform_deps,
	include_directories: include_directories('.'),
)

pkg.generate(
  libswc_lib,
  name: 'swc',
  description: 'A library for making a simple Wayland compositor',
  requires: requires,
  requires_private: requires_private,
)
