BodyPhysics 0.1.1
===============

BodyPhysics shows a Skyrim character in a 3D preview, with the head, hair and outfits,
and lets you tune the body's physics while it moves: CBPC (bounce and collision shapes),
HDT-SMP with FSMP, and GT Softbody. It is built on BodySlide and Outfit Studio and reads
their bodies, presets and settings without changing them.


What you need
-------------
- Skyrim Special Edition / Anniversary Edition, modded with Mod Organizer 2.
- BodySlide and Outfit Studio, installed and working (BodyPhysics reads its folder,
  Data\CalienteTools\BodySlide).
- A body with its BodySlide project, for example CBBE 3BA.
- The physics mods you want to tune, any of: CBPC, HDT-SMP / FSMP, GT Softbody.

Nothing else: the C++ runtime is built into the exe.


Install with Mod Organizer 2
----------------------------
1. Mod Organizer: "Install a new mod from an archive", pick the zip, give it a name
   (BodyPhysics) and enable it in the left pane.
2. Add the program like BodySlide: the executables menu > + "Add from file...", and pick
       mods\BodyPhysics\CalienteTools\BodyPhysics\BodyPhysics.exe
3. Start BodyPhysics from Mod Organizer, so it sees the files of your whole load order.

Vortex and manual installs aren't tested: BodyPhysics looks for BodySlide next to it in
Data\CalienteTools, and asks for BodySlide's folder when it can't find it.


First start
-----------
- A few pages explain what the app does. Help > Introduction shows them again.
- Then it asks where the physics comes from: your load order, a preset, or nothing.
  File > Physics to Load asks again later.


Your files are safe
-------------------
- Nothing is written until you save. Every save asks where to: over the files the
  physics came from, or into Mod Organizer's overwrite folder.
- BodySlide's own files (its Config.xml, presets, projects) are never changed.
- BodyPhysics keeps its own settings in BodyPhysics.xml next to the exe, and its log
  in Log_BP.txt. Started as set up above, both are in the mod's own folder:
      mods\BodyPhysics\CalienteTools\BodyPhysics\
  Started from the game's Data folder instead, they end up in Mod Organizer's
  overwrite folder, in overwrite\CalienteTools\BodyPhysics\.
  Delete BodyPhysics.xml to start fresh (the introduction then shows again).


The preview
-----------
Right drag: turn around her. Left drag: move the view. Wheel: zoom.
With Mouse on Body instead of Camera, the drags move and turn her body.
T, W and L switch textures, wireframe and lighting.
Show picks what's drawn over her: the physics nodes, the collision shapes, the skeleton,
all of them, or the mesh only. Click a shape or a node to select it (Ctrl+click for
more); a right click adds, deletes and hides shapes.


Reporting a problem
-------------------
Say what you did and what happened, and attach Log_BP.txt (see above).


License
-------
BodyPhysics is free software under the GNU General Public License, version 3 or later
(LICENSE.txt), like BodySlide and Outfit Studio, which it is built on. Its SMP
simulation is a port of Faster HDT-SMP's core, also under the GPL 3.0. The source code
is on the project's GitHub page, linked from where you downloaded this.
