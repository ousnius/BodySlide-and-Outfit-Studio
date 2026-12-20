/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#include "BodyPhysicsMcp.h"
#include "ActorScene.h"
#include "Descriptions.h"
#include "FsmpConfig.h"
#include "SceneView.h"
#include "mcp/McpArgs.h"

#include <wx/image.h>
#include <wx/mstream.h>
#include <wx/log.h>
#include <wx/utils.h>

#include <algorithm>
#include <cmath>

using nlohmann::json;
using namespace BodyPhysics;
using namespace nifly;

namespace {
constexpr const char* ServerName = "bodyphysics";
constexpr const char* InterfaceVersion = "1.0.0";

constexpr const char* Instructions =
	"Controls the open BodyPhysics window: a Skyrim actor (body, head, hair, outfits, genitals) with CBPC bounce physics and "
	"collision shapes, HDT-SMP (FSMP) physics XMLs, and GT Softbody. The user watches the view while you "
	"tune: change values, then look with screenshot (simulate_ms lets the physics move first, with an animation playing). "
	"Start with get_status. Nothing is saved by these tools: the changes stay in memory, the user saves them from the File "
	"menu, and Edit > Undo takes a tool's change back. CBPC values have two weights (0 and 100) that the actor's weight "
	"blends. Collision shapes are spheres or capsules on bones, in the bone's space, in game units. To judge a change by numbers, "
	"measure_motion runs the animation and reports how far and how fast groups of bones move (like one breast against the "
	"other, or before and after); bone_state is a snapshot. bulk_smp_bones and bulk_smp_joints change many bones or joints "
	"matching name patterns in one step.";

json Vec(const Vector3& v) {
	return json::array({std::round(v.x * 1000.0f) / 1000.0f, std::round(v.y * 1000.0f) / 1000.0f, std::round(v.z * 1000.0f) / 1000.0f});
}

Vector3 ReadVec(const json& args, const char* name) {
	const json* value = McpArgs::Find(args, name);
	if (!value || !value->is_array() || value->size() != 3)
		McpArgs::Wrong(name, "an array of three numbers [x, y, z]");
	for (auto& item : *value)
		if (!item.is_number() || !std::isfinite(item.get<float>()))
			McpArgs::Wrong(name, "an array of three numbers [x, y, z]");
	return Vector3((*value)[0].get<float>(), (*value)[1].get<float>(), (*value)[2].get<float>());
}

// 1 weight 0, 2 weight 100, 3 both
int Weights(const json& args) {
	const std::string weight = McpArgs::String(args, "weight", "both");
	if (weight == "0")
		return 1;
	if (weight == "100")
		return 2;
	if (weight == "both")
		return 3;
	McpArgs::Wrong("weight", "\"0\", \"100\" or \"both\"");
}

std::vector<uint8_t> EncodePng(const wxImage& image) {
	wxMemoryOutputStream stream;
	if (!image.SaveFile(stream, wxBITMAP_TYPE_PNG))
		return {};
	std::vector<uint8_t> png(stream.GetSize());
	stream.CopyTo(png.data(), png.size());
	return png;
}

const char* RoleText(uint8_t roles) {
	const bool affected = roles & CBPC::RoleAffected;
	const bool collider = roles & CBPC::RoleCollider;
	return affected && collider ? "both" : affected ? "affected" : collider ? "collider" : "none";
}
}

BodyPhysicsMcp::BodyPhysicsMcp(ActorScene& inScene, SceneView& inView, wxEvtHandler& mainThread)
	: scene(inScene)
	, view(inView)
	, protocol(registry, ServerName, InterfaceVersion, Instructions)
	, server(protocol)
	, dispatcher([this, handler = &mainThread]() { handler->CallAfter([this]() { dispatcher.ProcessPending(); }); }) {
	AddStatusTools();
	AddCbpcTools();
	AddCollisionTools();
	AddSmpTools();
	AddSceneTools();
	AddMotionTools();
}

BodyPhysicsMcp::~BodyPhysicsMcp() {
	Stop();
	dispatcher.Shutdown();
}

bool BodyPhysicsMcp::Start(int port, std::string& outError) {
	*stopping = false;
	if (!server.Start(port, outError))
		return false;
	wxLogMessage("MCP server listening at %s.", server.GetUrl());
	return true;
}

void BodyPhysicsMcp::Stop() {
	if (!server.IsRunning())
		return;
	*stopping = true;
	server.Stop([this]() { dispatcher.ProcessPending(); });
	wxLogMessage("MCP server stopped.");
}

void BodyPhysicsMcp::Changed() {
	if (onChanged)
		onChanged();
}

void BodyPhysicsMcp::Add(McpTool tool, std::chrono::milliseconds timeout) {
	Handler handler = std::move(tool.handler);
	auto stoppingFlag = stopping;
	const std::string name = tool.name;
	tool.handler = [this, handler, stoppingFlag, name, timeout](const json& args) {
		auto result = std::make_shared<McpToolResult>();
		auto run = [handler, stoppingFlag, name, args, result]() {
			if (*stoppingFlag) {
				*result = McpToolResult::Error("The MCP server is stopping.");
				return;
			}
			wxLogMessage("MCP: %s", name);
			try {
				*result = handler(args);
			}
			catch (const McpToolError& error) {
				*result = McpToolResult::Error(error.what());
			}
			catch (const json::exception& error) {
				*result = McpToolResult::Error(std::string("Invalid arguments: ") + error.what());
			}
			catch (const std::exception& error) {
				*result = McpToolResult::Error(error.what());
			}
		};
		switch (dispatcher.Run(run, timeout)) {
			case MainThreadDispatcher::Result::Done: return *result;
			case MainThreadDispatcher::Result::TimedOut: return McpToolResult::Error("The call timed out; it may still finish. Check with get_status.");
			default: return McpToolResult::Error("BodyPhysics is closing.");
		}
	};
	registry.Add(std::move(tool));
}

/* Status and the view */

void BodyPhysicsMcp::AddStatusTools() {
	Add({"get_status",
		 "What's loaded and running: the actor, where the physics comes from (load order or preset), CBPC and SMP state, the "
		 "Softbody XML, the genitals, the outfits, the animation and what's changed but not saved.",
		 McpSchema(),
		 {},
		 true,
		 false,
		 [this](const json&) {
			 McpToolResult result;
			 json& d = result.data;
			 d["sex"] = scene.IsFemale() ? "female" : "male";
			 d["body"] = scene.GetBodySet();
			 d["preset"] = scene.GetPreset();
			 d["weight"] = scene.GetWeight();
			 d["bodyMode"] = scene.GetBodyMode() == BodyMode::Smp ? "SMP" : "CBPC";
			 d["physicsHeld"] = scene.IsPhysicsHeld();
			 d["cbpcPreset"] = scene.GetCbpcPresetFolder();
			 d["cbpcCollisionPreset"] = scene.GetCbpcCollisionPreset();
			 d["smpPreset"] = scene.GetSmpPreset();
			 d["cbpcRunning"] = scene.IsCbpcRunning();
			 d["cbpcStatus"] = scene.GetCbpcStatus();
			 d["collisionFile"] = scene.GetCollisionFile() ? scene.GetCollisionFile()->GetFileName() : std::string();
			 d["smpEnabled"] = scene.IsSmpEnabled();
			 d["smpRunning"] = scene.IsSmpRunning();
			 d["smpPaused"] = scene.IsSmpPaused();
			 d["smpObject"] = scene.GetSmpObject();
			 d["smpXmls"] = scene.GetSmpLinkedXmls();
			 d["softbodyXml"] = scene.GetSoftbodyXml();
			 d["genitals"] = scene.GetGenitals();
			 json outfits = json::array();
			 for (size_t i = 0; i < scene.GetOutfitCount(); i++)
				 outfits.push_back(scene.GetOutfit(i)->label);
			 d["outfits"] = outfits;
			 const auto animations = scene.GetAnimationNames();
			 const int animation = scene.GetAnimation();
			 d["animation"] = animation >= 0 && static_cast<size_t>(animation) < animations.size() ? animations[static_cast<size_t>(animation)] : std::string();
			 d["animationPlaying"] = scene.IsAnimationPlaying();
			 d["unsaved"] = {{"cbpcPhysics", scene.IsCbpcPhysicsModified()},
							 {"collisions", scene.IsCollisionModified()},
							 {"smpXmls", scene.GetModifiedSmpXmls()},
							 {"fsmp", scene.IsFsmpModified()}};
			 d["undo"] = scene.GetUndoLabel();
			 return result;
		 }});

	McpTool shot{"screenshot",
				 "A picture of the view as the user sees it (with the overlays the view shows). simulate_ms first lets the physics and the "
				 "animation run that long, to see the bounce. view turns the camera for the picture only: current, front, back, left, right, "
				 "top, bottom.",
				 McpSchema({{"width", McpProp("integer", "Pixels, 64 to 2048. Default 800.")},
							 {"height", McpProp("integer", "Pixels, 64 to 2048. Default 800.")},
							 {"view", McpProp("string", "current (default), front, back, left, right, top or bottom.")},
							 {"simulate_ms", McpProp("integer", "Run the physics and animation this long first, up to 10000. Default 0.")},
							 {"overlay", McpProp("string", "What's drawn over the meshes for the picture: physics (bone markers), collisions, skeleton, all, or none (the meshes only). Default: as the view has it.")}}),
				 {},
				 true,
				 false,
				 [this](const json& args) {
					 const int width = std::clamp(McpArgs::Int(args, "width", 800), 64, 2048);
					 const int height = std::clamp(McpArgs::Int(args, "height", 800), 64, 2048);
					 const int simulate = std::clamp(McpArgs::Int(args, "simulate_ms", 0), 0, 10000);
					 if (simulate > 0) {
						 const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(simulate);
						 while (std::chrono::steady_clock::now() < until) {
							 scene.Pump();
							 wxMilliSleep(1);
						 }
					 }

					 const OverlayMode overlayBefore = scene.GetOverlayMode();
					 const std::string overlay = McpArgs::String(args, "overlay", "");
					 if (!overlay.empty()) {
						 const char* names[] = {"physics", "collisions", "skeleton", "all", "none"};
						 bool known = false;
						 for (int o = 0; o < OverlayModeCount; o++)
							 if (overlay == names[o]) {
								 scene.SetOverlayMode(static_cast<OverlayMode>(o));
								 known = true;
							 }
						 if (!known)
							 McpArgs::Wrong("overlay", "physics, collisions, skeleton, all or none");
					 }

					 wxImage image;
					 const bool rendered = view.RenderImage(width, height, McpArgs::String(args, "view", "current"), image);
					 if (scene.GetOverlayMode() != overlayBefore)
						 scene.SetOverlayMode(overlayBefore);
					 if (!rendered)
						 throw McpToolError("Rendering failed: the window may be minimized.");
					 McpToolResult result;
					 result.images.push_back({EncodePng(image)});
					 result.data["width"] = width;
					 result.data["height"] = height;
					 return result;
				 }};
	Add(std::move(shot), std::chrono::seconds(40));
}

/* CBPC bounce */

void BodyPhysicsMcp::AddCbpcTools() {
	Add({"list_cbpc_sections",
		 "The CBPC sections of settings the actor's bones use (like Breast, Butt, Belly, Thigh), with the bones mapped to each and "
		 "the section of the other side.",
		 McpSchema(),
		 {},
		 true,
		 false,
		 [this](const json&) {
			 if (!scene.EnsureCbpcConfig())
				 throw McpToolError("CBPC's configs couldn't be read (no CBPCMasterConfig, or no physics chosen yet).");
			 json sections = json::array();
			 for (auto& section : scene.GetActorCbpcSections()) {
				 json nodes = json::array();
				 std::string mirror;
				 for (auto& name : scene.GetSkeletonBoneNames())
					 if (scene.GetCbpcSection(name) == section) {
						 nodes.push_back(name);
						 if (mirror.empty())
							 mirror = scene.GetCbpcMirrorSection(name);
					 }
				 sections.push_back({{"section", section}, {"nodes", nodes}, {"mirrorSection", mirror}});
			 }
			 McpToolResult result;
			 result.data["sections"] = sections;
			 return result;
		 }});

	Add({"get_cbpc_settings",
		 "The settings of a CBPC section at weight 0 and 100, the file each comes from, and what each does.",
		 McpSchema({{"section", McpProp("string", "A section, from list_cbpc_sections.")}}, {"section"}),
		 {},
		 true,
		 false,
		 [this](const json& args) {
			 const std::string section = McpArgs::String(args, "section");
			 if (!scene.EnsureCbpcConfig())
				 throw McpToolError("CBPC's configs couldn't be read.");
			 json settings = json::object();
			 for (auto& key : scene.GetCbpcSettingKeys(section)) {
				 float v0 = 0.0f;
				 float v100 = 0.0f;
				 if (!scene.GetCbpcSetting(section, key, v0, v100))
					 continue;
				 settings[key] = {{"weight0", v0},
								  {"weight100", v100},
								  {"source", scene.GetCbpcSettingSource(section, key)},
								  {"description", Descriptions::CbpcSetting(key).ToUTF8().data()}};
			 }
			 if (settings.empty())
				 throw McpToolError("The section '" + section + "' has no settings. list_cbpc_sections lists the sections.");
			 McpToolResult result;
			 result.data["section"] = section;
			 result.data["settings"] = settings;
			 return result;
		 }});

	Add({"set_cbpc_settings",
		 "Changes CBPC settings of a section, live (like the sliders). One undo step. mirror also changes the other side's section "
		 "the same way. relative adds the values instead of setting them.",
		 McpSchema({{"section", McpProp("string", "The section.")},
					{"values", McpNumberMap("Setting -> value, like {\"stiffness\": 0.15, \"damping\": 0.92}.")},
					{"weight", McpProp("string", "\"0\", \"100\" or \"both\" (default).")},
					{"mirror", McpProp("boolean", "Also the other side's section. Default false.")},
					{"relative", McpProp("boolean", "Add the values to the current ones. Default false.")}},
				   {"section", "values"}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 const std::string section = McpArgs::String(args, "section");
			 const auto values = McpArgs::FloatMap(args, "values");
			 const int weights = Weights(args);
			 const bool relative = McpArgs::Bool(args, "relative", false);
			 if (!scene.CanEditCbpc())
				 throw McpToolError("CBPC editing is off: the body bounces with SMP, or an outfit is worn (Outfits page).");
			 if (!scene.EnsureCbpcConfig())
				 throw McpToolError("CBPC's configs couldn't be read.");

			 std::string mirror;
			 if (McpArgs::Bool(args, "mirror", false))
				 for (auto& name : scene.GetSkeletonBoneNames())
					 if (scene.GetCbpcSection(name) == section && !scene.GetCbpcMirrorSection(name).empty()) {
						 mirror = scene.GetCbpcMirrorSection(name);
						 break;
					 }

			 std::vector<std::string> sections{section};
			 if (!mirror.empty())
				 sections.push_back(mirror);
			 // Every setting is looked up before any changes: a name that's wrong leaves the section as it was
			 for (auto& [key, value] : values) {
				 float v0 = 0.0f;
				 float v100 = 0.0f;
				 if (!scene.GetCbpcSetting(section, key, v0, v100))
					 throw McpToolError("The section '" + section + "' has no setting '" + key + "'. get_cbpc_settings lists them.");
			 }
			 scene.BeginEdit(ActorScene::EditCbpcPhysics, "MCP: " + section, sections);
			 json changed = json::object();
			 for (auto& [key, value] : values) {
				 float v0 = 0.0f;
				 float v100 = 0.0f;
				 if (!scene.GetCbpcSetting(section, key, v0, v100)) {
					 scene.EndEdit();
					 throw McpToolError("The section '" + section + "' has no setting '" + key + "'. get_cbpc_settings lists them.");
				 }
				 if (relative)
					 scene.ChangeCbpcSetting(section, key, weights, value, mirror);
				 else
					 scene.SetCbpcSetting(section, key, weights, value, mirror);
				 scene.GetCbpcSetting(section, key, v0, v100);
				 changed[key] = {{"weight0", v0}, {"weight100", v100}};
			 }
			 scene.EndEdit();
			 Changed();
			 McpToolResult result;
			 result.data["section"] = section;
			 result.data["mirrorSection"] = mirror;
			 result.data["values"] = changed;
			 return result;
		 }});
}

/* CBPC collision shapes */

void BodyPhysicsMcp::AddCollisionTools() {
	Add({"import_cbpc_preset",
		 "Imports another CBPC preset into the mix: a mod's folder (its collisions for the actor and its bounce, mapped by bone) or one "
		 "CBPConfig / CBPCollisionConfig file. Its bone names are taken the way the skeleton writes them. Nothing changes until "
		 "mix_cbpc picks it for a region or a bone.",
		 McpSchema({{"path", McpProp("string", "The folder or file.")}}, {"path"}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 std::string error;
			 if (!scene.ImportCbpcPreset(McpArgs::String(args, "path"), error))
				 throw McpToolError(error);
			 Changed();
			 McpToolResult result;
			 json sources = json::array();
			 for (size_t s = 0; s < scene.GetMixSourceCount(); s++)
				 sources.push_back(scene.GetMixSourceLabel(s));
			 result.data["sources"] = sources;
			 return result;
		 }});

	Add({"mix_cbpc",
		 "The mix of imported CBPC presets by body region: lists the regions with the source each takes its collisions and bounce from "
		 "(0 the project, then the imports; -1 mixed), or picks a source for a region or for one bone of it. One undo step.",
		 McpSchema({{"region", McpProp("string", "Breasts, Butt, Belly, Thighs, Calves, Feet, Hands, Vagina, Genitals or Other.")},
					{"node", McpProp("string", "One bone instead of a whole region.")},
					{"source", McpProp("integer", "The source to take it from.")}}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 if (scene.GetMixSourceCount() < 2)
				 throw McpToolError("Nothing is imported; import_cbpc_preset first.");
			 if (McpArgs::Has(args, "source")) {
				 const int source = McpArgs::Int(args, "source", 0);
				 if (source < 0 || static_cast<size_t>(source) >= scene.GetMixSourceCount())
					 throw McpToolError("There's no source " + std::to_string(source) + ".");
				 if (McpArgs::Has(args, "node")) {
					 scene.SetNodeSource(McpArgs::String(args, "node"), static_cast<size_t>(source));
				 }
				 else {
					 const std::string name = McpArgs::String(args, "region");
					 bool found = false;
					 for (auto region : scene.GetMixRegions())
						 if (StringsEqualInsens(ActorScene::RegionName(region), name.c_str())) {
							 scene.SetRegionSource(region, static_cast<size_t>(source));
							 found = true;
						 }
					 if (!found)
						 throw McpToolError("No source has the region '" + name + "'.");
				 }
				 Changed();
			 }

			 json sources = json::array();
			 for (size_t s = 0; s < scene.GetMixSourceCount(); s++)
				 sources.push_back(scene.GetMixSourceLabel(s));
			 json regions = json::array();
			 for (auto region : scene.GetMixRegions()) {
				 json nodes = json::array();
				 for (auto& node : scene.GetRegionNodes(region)) {
					 json has = json::array();
					 for (size_t s = 0; s < scene.GetMixSourceCount(); s++)
						 if (scene.SourceHasNode(s, node))
							 has.push_back(s);
					 nodes.push_back({{"node", node}, {"source", scene.GetNodeSource(node)}, {"sourcesWithIt", has}});
				 }
				 regions.push_back({{"region", ActorScene::RegionName(region)}, {"source", scene.GetRegionSource(region)}, {"nodes", nodes}});
			 }
			 McpToolResult result;
			 result.data["sources"] = sources;
			 result.data["regions"] = regions;
			 return result;
		 }});

	Add({"list_collision_shapes",
		 "The collision shapes of the actor's collision file, by node (bone): spheres and capsules, each end's offset (in the bone's "
		 "space) and radius at weight 0 and 100, and the node's roles (affected: pushed away; collider: pushes).",
		 McpSchema({{"node", McpProp("string", "Only this node. Default all.")}}),
		 {},
		 true,
		 false,
		 [this](const json& args) {
			 const CBPC::CollisionFile* file = scene.GetCollisionFile();
			 if (!file)
				 throw McpToolError("No collision file is loaded.");
			 const std::string only = McpArgs::String(args, "node", "");
			 json nodes = json::array();
			 auto& all = file->GetNodes();
			 for (size_t n = 0; n < all.size(); n++) {
				 const auto& node = all[n];
				 if (node.shapes.empty() || (!only.empty() && !StringsEqualInsens(node.name.c_str(), only.c_str())))
					 continue;
				 json shapes = json::array();
				 for (size_t s = 0; s < node.shapes.size(); s++) {
					 const auto& shape = node.shapes[s];
					 json ends = json::array();
					 for (int e = 0; e < (shape.capsule ? 2 : 1); e++)
						 ends.push_back({{"offset0", Vec(shape.points[e].offset[0])},
										 {"offset100", Vec(shape.points[e].offset[1])},
										 {"radius0", shape.points[e].radius[0]},
										 {"radius100", shape.points[e].radius[1]}});
					 shapes.push_back({{"shape", s}, {"kind", shape.capsule ? "capsule" : "sphere"}, {"ends", ends}});
				 }
				 nodes.push_back({{"node", node.name}, {"nodeIndex", n}, {"roles", RoleText(node.roles)}, {"shapes", shapes}});
			 }
			 McpToolResult result;
			 result.data["file"] = file->GetFileName();
			 result.data["nodes"] = nodes;
			 return result;
		 }});

	Add({"add_collision_shape",
		 "Adds a sphere or a capsule on a bone. A bone that isn't a node of the file yet becomes one with the roles given.",
		 McpSchema({{"bone", McpProp("string", "A bone of the skeleton, like \"NPC L Thigh [LThg]\".")},
					{"kind", McpProp("string", "sphere (default) or capsule.")},
					{"roles", McpProp("string", "For a new node: affected, collider or both (default).")}},
				   {"bone"}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 const std::string bone = McpArgs::String(args, "bone");
			 const bool capsule = McpArgs::String(args, "kind", "sphere") == "capsule";
			 const std::string roleName = McpArgs::String(args, "roles", "both");
			 uint8_t roles = scene.GetCollisionNodeRoles(bone);
			 if (roles == 0)
				 roles = roleName == "affected" ? CBPC::RoleAffected : roleName == "collider" ? CBPC::RoleCollider : (CBPC::RoleAffected | CBPC::RoleCollider);
			 std::string error;
			 if (!scene.AddCollisionShape(bone, capsule, roles, error))
				 throw McpToolError(error);
			 Changed();
			 int node = -1;
			 int shape = -1;
			 scene.GetCollisionSelection(node, shape);
			 McpToolResult result;
			 result.data["nodeIndex"] = node;
			 result.data["shape"] = shape;
			 return result;
		 }});

	Add({"edit_collision_shape",
		 "Moves or resizes a collision shape, live. Give move (an offset to add, in the bone's space) and/or radius_change, or "
		 "set_offset / set_radius for absolute values. end picks a capsule's end; weight which weight's values change; mirror "
		 "changes the other side's shape the same way, mirrored. One undo step.",
		 McpSchema({{"node", McpProp("string", "The node's name, or its nodeIndex as text.")},
					{"shape", McpProp("integer", "The shape's index on the node. Default 0.")},
					{"move", {{"type", "array"}, {"items", {{"type", "number"}}}, {"description", "[x, y, z] to add to the offset."}}},
					{"radius_change", McpProp("number", "To add to the radius.")},
					{"set_offset", {{"type", "array"}, {"items", {{"type", "number"}}}, {"description", "[x, y, z] to set the offset to."}}},
					{"set_radius", McpProp("number", "The radius to set.")},
					{"end", McpProp("string", "first, second or both (default). A sphere has one end.")},
					{"weight", McpProp("string", "\"0\", \"100\" or \"both\" (default).")},
					{"mirror", McpProp("boolean", "Also the other side's shape. Default false.")}},
				   {"node"}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 const CBPC::CollisionFile* file = scene.GetCollisionFile();
			 if (!file)
				 throw McpToolError("No collision file is loaded.");
			 if (!scene.CanEditCbpc())
				 throw McpToolError("CBPC editing is off: the body bounces with SMP, or an outfit is worn.");

			 const std::string nodeName = McpArgs::String(args, "node");
			 int nodeIndex = -1;
			 auto& nodes = file->GetNodes();
			 for (size_t n = 0; n < nodes.size(); n++)
				 if (StringsEqualInsens(nodes[n].name.c_str(), nodeName.c_str()) || nodeName == std::to_string(n))
					 nodeIndex = static_cast<int>(n);
			 if (nodeIndex < 0)
				 throw McpToolError("There's no node '" + nodeName + "'. list_collision_shapes lists them.");
			 const int shapeIndex = McpArgs::Int(args, "shape", 0);
			 if (shapeIndex < 0 || static_cast<size_t>(shapeIndex) >= nodes[nodeIndex].shapes.size())
				 throw McpToolError("The node has no shape " + std::to_string(shapeIndex) + ".");

			 const std::string endName = McpArgs::String(args, "end", "both");
			 const int ends = endName == "first" ? 1 : endName == "second" ? 2 : 3;
			 const int weights = Weights(args);
			 const bool mirror = McpArgs::Bool(args, "mirror", false);

			 // Everything is read before anything changes: an argument that's wrong leaves the shape as it was
			 const Vector3 move = McpArgs::Has(args, "move") ? ReadVec(args, "move") : Vector3();
			 const float radiusMove = McpArgs::Float(args, "radius_change", 0.0f);
			 const Vector3 setOffset = McpArgs::Has(args, "set_offset") ? ReadVec(args, "set_offset") : Vector3();
			 const float setRadius = McpArgs::Float(args, "set_radius", 0.0f);

			 scene.BeginEdit(ActorScene::EditCollision, "MCP: shape of " + nodes[nodeIndex].name);
			 if (McpArgs::Has(args, "move") || McpArgs::Has(args, "radius_change"))
				 scene.EditCollisionShape(nodeIndex, shapeIndex, ends, weights, move, radiusMove, mirror);
			 // Absolute values: the change from what each end and weight has now
			 if (McpArgs::Has(args, "set_offset") || McpArgs::Has(args, "set_radius")) {
				 for (int e = 0; e < 2; e++) {
					 if (!(ends & (1 << e)))
						 continue;
					 for (int w = 0; w < 2; w++) {
						 if (!(weights & (1 << w)))
							 continue;
						 const auto& shape = scene.GetCollisionFile()->GetNodes()[nodeIndex].shapes[shapeIndex];
						 if (e == 1 && !shape.capsule)
							 continue;
						 const Vector3 offsetChange = McpArgs::Has(args, "set_offset") ? setOffset - shape.points[e].offset[w] : Vector3();
						 const float radiusChange = McpArgs::Has(args, "set_radius") ? setRadius - shape.points[e].radius[w] : 0.0f;
						 scene.EditCollisionShape(nodeIndex, shapeIndex, 1 << e, 1 << w, offsetChange, radiusChange, mirror, true);
					 }
				 }
			 }
			 scene.EndEdit();
			 Changed();

			 const auto& shape = scene.GetCollisionFile()->GetNodes()[nodeIndex].shapes[shapeIndex];
			 json endsOut = json::array();
			 for (int e = 0; e < (shape.capsule ? 2 : 1); e++)
				 endsOut.push_back({{"offset0", Vec(shape.points[e].offset[0])},
									{"offset100", Vec(shape.points[e].offset[1])},
									{"radius0", shape.points[e].radius[0]},
									{"radius100", shape.points[e].radius[1]}});
			 McpToolResult result;
			 result.data["node"] = nodes[nodeIndex].name;
			 result.data["shape"] = shapeIndex;
			 result.data["ends"] = endsOut;
			 return result;
		 }});

	Add({"delete_collision_shapes",
		 "Deletes collision shapes, given as [nodeIndex, shape] pairs from list_collision_shapes. One undo step.",
		 McpSchema({{"shapes", {{"type", "array"}, {"items", {{"type", "array"}, {"items", {{"type", "integer"}}}}}, {"description", "[[nodeIndex, shape], ...]"}}}}, {"shapes"}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 std::vector<std::pair<int, int>> shapes;
			 for (auto& pair : args.at("shapes")) {
				 if (!pair.is_array() || pair.size() != 2)
					 McpArgs::Wrong("shapes", "an array of [nodeIndex, shape] pairs");
				 shapes.push_back({pair[0].get<int>(), pair[1].get<int>()});
			 }
			 if (!scene.DeleteCollisionShapes(shapes))
				 throw McpToolError("Nothing was deleted: the shapes weren't found, or CBPC editing is off.");
			 Changed();
			 McpToolResult result;
			 result.data["deleted"] = shapes.size();
			 return result;
		 }});
}

/* SMP */

void BodyPhysicsMcp::AddSmpTools() {
	Add({"list_smp_bones",
		 "The bones of the physics XMLs in use, with their values (mass, inertia, damping, friction, restitution, margin, gravity and wind "
		 "factors). By default only those the simulation moves.",
		 McpSchema({{"xml", McpProp("string", "Only this XML (as get_status lists them).")}, {"all", McpProp("boolean", "Also the kinematic bones. Default false.")}}),
		 {},
		 true,
		 false,
		 [this](const json& args) {
			 const std::string only = McpArgs::String(args, "xml", "");
			 const bool all = McpArgs::Bool(args, "all", false);
			 json bones = json::array();
			 for (auto& info : scene.GetSmpBones()) {
				 if ((!all && !info.dynamic) || (!only.empty() && !StringsEqualInsens(info.xml.c_str(), only.c_str())))
					 continue;
				 json values = json::object();
				 for (auto& key : Physics::SmpBoneValues::Keys())
					 if (const float* v = info.values.Find(key))
						 values[key] = *v;
				 bones.push_back({{"xml", info.xml}, {"bone", info.name}, {"dynamic", info.dynamic}, {"values", values}});
			 }
			 McpToolResult result;
			 result.data["bones"] = bones;
			 result.data["running"] = scene.IsSmpRunning();
			 return result;
		 }});

	Add({"set_smp_bone",
		 "Changes values of an SMP bone, live. mirror also changes the other side's bone. One undo step.",
		 McpSchema({{"xml", McpProp("string", "The XML, as list_smp_bones gives it.")},
					{"bone", McpProp("string", "The bone.")},
					{"values", McpNumberMap("Key -> value, like {\"mass\": 2, \"linearDamping\": 0.6}.")},
					{"mirror", McpProp("boolean", "Default false.")}},
				   {"xml", "bone", "values"}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 const std::string xml = McpArgs::String(args, "xml");
			 const std::string bone = McpArgs::String(args, "bone");
			 if (!scene.FindSmpBone(xml, bone))
				 throw McpToolError("There's no bone '" + bone + "' in " + xml + ". list_smp_bones lists them.");
			 scene.BeginEdit(ActorScene::EditSmp, "MCP: " + bone, {}, {xml});
			 for (auto& [key, value] : McpArgs::FloatMap(args, "values"))
				 scene.SetSmpBoneValue(xml, bone, key, value, McpArgs::Bool(args, "mirror", false));
			 scene.EndEdit();
			 Changed();
			 json values = json::object();
			 if (const auto* info = scene.FindSmpBone(xml, bone))
				 for (auto& key : Physics::SmpBoneValues::Keys())
					 if (const float* v = info->values.Find(key))
						 values[key] = *v;
			 McpToolResult result;
			 result.data["values"] = values;
			 return result;
		 }});

	Add({"list_smp_joints",
		 "The joints (generic constraints) of an XML that hold a bone: their limits, stiffness, damping, equilibrium and bounce, all "
		 "per axis (like \"angularLowerLimit.x\").",
		 McpSchema({{"xml", McpProp("string", "The XML.")}, {"bone", McpProp("string", "The bone.")}}, {"xml", "bone"}),
		 {},
		 true,
		 false,
		 [this](const json& args) {
			 json joints = json::array();
			 for (auto& joint : scene.GetSmpJoints(McpArgs::String(args, "xml"), McpArgs::String(args, "bone"))) {
				 json values = json::object();
				 for (auto& key : Physics::SmpJointValues::Keys())
					 if (const float* v = joint.values.Find(key))
						 values[key] = *v;
				 joints.push_back({{"bodyA", joint.bodyA}, {"bodyB", joint.bodyB}, {"values", values}});
			 }
			 McpToolResult result;
			 result.data["joints"] = joints;
			 return result;
		 }});

	Add({"set_smp_joint",
		 "Changes values of an SMP joint between two bones, live. mirror also changes the other side's joint. One undo step.",
		 McpSchema({{"xml", McpProp("string", "The XML.")},
					{"bodyA", McpProp("string", "The joint's first bone.")},
					{"bodyB", McpProp("string", "The joint's second bone.")},
					{"values", McpNumberMap("Key -> value, like {\"angularStiffness.x\": 300}.")},
					{"mirror", McpProp("boolean", "Default false.")}},
				   {"xml", "bodyA", "bodyB", "values"}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 const std::string xml = McpArgs::String(args, "xml");
			 const std::string a = McpArgs::String(args, "bodyA");
			 const std::string b = McpArgs::String(args, "bodyB");
			 if (!scene.FindSmpJoint(xml, a, b))
				 throw McpToolError("There's no joint " + a + " - " + b + " in " + xml + ". list_smp_joints lists them.");
			 scene.BeginEdit(ActorScene::EditSmp, "MCP: joint " + b, {}, {xml});
			 for (auto& [key, value] : McpArgs::FloatMap(args, "values"))
				 scene.SetSmpJointValue(xml, a, b, key, value, McpArgs::Bool(args, "mirror", false));
			 scene.EndEdit();
			 Changed();
			 McpToolResult result;
			 result.data["ok"] = true;
			 return result;
		 }});

	Add({"set_physics_source",
		 "Where CBPC's or SMP's physics comes from: a preset (a folder or one file: a CBPConfig/CBPCollisionConfig, or an XML such as a "
		 "Softbody preset like softbody2.xml, which goes on the body when no mesh links its name), or the load order. Loads it; "
		 "unsaved changes of that kind are lost.",
		 McpSchema({{"kind", McpProp("string", "cbpc or smp (smp also for Softbody).")}, {"path", McpProp("string", "The folder or file; empty or \"load_order\" for the load order.")}},
				   {"kind"}),
		 {},
		 false,
		 true,
		 [this](const json& args) {
			 const std::string kind = McpArgs::String(args, "kind");
			 std::string path = McpArgs::String(args, "path", "");
			 if (path == "load_order")
				 path.clear();
			 if (kind != "cbpc" && kind != "smp")
				 McpArgs::Wrong("kind", "cbpc or smp");
			 if (!setPhysicsSource)
				 throw McpToolError("Not available.");
			 const std::string error = setPhysicsSource(kind == "smp", path);
			 if (!error.empty())
				 throw McpToolError(error);
			 Changed();
			 McpToolResult result;
			 result.data["cbpcPreset"] = scene.GetCbpcPresetFolder();
			 result.data["smpPreset"] = scene.GetSmpPreset();
			 result.data["softbodyXml"] = scene.GetSoftbodyXml();
			 return result;
		 }});

	Add({"fsmp_settings",
		 "Reads FSMP's settings (configs.json) the simulation uses, or changes some with values. Changing them rebuilds the SMP world.",
		 McpSchema({{"values", McpNumberMap("Key -> value, like {\"solver.numIterations\": 20}. Without it, lists them.")}}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 const auto values = McpArgs::FloatMap(args, "values");
			 for (auto& [key, value] : values) {
				 if (!FindFsmpSetting(key))
					 throw McpToolError("FSMP has no setting '" + key + "'. Call without values to list them.");
				 scene.SetFsmpValue(key, value);
			 }
			 if (!values.empty())
				 Changed();
			 json settings = json::object();
			 for (auto& info : FsmpSettings()) {
				 double value = info.defaultValue;
				 scene.GetFsmpValue(info.key, value);
				 settings[info.key] = {{"value", value}, {"min", info.min}, {"max", info.max}, {"usedByPreview", info.usedByPreview}, {"description", info.description}};
			 }
			 McpToolResult result;
			 result.data["settings"] = settings;
			 return result;
		 }});
}

/* The scene: physics on/off, animation, pose, body, undo */

void BodyPhysicsMcp::AddSceneTools() {
	Add({"physics_control",
		 "Turns the simulations on or off, pauses SMP, resets the simulated bones to the pose, sets the wind.",
		 McpSchema({{"cbpc", McpProp("boolean", "CBPC's bounce on or off.")},
					{"cbpc_collisions", McpProp("boolean", "CBPC's collisions on or off.")},
					{"game_fps", McpProp("integer", "The game's frame rate CBPC steps at, 10 to 240. CBPC moves the nodes once per game frame, so the bounce depends on it.")},
					{"body_mode", McpProp("string", "What bounces the body: cbpc, or smp (its SMP object or SMP body; CBPC is off then).")},
					{"smp", McpProp("boolean", "The SMP simulation on or off.")},
					{"smp_paused", McpProp("boolean", "SMP paused.")},
					{"reset", McpProp("boolean", "Put the simulated bones back on the pose.")},
					{"wind_direction", McpProp("integer", "0 to 7, around the actor.")},
					{"wind_strength", McpProp("integer", "0 to 100 percent.")}}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 if (McpArgs::Has(args, "body_mode")) {
				 const std::string mode = McpArgs::String(args, "body_mode");
				 if (mode != "cbpc" && mode != "smp")
					 McpArgs::Wrong("body_mode", "cbpc or smp");
				 scene.SetBodyMode(mode == "smp" ? BodyMode::Smp : BodyMode::Cbpc);
			 }
			 if (McpArgs::Has(args, "cbpc")) {
				 if (McpArgs::Bool(args, "cbpc", false)) {
					 std::string error;
					 if (!scene.IsCbpcRunning() && !scene.StartCbpc(&error))
						 throw McpToolError("CBPC didn't start: " + error);
				 }
				 else {
					 scene.StopCbpc();
				 }
			 }
			 if (McpArgs::Has(args, "cbpc_collisions"))
				 scene.SetCbpcCollisionsEnabled(McpArgs::Bool(args, "cbpc_collisions", true));
			 if (McpArgs::Has(args, "game_fps")) {
				 const int fps = McpArgs::Int(args, "game_fps", 60);
				 if (fps < 10 || fps > 240)
					 McpArgs::Wrong("game_fps", "10 to 240");
				 scene.SetCbpcGameFps(fps);
			 }
			 if (McpArgs::Has(args, "smp"))
				 scene.SetSmpEnabled(McpArgs::Bool(args, "smp", true));
			 if (McpArgs::Has(args, "smp_paused"))
				 scene.SetSmpPaused(McpArgs::Bool(args, "smp_paused", false));
			 if (McpArgs::Has(args, "wind_direction") || McpArgs::Has(args, "wind_strength"))
				 scene.SetSmpWind(std::clamp(McpArgs::Int(args, "wind_direction", 0), 0, 7), std::clamp(McpArgs::Int(args, "wind_strength", 0), 0, 100));
			 if (McpArgs::Bool(args, "reset", false))
				 scene.ResetPhysics();
			 Changed();
			 McpToolResult result;
			 result.data["bodyMode"] = scene.GetBodyMode() == BodyMode::Smp ? "smp" : "cbpc";
			 result.data["cbpcRunning"] = scene.IsCbpcRunning();
			 result.data["gameFps"] = scene.GetCbpcGameFps();
			 result.data["smpRunning"] = scene.IsSmpRunning();
			 result.data["smpPaused"] = scene.IsSmpPaused();
			 return result;
		 }});

	Add({"animation",
		 "Lists the poses and animations, or picks one, plays or pauses, seeks a frame, sets the speed. Running and walking show the "
		 "bounce; the rest pose is for placing shapes.",
		 McpSchema({{"animation", McpProp("string", "An animation's name, from the list, or none.")},
					{"pose", McpProp("string", "A pose's name, from the list, or rest (the skeleton at rest, arms out). Takes the animation off.")},
					{"playing", McpProp("boolean", "Play or pause.")},
					{"frame", McpProp("integer", "Go to this frame.")},
					{"speed", McpProp("number", "1 is normal.")}}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 const auto animations = scene.GetAnimationNames();
			 const auto poses = scene.GetPoseNames();
			 if (McpArgs::Has(args, "pose")) {
				 // A pose shows once no animation is chosen
				 const std::string name = McpArgs::String(args, "pose");
				 scene.SetAnimation(-1);
				 if (name == "rest") {
					 scene.SetPose(ActorScene::PoseRest);
				 }
				 else {
					 auto it = std::find(poses.begin(), poses.end(), name);
					 if (it == poses.end())
						 throw McpToolError("There's no pose '" + name + "'; \"rest\" is the skeleton at rest.");
					 scene.SetPose(ActorScene::PoseFirst + static_cast<int>(it - poses.begin()));
				 }
			 }
			 if (McpArgs::Has(args, "animation") && McpArgs::String(args, "animation") == "none") {
				 scene.SetAnimation(-1);
			 }
			 else if (McpArgs::Has(args, "animation")) {
				 const std::string name = McpArgs::String(args, "animation");
				 auto it = std::find(animations.begin(), animations.end(), name);
				 if (it == animations.end())
					 throw McpToolError("There's no animation '" + name + "'.");
				 std::string error;
				 if (!scene.SetAnimation(static_cast<int>(it - animations.begin()), &error))
					 throw McpToolError(error);
			 }
			 if (McpArgs::Has(args, "speed"))
				 scene.SetAnimationSpeed(McpArgs::Number(args, "speed"));
			 if (McpArgs::Has(args, "frame"))
				 scene.SeekAnimation(McpArgs::Int(args, "frame", 0));
			 if (McpArgs::Has(args, "playing"))
				 scene.SetAnimationPlaying(McpArgs::Bool(args, "playing", true));
			 view.RefreshPoseControls();
			 view.SyncAnimationControls();
			 Changed();

			 McpToolResult result;
			 result.data["poses"] = poses;
			 result.data["animations"] = animations;
			 const int animation = scene.GetAnimation();
			 result.data["animation"] = animation >= 0 && static_cast<size_t>(animation) < animations.size() ? animations[static_cast<size_t>(animation)] : std::string();
			 result.data["playing"] = scene.IsAnimationPlaying();
			 result.data["frame"] = scene.GetAnimationFrame();
			 result.data["frames"] = scene.GetAnimationFrameCount();
			 return result;
		 }});

	Add({"camera",
		 "Moves the view's camera for good (the user sees it too): reset, turn to a side, zoom in or out, pan.",
		 McpSchema({{"reset", McpProp("boolean", "Back to the start view first.")},
					{"view", McpProp("string", "front, back, left, right, top or bottom.")},
					{"zoom", McpProp("integer", "Steps in (plus) or out (minus), like the mouse wheel; about 5 frames the chest.")},
					{"pan", {{"type", "array"}, {"items", {{"type", "number"}}}, {"description", "[x, y] pixels to move the view by, like a left drag (y plus moves down)."}}}}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 if (McpArgs::Bool(args, "reset", false))
				 view.ResetCamera();
			 if (McpArgs::Has(args, "view") && !view.SetViewPreset(McpArgs::String(args, "view")))
				 McpArgs::Wrong("view", "front, back, left, right, top or bottom");
			 const int zoom = std::clamp(McpArgs::Int(args, "zoom", 0), -50, 50);
			 for (int i = 0; i < std::abs(zoom); i++)
				 view.MouseWheel(zoom > 0 ? 120 : -120);
			 if (const json* pan = McpArgs::Find(args, "pan")) {
				 if (!pan->is_array() || pan->size() != 2)
					 McpArgs::Wrong("pan", "[x, y]");
				 view.LeftDrag((*pan)[0].get<int>(), (*pan)[1].get<int>());
			 }
			 view.Render();
			 McpToolResult result;
			 result.data["ok"] = true;
			 return result;
		 }});

	Add({"actor",
		 "Lists the bodies there are for the actor's sex, or picks one (like GT_Softbody (CBBE) or CBBE 3BBB Body Amazing), and sets the "
		 "weight (0 to 100), which blends the CBPC values of weight 0 and 100.",
		 McpSchema({{"body", McpProp("string", "A body project's name, from the list.")}, {"weight", McpProp("integer", "0 to 100.")}}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 const auto bodies = scene.GetBodyChoices(scene.GetSex());
			 if (McpArgs::Has(args, "body")) {
				 const std::string body = McpArgs::String(args, "body");
				 if (std::find(bodies.begin(), bodies.end(), body) == bodies.end())
					 throw McpToolError("There's no body '" + body + "' for this sex.");
				 if (!scene.LoadBody(body))
					 throw McpToolError("The body couldn't be loaded; the log says why.");
				 if (scene.onBodyChanged)
					 scene.onBodyChanged();
			 }
			 if (McpArgs::Has(args, "weight")) {
				 const int weight = std::clamp(McpArgs::Int(args, "weight", 100), 0, 100);
				 view.SetWeight(weight);
				 scene.SetWeight(weight);
			 }
			 Changed();
			 McpToolResult result;
			 result.data["bodies"] = bodies;
			 result.data["body"] = scene.GetBodySet();
			 result.data["weight"] = scene.GetWeight();
			 result.data["softbodyXml"] = scene.GetSoftbodyXml();
			 return result;
		 }});

	Add({"turn_body",
		 "Turns the whole body to set angles in degrees around X, Y and Z (like lying down or bending over), for the physics to react to "
		 "gravity from another side.",
		 McpSchema({{"x", McpProp("number", "Degrees.")}, {"y", McpProp("number", "Degrees.")}, {"z", McpProp("number", "Degrees.")}}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 const Vector3 now = scene.GetBodyRotation();
			 scene.SetBodyRotation(Vector3(McpArgs::Float(args, "x", now.x), McpArgs::Float(args, "y", now.y), McpArgs::Float(args, "z", now.z)));
			 Changed();
			 McpToolResult result;
			 result.data["rotation"] = Vec(scene.GetBodyRotation());
			 return result;
		 }});

	Add({"genitals",
		 "Lists the genitals there are (BodySlide genital projects, SOS and TNG meshes of the load order) and which is worn, or wears one "
		 "by its id (empty for none).",
		 McpSchema({{"id", McpProp("string", "An id from the list; empty for none.")}}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 if (McpArgs::Has(args, "id")) {
				 if (!scene.SetGenitals(McpArgs::String(args, "id")))
					 throw McpToolError("The genitals couldn't be loaded.");
				 Changed();
			 }
			 json list = json::array();
			 for (auto& choice : scene.GetGenitalChoices())
				 list.push_back({{"id", choice.id}, {"label", choice.label}});
			 McpToolResult result;
			 result.data["worn"] = scene.GetGenitals();
			 result.data["choices"] = list;
			 return result;
		 }});

	Add({"undo",
		 "Undoes (or redoes) the last changes to the CBPC physics, the collision shapes and the SMP values, the user's or the tools'.",
		 McpSchema({{"redo", McpProp("boolean", "Redo instead. Default false.")}, {"steps", McpProp("integer", "How many. Default 1.")}}),
		 {},
		 false,
		 false,
		 [this](const json& args) {
			 const bool redo = McpArgs::Bool(args, "redo", false);
			 const int steps = std::clamp(McpArgs::Int(args, "steps", 1), 1, 50);
			 int done = 0;
			 for (int i = 0; i < steps; i++)
				 if (redo ? scene.Redo() : scene.Undo())
					 done++;
			 Changed();
			 McpToolResult result;
			 result.data["done"] = done;
			 result.data["undo"] = scene.GetUndoLabel();
			 result.data["redo"] = scene.GetRedoLabel();
			 return result;
		 }});
}
