BodyPhysics
===========

BodyPhysics shows a Skyrim character in a 3D preview, with the head, hair and outfits, and lets you tune the body's physics while it moves. It is built on [BodySlide and Outfit Studio](https://github.com/ousnius/BodySlide-and-Outfit-Studio): it reads BodySlide's bodies, presets and settings, and never changes them.

This repository is a fork of BodySlide and Outfit Studio. BodySlide and Outfit Studio still build from it; BodyPhysics is a third program next to them (`src/bodyphysics`).

## What it does
* **Preview**: a BodySlide body shaped by a preset, with a head RaceMenu saved, hair, outfits and genitals, at any weight, in a pose or playing an animation.
* **CBPC**: the bounce of each body part with the sliders of both weights, and the collision spheres and capsules, picked and moved in the view. Presets can be mixed part by part.
* **HDT-SMP / FSMP**: the physics XMLs of the body and the outfits, their bones and joints, simulated with a port of FSMP's own code, and FSMP's `configs.json` settings.
* **GT Softbody**: its bodies and XMLs.
* **Saving**: nothing is written until you save. Every save asks where to: over the files the physics came from, or into Mod Organizer's overwrite folder. Exports go into a folder you pick, laid out like a mod.
* **MCP server** (optional, File > MCP Server): lets an MCP client such as Claude read and change the physics while you watch. It listens on `127.0.0.1` only and never saves.

## Requirements
* Skyrim Special Edition or Anniversary Edition, modded with Mod Organizer 2.
* BodySlide and Outfit Studio, installed and working.
* A body with its BodySlide project, like CBBE 3BA.
* The physics mods you want to tune: CBPC, HDT-SMP / FSMP, GT Softbody.

## Install
1. Install the release archive with Mod Organizer 2 like any mod and enable it. It adds `CalienteTools\BodyPhysics`.
2. Add `BodyPhysics.exe` to Mod Organizer's executables, like BodySlide.
3. Start it from Mod Organizer, so it sees the files of the whole load order.

More in [docs/BodyPhysics/ReadMe.txt](docs/BodyPhysics/ReadMe.txt), which ships in the archive.

## Build
BodyPhysics builds with CMake only (the Visual Studio project files cover BodySlide and Outfit Studio). Follow upstream's [Building on Windows](https://github.com/ousnius/BodySlide-and-Outfit-Studio/wiki/Building-on-Windows-%28Visual-Studio-or-CMake%29) for the dependencies, with `BSOS_ENABLE_BULLET=ON` for the SMP simulation, then:

```
git submodule update --init
cmake -S . -B build/windows-x64-relwithdebinfo -A x64 ^
  -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake ^
  -DVCPKG_TARGET_TRIPLET=x64-windows-static-release -DVCPKG_OVERLAY_TRIPLETS=.github/vcpkg-triplets ^
  -DBSOS_ENABLE_BULLET=ON -DBSOS_BUILD_TESTS=ON
cmake --build build/windows-x64-relwithdebinfo --config RelWithDebInfo --target BodyPhysics BSOSTests
python tools/package-bodyphysics.py BodyPhysics-<version>.zip
```

The last line packs the archive Mod Organizer installs: the exe, `res`, the read-me and the license.

## License
GNU General Public License, version 3 or later, like BodySlide and Outfit Studio. See [LICENSE](LICENSE).

## Credits
* **BodySlide and Outfit Studio** by Caliente and ousnius, with jonwd7, degenerated1123 and the NifTools team: everything BodyPhysics is built on.
* **[Faster HDT-SMP (FSMP)](https://github.com/DaymareOn/hdtSMP64)**, maintained by DaydreamingDay / DaymareOn, forked from [Karonar1](https://github.com/Karonar1/hdtSMP64) and originally by hydrogensaysHDT: the SMP simulation is a port of its `hdtSkinnedMesh` core (GPL-3.0).
* **CBPC** by Shizof and its contributors: the bounce and collision preview follows its source.
* **GT Softbody** and **CBBE 3BA** by their authors, whose files BodyPhysics reads.

**Libraries used:**
* [wxWidgets](https://wxwidgets.org/)
* [nifly](https://github.com/ousnius/nifly)
* [OpenGL](https://www.opengl.org/)
* [OpenGL Image (GLI)](https://github.com/g-truc/gli)
* [Simple OpenGL Image Library 2 (SOIL2)](https://github.com/SpartanJ/SOIL2)
* [half - IEEE 754-based half-precision floating point library](https://half.sourceforge.net/)
* [Miniball](https://github.com/hbf/miniball)
* [LZ4(F)](https://github.com/lz4/lz4)
* [TinyXML-2](https://github.com/leethomason/tinyxml2)
* [nlohmann/json](https://github.com/nlohmann/json)
* [fkYAML](https://github.com/fktn-k/fkYAML)
* [cpp-httplib](https://github.com/yhirose/cpp-httplib) (MCP server)
* [Catch2 v3](https://github.com/catchorg/Catch2) (optional tests)
* FSEngine (BSA/BA2 library)
* [Autodesk FBX SDK](https://aps.autodesk.com/developer/overview/fbx-sdk) (optional FBX import/export)
* [Bullet](https://github.com/bulletphysics/bullet3) (physics preview)
