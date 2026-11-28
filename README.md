# Voidstep

A native desktop port of the endless first-person bunny-hop game in C++20 and raylib. Free roam generates an endless course with optional obstacles, bends, and gaps. Each combination has its own personal best.

World Tour runs through Acid, Panelka, Aztec, and Neon in that order. Each 1,500 m stage starts with bends, adds obstacles at 500 m, and adds gaps at 1,000 m. Launch pads carry your speed into the next stage. The tour ends at 6,000 m and has its own personal best.

## Build and run

Use CMake 3.25 or later and a C++20 compiler. On macOS, use the Xcode command-line tools. The first build downloads raylib 5.5 unless a compatible raylib installation is already available. On Linux, install your distribution's GLFW build dependencies and OpenGL development libraries if CMake builds raylib from source.

From this folder, run:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/voidstep
```

With a multi-configuration generator such as Visual Studio, build with `cmake --build build --config Release` and launch the executable from `build/Release`. Keep the generated `assets` folder beside the executable to use the bundled fonts.

## Controls

| Input | Action |
| --- | --- |
| W / A / S / D | Move and strafe |
| Mouse / arrow keys | Look |
| Hold Space | Bunny-hop |
| Esc | Pause or go back in the menu |
| R | Restart with a fresh course |
| F11 | Toggle fullscreen |
| Tab or Up / Down, then Enter | Navigate menus and activate a control |

Turn in the direction you strafe to build speed. Use Left and Right to adjust the FOV slider when it has keyboard focus. Settings and best distances are saved in the desktop user's configuration directory. The game uses desktop keyboard and mouse controls.
