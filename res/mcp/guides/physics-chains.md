# Physics chains
Giving hair, ponytails, braids, ribbons and hanging jewelry SMP physics: the workflow, chains of custom bones made from the mesh or by hand, their weights, the physics XML and its settings, colliders, other files of the same hair (hairline, variants, wigs), checking it in a simulation, and the traps.

Skyrim's SMP (HDT Skinned Mesh Physics) moves custom bones that an XML linked from the NIF declares, and the mesh follows them through its weights. Hair needs: a chain of bones down every part that hangs, weights that blend smoothly along each chain, an XML with the bones, their constraints and the colliders, and the link on the NIF's root node.

## Workflow

1. Load the hair and the head collider it rests on (a head collision mesh of the hair mod, usually hidden in game). The collider is the attachment the chains start from and what the hair collides with.
2. `make_physics_chains` with `preview: true`: which parts hang, how many chains, how long. Nothing that hangs (a short cut, a bun): leave the hair static.
3. Rig: `make_physics_chains`, in strands mode when the hair is made of separate strands or cards (most hairs are, `list_mesh_parts` shows it), else in parts mode. Hand-made chains for what neither can do. One chain per strand: two parallel chains on the same strand pull it apart.
4. The other shapes of the hair take the weights (below).
5. `write_physics_xml` from a template XML, then `set_extra_data` for the link.
6. `validate_project` (unweighted vertices, bones the XML doesn't declare, strands left on the head, abrupt weights, names of head parts), `simulate_physics` with motions, renders of the chains (`render_view` `skeleton`, `weightBone`) and of moments of the motions (`render_view` `physics`).
7. Export. Ask the user to judge it in game.

## Strands mode

`make_physics_chains` with `mode: "strands"`. Every strand follows one chain, picked by where it hangs, and how far down the chain a vertex is depends only on where it is. So nothing stretches sideways, and layers at the same place move the same. Load the head collider as `rootShape`, and the body collider as `bodyShape` if there is one (built with a preset with large shapes, so there is room for all).

**Loose hair** needs no more: without `chains` it gets a chain at the front left, front right and back, as far as hair hangs there, and short hair stays with the head. Such a chain starts at most about 1.5 above `hangBelow`, so to move more of the hair raise that too, not only the chain's `start`.

**Everything else needs its own chains.** `preview: true` lists the `strands` (whole pieces) and the `hanging` parts of them below `hangBelow`, with positions. Sort them first:

- *The tail itself* (ponytail, braid): starts at the tie. Give the whole `strands` to one chain with a `path` from the tie over its bend, so the motion starts right at the tie, and `hold` with the tie as its center, so the roots stay in it. About `joints` 8 for a long one, `sideways` 0.35; 0.5 to 1 for a braid that lies around the head before it hangs.
- *Hair combed into the tie.* It lies on the head along its whole length (`headDistance` below about 2, `tipHeadDistance` too), only its top and lowest point can look like the tail's. Leave it in no chain. Swinging with the tail it would uncover the skin behind it.
- *A low side tail*: the hair by the head above the tie should move too. Start the `path` at ear height, give the chain the hair combed into it as well, and let that fade out with `fade` (`top` just above the tie).
- *Hair combed across the neck* to the other side: leave it on the head. A chain along its path tears and hooks over the shoulder.
- *Buns*: one chain with one joint, limits about 0.15 to 0.25.
- *Loose hair beside these*: chains with `selectHanging`, e.g. `{"name": "FrontL", "selectHanging": {"tipX": [null, 0], "tipY": [-3, null]}}`.
- *Hair parted at the back, both halves hanging in front*: two chains, each half to its side, none for the back.
- *A braid lying on loose hair*: the chain of the hair below it. Strands of one hair don't collide, on its own chain it sinks in.
- *Strands that grow low on the neck or all over the head* (dreads): `rootLength` keeps each root in place.

A back in one chain moves as one piece. Several chains by where the strands' tips are (`tipX` ranges) make it livelier, but leave gaps when they are too loose: limits about 0.3.

Each chain comes back with `settings` that suit its length. Pass them on to `write_physics_xml` in its `chains`, with `alignFrames: true`. Shapes that lie in the same place (a hairline copy) go into `shapes` together, so they move the same. It moves the strands up to `maxPush` away from the body; other files of the hair need the same.

## Parts mode

For hair whose strands aren't separate. `make_physics_chains` then does what rigging by hand does:

1. **Roots.** The vertices on the attachment: give `rootShape`, a head collision mesh the hair sits on (vertices within `rootDistance` of it), or the tool uses a sphere around `anchorBone` (`rootCenter`, `rootRadius`). `rootMinHeight` keeps the neck and shoulders out. Hand-made hair rigs hand over from the head to the chains at about ear level; `rootMinHeight: 0` (roots only from the head bone's height up) does the same, so hair lying on the cheeks and neck already hangs on the chain.
2. **Hanging parts.** Every vertex gets its distance from the roots along the mesh. Separate hair cards closer than `linkDistance` count as joined, so layered cards are one strand. A part that hangs farther than `minHang` gets a chain; buns and volume on the scalp don't.
3. **Splitting.** A part that starts hanging around the head over a wider angle than `sectorAngle` is split (open hair: the back and the two sides). Groups that come together again at their tips (`minTipGap`, a thick ponytail) stay one chain. A part that runs around the head instead of down (`minDrop`) stays rigid: gravity would pull it off the head. `minJointDrop` ends a chain where the strand stops going down, and `lockGap` makes a chain follow one lock where a band of hair falls apart into separate locks.
4. **Bones.** Each chain has a root on the attachment, parented to `anchorBone` and not simulated, and moving joints every `boneSpacing` along the strand, at most `maxBones`. Names are `<prefix> <side> <n>`, side as seen from her: Front, FrontR, R, BackR, Back, BackL, L, FrontL.
5. **Weights.** Vertices keep their bones up to `hangStart`, then blend along the chain, each segment following the joint at its top; chains are blended where strands touch (`smoothRadius`), and the chains and the anchor where a chain meets hair that stays (`borderRadius`), so planes across the border don't stretch. What a chained vertex keeps of body bones other than the anchor (a hair's spine weights at the neck) moves to the anchor the further down the chain it is (`fadeBodyBones`): hair resting on the chest that follows the spine and a chain at once can't move off the body collider and jitters. One undo step; the bones are not in the undo history (an automatic snapshot is taken).

Run it with `preview: true` first: it reports the chains, their length and where they start, and `longestHang` and `lowestPoint` of the shape, without changing anything. Draw them with `render_view` `skeleton` (the chain bones) and `display: {"lighting": false}` to see `weightBone` colors on dark hair.

**Two passes** match hand-made rigs best:

- Long hair with the defaults (`boneSpacing` 8, `minHang` 12).
- Then the loose strands framing the face with a second `prefix`, `skipChained: true` (leaves out what the first pass took), short settings (`hangStart` 1.5, `minHang` 4, `boneSpacing` 3.5, `maxBones` 3, `rootDistance` 1, `maxChains` 2, `minTipGap` 0), `hangBelow` about 2 (only what hangs from ear level down moves, the volume on the head stays) and `sides` limited to the front and the sides. Hand-made short hairs usually have exactly two such chains.

`replace: true` makes the chains of a prefix again; the old bones' weights go back to the bone they hung on first. A mesh made of several shapes that hang together (a hair whose locks are a separate shape) is rigged in one run with `shapes`, so both get the same chains.

## Chains by hand

Some parts the detection can't find or splits wrong: a braid that starts on the crown and lies on the scalp before it hangs, many thin strands close together (bead curtains, tassels), jewelry hanging from a static pin. Rig those yourself:

1. **Find the parts.** `list_mesh_parts` lists the separate pieces with their bounds and centers; `mask_ops` with op `parts` and `get_mask` give a piece's vertices, `get_shape_geometry` their positions. A strand's centerline: the middle of its vertices in height slices from top to bottom.
2. **Bones.** `add_custom_bone` with `globalPosition` (a point on the centerline) and `parent` (the head for the first bone, then the bone above), evenly spaced along the strand from where it starts to move to near its tip. Custom bones stay in the skeleton across projects: when one exists already, `edit_bone` moves it and `add_bones` gives it to the project. For a matching chain on the other side (left/right dress panels, pigtails), rig one side and make the other with `duplicate_bones` with `mirror: true` (`find`/`replace` for L/R names, `parent` for the other side's root); `mirror_bones` mirrors existing custom bones on X. The copies have no weights, and saving leaves out bones without weights (unless weighted bones hang from them), so weight them too.
3. **Weights.** `set_weights` with `normalize: false`, and the shape's other bones set to 0 on those vertices. Make them **linear over the whole length**: each bone 1 at its own point on the strand and fading to 0 at the bones above and below, so every vertex blends its two nearest bones. Weights that are 1 down to a joint and then switch (or only blend in a short band below each joint) look like hinges. A rigid piece (a disc, a bead, a clasp) can follow one bone fully.
4. Parts that shouldn't move (the pin, a band on the head) stay on the head.
5. `write_physics_xml` with `chains` (`[head, bone 1, …, tip]` per strand) and a `profile` for each.

## The physics XML

`write_physics_xml` writes the XML with the settings of a template XML: its `<bone-default>` and `<generic-constraint-default>` blocks are profiles 0, 1, …; `profiles` picks one per chain root (e.g. stiffer settings for the short face strands), or each entry of `chains` has its own. It declares the chain roots and every other bone of the simulated shapes first, without mass, so they follow the skeleton; then the moving joints with their profile, each constrained to the joint above; then the shapes (`perVertexShapes`, also names of shapes in other files like an elf variant) and last the colliders (`perTriangleShapes`, `{name, like}` copies a collider block of the template).

- **Order matters.** SMP gives a shape every bone it is weighted to when it reads the shape; a collider written before the chain bones makes them all kinematic, and the chains don't move.
- Bones of colliders in other files go in `kinematicBones`.
- **Frames.** A template's limits are usually made for hair hanging down: around Z it twists, around X and Y it swings. `alignFrames: true` turns each joint's frame along its strand, so a ponytail sticking out backwards swings with the swing limits instead of sweeping sideways with the twist limits.
- **One XML per NIF.** The root links one file. A NIF with the hair and a moving accessory needs both in one XML: one system with all kinematic bones first, then each part's defaults with its bones, the constraints, the shapes, and every collider once at the end.
- Link it with `set_extra_data` on the root node: name `HDT Skinned Mesh Physics Object`, value the XML's path as the game finds it (`Data\meshes\…`). Setting or deleting it there replaces any link of the loaded files.
- **Settings only:** when only masses, damping or limits change, edit or write the XML again; the NIF stays as it is.

## Settings by kind

Keep a template with a profile per kind of part and pick per chain:

- **Loose hair:** free (about ±0.45 swing per joint with few joints, ±0.15 twist, no spring stiffness), mass about 0.3, damping about 0.4 linear and 0.6 angular.
- **Long hair** (chains from 18 units, fully from 30): looks too light with that. It needs more damping (0.7 and 0.97), tighter joints (0.6 times the limits) and mass (0.6, inertia 30) together, one alone does little. All joints of a chain together should turn by about 2.4 at most, or the end flips over.
- **Short strands at the face, short hair at the back:** small swing limits and some spring stiffness, so they wiggle and come back.
- **Braids, thick locks:** heavier and more damped (mass about 0.5, damping 0.6 and 0.8) than loose hair, or they look light and float.
- **Jewelry, beads, tassels:** light (mass about 0.05) with wide limits. A bone that carries many such bodies (a disc the tassels hang from) needs a normal hair mass or more, or the light bone can't hold them and its joint stretches.
- Hair that rests on a body collider (strands over the chest) needs room to move off it: tight limits or a stiff spring pull it back into the collider, and it jitters, worst on larger bodies. Free limits work better there.

## Colliders

- **Names.** SMP finds a mesh by its name in the game. For a head part that is its editor ID in the plugin, not the shape's name in the NIF, for a wig it is the shape's name. Without the name in the XML the hair moves but collides with nothing, although it does in every simulation of the NIF. `validate_project` with `plugin` and `headPartModel` finds it; add the editor IDs to `perVertexShapes`.
- The head collider stops hair going through the head. Keep it thin (`margin` 0.02, `penetration` 0.01): a thick one makes hair tremble at rest. Only short strands at the nape or hair that moves right on the scalp can pass a thin one in one step, they need about 0.2 and 1.
- The body collider's margin makes hair shake the most: 0.5 or less.
- A collider's settings come from the XML of the NIF it is in. When the head collider comes from another file with its own XML (a shared collision mesh of an armor), add the collider shape to the hair's NIF too, without a shader so it isn't drawn, to get the hair's settings.
- Hair modeled inside a body collider's margin (lying on the shoulders) starts inside it, gets pushed out and stretches; check with and without that collider.

## Other files of the same hair

- **Copies with the same vertices** (a hairline or alpha-test copy, a second LOD): `set_reference_shape` on the rigged shape, `transfer_weights`, `set_reference_shape` with `unset`.
- **Meshes bound to a head at another place** (Bad Bones warnings): bones added at the mesh's own coordinates end up off by the same distance in the game. Their place is the head's global transform times its skin-to-bone.
- **Similar meshes** (a variant for another race or head): `copy_bone_weights` from the rigged shape. Check strands the copy misses (thin braids far from the reference): weight those along their own length on the matching chain's bones. Put every shape's name in `perVertexShapes`, also those in other files.
- **Accessories** that hang with one hair go into that hair's chains and XML; accessories shared by several hairs keep their own.
- **Wigs (Skyrim armor):** the armor addons of one armor that use the same body slot show only one mesh, so accessories of a wig go into the wig's mesh, and the mesh links one XML that has all its moving parts. Wig meshes don't use the head part's dynamic shape type. The inventory or ground mesh has no skinning and no physics link.

## Checking it

`simulate_physics` runs SMP without the window: settle, turn her back and forth, settle again. Load the colliders the XML names (the head, body collision meshes) so it collides like in game; `xml` uses a file that isn't installed yet.

- `exploded`, `invalid`: broken setup.
- `stretched`: a link far longer than at rest. The constraint gives way: the mesh starts inside a collider (test without it to confirm), or a light bone carries heavy parts (see Settings).
- `sags`: hangs far off its pose. Some sag is normal, hand-made rigs settle a few units lower too.
- `doesNotReturn`: settles somewhere else after the motion; caught on a collider or tangled. Long heavy chains often settle elsewhere in the simulation and are fine in game.
- `jitters`: keeps shaking at rest (`jitter`, the frame-to-frame change of its velocity). The simulation's contacts shake more than the game's, so compare against a rig that is known to be fine instead of trusting the flag alone. `swingAfter` is still swinging after the motion (little damping).

With `motions` it plays what a character does instead (`["rest", "head", "turn", "run", "walk", "rest"]`), with the game's animations and FSMP settings, and measures each motion. `head` matters most: only there the hair moves against the shoulders. What the numbers point to, best compared with a rig that is known to be fine:

- Good hair: `swing` about 15 for `head` and 8 to 12 for `run`, `chatter` below 0.05, `stretch` below 2, `turn` below 150. Numbers that only punish shaking favour hair that hardly moves.
- `drift` after the last `rest`: a strand that hung in front stayed behind the shoulder. Tighter joints help (limits times 0.65). On large bodies it can also rest beside the chest, which is fine: look at it.
- `chatter` (shaking) mostly comes from the body collider's margin: a smaller margin in the hair's XML calms it, stiffness and damping hardly do. Hair that only touches the shoulders can be better off without the body collider.
- `stretch` comes from the weights, not the XML. `stretchedBetween` names the bones: two chains (give each connected lock one mix of chains instead of splitting it), head and chain (a longer transition), spine and chain (no spine weights beside moving hair).
- `limit` near 1 with little `swing`: the joints hold the hair, widen their limits. `turn` above about 150: the end flips over, the limits add up over the joints of a long chain, so give long chains less per joint.

`variants` runs the same motions for several settings in one call and compares them: joint `limits`, collider `margins`, damping, frame rates (30 and 120 too), and bodies with `bodyFile` or `preset`. Use it before writing another XML.

`render_view` with `physics` shows moments of the same motions. Look at them too: hair that flips or splits into stripes can have good numbers.

The tool only checks the mechanics. Ask the user to look at the hair in game.

## Traps

- Stretching in one part of a strand: look for two chains on it (two passes, or a strand split by the detection) and keep one, moving the other's weights to it.
- A loaded NIF's XML link is read from the game's Data folder. When an older XML is installed there, new chain bones it doesn't declare fall forever in the window's preview; check the installed file first.
- Bones a project doesn't have any more can still be in the skeleton from an earlier file (`list_skeleton_bones` shows `inProject`): add them with `add_bones` or move them with `edit_bone` instead of `add_custom_bone`. A file loaded later that has bones of the same names places them as in the file, unless a shape of the project uses them.
- Vertex alpha on hair shaders: set it only on shapes that already have an alpha property. `set_alpha_property` with `vertexAlpha` creates one and turns on vertex colors, which makes an opaque part (thick locks) alpha-tested.
