# Use C++ and Qt Quick for the plugin shell

The plugin should be written in C++ with Qt Quick. The KDE wallpaper API and Qt Quick are C++-first, and a Rust core would need a bridging layer to reach the screen. Rust remains an option for the simulation later if its memory safety proves necessary.

Status: accepted