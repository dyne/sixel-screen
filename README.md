# sixel-screen

Present an existing CPU framebuffer on a SIXEL or SIXEL+ terminal through a
small C API. The application chooses its output; opening a session negotiates
the available protocol features.

Start with the [developer adoption guide](docs/adopting.md) for requirements,
tested installation and link commands, first pixels, events and the API index.
The [framebuffer example](examples/framebuffer.c) is the complete runnable
integration. [Receiver interoperability](tests/INTEROPERABILITY.md) records
independent replay and live receiver observations.
