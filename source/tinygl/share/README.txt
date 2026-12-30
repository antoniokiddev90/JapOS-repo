TinyGL 0.4.1 for JapOS

TinyGL by Fabrice Bellard is a small software implementation of a
subset of OpenGL, licensed under the MIT License. The complete
license text is installed in /usr/share/licenses/tinygl/TinyGL.txt
and the complete upstream source is in the package source tree.

Installed files:
  /usr/bin/gldemo                 rotating textured, lit cube demo
  /usr/lib/libTinyGL.a            TinyGL plus the JapOS backend
  /usr/share/tinygl/include/GL/   gl.h and oscontext.h

Compile a program inside JapOS with:

  cc -I/usr/share/tinygl/include app.c -lgui -lTinyGL -o app

Rendering is software on the CPU. The JapOS backend accelerates the
2D path: damage-tracked conversion, VirtioGPU page-flip presentation
of the damaged rectangle for fullscreen surfaces, damage-only updates
inside libgui windows, and an identical framebuffer/CPU fallback when
there is no VirtioGPU. See gui_gl_create in <gui.h> for window
contexts and <tgl_japos.h> for fullscreen and offscreen surfaces.

Try:
  ui
  gldemo
  gldemo --fullscreen --frames 120
  gldemo --offscreen --frames 120
