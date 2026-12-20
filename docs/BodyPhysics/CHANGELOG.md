# BodyPhysics changelog

## 0.1.1

New:
- The Physics tab's pages are modes: the CBPC, SMP and Softbody pages switch the body's physics, and the view shows only that page's bones and collisions.
- The SMP and Softbody tabs appear only when their physics is installed.
- The Softbody page edits the bones and joints of GT Softbody's XMLs itself, wears a Softbody body and its collision object, and the other pages put back the body worn before.
- The Collisions overlay shows the meshes SMP collides with on the SMP and Softbody pages.
- Lock View keeps the camera on an area of the body while the body is moved, turned or animated. "Turn with it" also keeps the same side in view, with the horizon level.
- SMP's wind is set on the Simulate row above the view.

Fixed:
- Saving while a preset or a mix of presets is in use: the preset's own files are saved where they are, and a mix is folded into the saved file.
- Undo after a save no longer brings back stale values; Revert Shape no longer leaves an unchanged file marked as changed.
- Start-up: a missing game Data folder is asked for, Mod Organizer instances in the global location are found, and a window saved on a display that is gone opens on screen.
- Number boxes no longer round or rewrite a value that was only clicked into.
- Switching sex with unsaved CBPC changes asks first.
- Damaged animation files and pose files no longer crash the app.
- Reset Physics with SMP running keeps the bones on the pose.
- An FSMP configs.json that couldn't be read is no longer overwritten by a save.
- The MCP server refuses numbers that aren't finite and checks all arguments before it changes anything.
- Several smaller fixes in the library scan, the CBPC region mix and the collision shapes.

## 0.1 (first public release)

- 3D preview of a BodySlide body with head, hair, outfits and genitals, at any weight, in a pose or an animation.
- CBPC: bounce physics of both weights, collision spheres and capsules edited in the view, presets mixed part by part.
- HDT-SMP / FSMP: physics XMLs with their bones and joints, simulated with a port of FSMP's core; FSMP's configs.json.
- GT Softbody: its bodies and XMLs.
- Saves ask where to write: in place or into Mod Organizer's overwrite folder. Exports into a folder.
- Undo and redo for the physics changes.
- An introduction on the first start (Help > Introduction).
- Optional MCP server on 127.0.0.1 for MCP clients.
