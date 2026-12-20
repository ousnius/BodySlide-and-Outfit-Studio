/*
BodySlide and Outfit Studio
See the included LICENSE file
*/

#pragma once

#include "mcp/McpProtocol.h"
#include "mcp/McpServer.h"
#include "utils/MainThreadDispatcher.h"

#include <chrono>
#include <functional>
#include <memory>
#include <string>

class SceneView;
class wxEvtHandler;

namespace BodyPhysics {
class ActorScene;
}

// BodyPhysics' MCP server: lets an agent (Claude) read and change the physics while the user watches the view. The
// tools change what's loaded in memory, like the sliders do, and never save; the user saves from the File menu.
class BodyPhysicsMcp {
public:
	static constexpr int DefaultPort = 47824;

	BodyPhysicsMcp(BodyPhysics::ActorScene& scene, SceneView& view, wxEvtHandler& mainThread);
	~BodyPhysicsMcp();

	bool Start(int port, std::string& outError);
	void Stop();
	bool IsRunning() const { return server.IsRunning(); }
	std::string GetUrl() const { return server.GetUrl(); }

	// Called after a tool changed something, for the window's pages to show it
	std::function<void()> onChanged;
	// Sets where the CBPC or SMP physics comes from (an empty path for the load order); returns an error, empty if fine
	std::function<std::string(bool smp, const std::string& path)> setPhysicsSource;

private:
	BodyPhysics::ActorScene& scene;
	SceneView& view;
	McpToolRegistry registry;
	McpProtocol protocol;
	McpServer server;
	MainThreadDispatcher dispatcher;
	std::shared_ptr<bool> stopping = std::make_shared<bool>(false);

	using Handler = std::function<McpToolResult(const nlohmann::json& args)>;
	// Registers a tool whose handler runs on the main thread
	void Add(McpTool tool, std::chrono::milliseconds timeout = std::chrono::seconds(30));
	void Changed();

	void AddStatusTools();
	void AddCbpcTools();
	void AddCollisionTools();
	void AddSmpTools();
	void AddSceneTools();
	// Reading the simulation while it runs, and changing many SMP values at once (BodyPhysicsMcpMotion.cpp)
	void AddMotionTools();
};
