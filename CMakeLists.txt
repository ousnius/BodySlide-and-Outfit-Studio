cmake_minimum_required(VERSION 3.16)

project(BSOS LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC AND NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
	set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

option(BSOS_ENABLE_FBXSDK "Build Outfit Studio with Autodesk FBX SDK support when available" ON)
option(BSOS_ENABLE_BULLET "Build with Bullet physics preview support when available" ON)
option(BSOS_ENABLE_OPENEXR "Build with HDRi environment support when available" ON)
option(BSOS_BUILD_TESTS "Build Catch2-based tests" OFF)
set(BSOS_FBXSDK_ROOT "" CACHE PATH "Root directory of the Autodesk FBX SDK")
set(fbxsdk_dir "" CACHE PATH "Compatibility alias for BSOS_FBXSDK_ROOT")

if(WIN32 AND DEFINED wxWidgets_ROOT_DIR AND wxWidgets_ROOT_DIR
		AND (NOT DEFINED wxWidgets_LIB_DIR OR wxWidgets_LIB_DIR STREQUAL "" OR wxWidgets_LIB_DIR MATCHES "-NOTFOUND$"))
	if(CMAKE_SIZEOF_VOID_P EQUAL 8)
		set(wxWidgets_LIB_DIR "${wxWidgets_ROOT_DIR}/lib/vc_x64_lib" CACHE PATH "wxWidgets library directory" FORCE)
	else()
		set(wxWidgets_LIB_DIR "${wxWidgets_ROOT_DIR}/lib/vc_lib" CACHE PATH "wxWidgets library directory" FORCE)
	endif()
endif()

set(BSOS_WX_COMPONENTS gl core base net xml xrc adv qa html propgrid)
find_package(wxWidgets CONFIG QUIET COMPONENTS ${BSOS_WX_COMPONENTS})
if(wxWidgets_FOUND AND TARGET wx::base)
	set(BSOS_WX_LIBRARIES
		wx::gl
		wx::core
		wx::base
		wx::net
		wx::xml
		wx::xrc
		wx::adv
		wx::qa
		wx::html
		wx::propgrid
	)
else()
	find_package(wxWidgets REQUIRED COMPONENTS ${BSOS_WX_COMPONENTS})
	include(${wxWidgets_USE_FILE})
	set(BSOS_WX_LIBRARIES ${wxWidgets_LIBRARIES})
endif()

find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)
if(UNIX AND NOT APPLE)
	find_package(GLEW REQUIRED)
endif()

set(BSOS_OPENGL_LIBRARIES)
if(TARGET OpenGL::GL)
	list(APPEND BSOS_OPENGL_LIBRARIES OpenGL::GL)
else()
	list(APPEND BSOS_OPENGL_LIBRARIES ${OPENGL_LIBRARIES})
endif()
if(OPENGL_GLU_FOUND AND TARGET OpenGL::GLU)
	list(APPEND BSOS_OPENGL_LIBRARIES OpenGL::GLU)
elseif(OPENGL_GLU_FOUND AND OPENGL_glu_LIBRARY)
	list(APPEND BSOS_OPENGL_LIBRARIES ${OPENGL_glu_LIBRARY})
endif()

set(BSOS_GLEW_LIBRARY)
if(UNIX AND NOT APPLE)
	if(TARGET GLEW::GLEW)
		set(BSOS_GLEW_LIBRARY GLEW::GLEW)
	else()
		set(BSOS_GLEW_LIBRARY ${GLEW_LIBRARIES})
	endif()
endif()

set(BSOS_FBXSDK_HINTS)
foreach(candidate IN ITEMS
		"${BSOS_FBXSDK_ROOT}"
		"${fbxsdk_dir}"
		"$ENV{FBXSDK_ROOT}"
		"$ENV{FBX_SDK_ROOT}"
		"${CMAKE_CURRENT_LIST_DIR}/../fbxsdk")
	if(candidate)
		list(APPEND BSOS_FBXSDK_HINTS "${candidate}")
	endif()
endforeach()

foreach(parent_dir IN ITEMS
		"${CMAKE_CURRENT_LIST_DIR}/../FBX SDK"
		"$ENV{ProgramFiles}/Autodesk/FBX/FBX SDK"
		"$ENV{ProgramW6432}/Autodesk/FBX/FBX SDK")
	if(parent_dir)
		file(GLOB BSOS_FBXSDK_VERSION_DIRS LIST_DIRECTORIES true "${parent_dir}/*")
		foreach(candidate IN LISTS BSOS_FBXSDK_VERSION_DIRS)
			if(IS_DIRECTORY "${candidate}")
				list(APPEND BSOS_FBXSDK_HINTS "${candidate}")
			endif()
		endforeach()
	endif()
endforeach()
list(REMOVE_DUPLICATES BSOS_FBXSDK_HINTS)

set(BSOS_FBXSDK_LIBRARY_SUFFIXES_RELEASE
	lib/gcc/x64/release
	lib/vs2022/x64/release
	lib/vs2019/x64/release
	lib/vs2017/x64/release
	lib/x64/release
	lib/x64
	lib
)

set(BSOS_FBXSDK_LIBRARY_SUFFIXES_DEBUG
	lib/gcc/x64/debug
	lib/vs2022/x64/debug
	lib/vs2019/x64/debug
	lib/vs2017/x64/debug
	lib/x64/debug
	lib/x64
	lib
)

if(CMAKE_SIZEOF_VOID_P EQUAL 4)
	list(APPEND BSOS_FBXSDK_LIBRARY_SUFFIXES_RELEASE
		lib/vs2022/x86/release
		lib/vs2019/x86/release
		lib/vs2017/x86/release
		lib/x86/release
		lib/x86
		lib/vc_lib
	)
	list(APPEND BSOS_FBXSDK_LIBRARY_SUFFIXES_DEBUG
		lib/vs2022/x86/debug
		lib/vs2019/x86/debug
		lib/vs2017/x86/debug
		lib/x86/debug
		lib/x86
		lib/vc_lib
	)
endif()

set(BSOS_HAVE_FBXSDK OFF)
if(BSOS_ENABLE_FBXSDK AND CMAKE_SIZEOF_VOID_P EQUAL 8)
	find_path(FBXSDK_INCLUDE_DIR
		NAMES fbxsdk.h
		HINTS ${BSOS_FBXSDK_HINTS}
		PATH_SUFFIXES include
	)
	find_library(FBXSDK_LIBRARY_RELEASE
		NAMES libfbxsdk-mt fbxsdk libfbxsdk
		HINTS ${BSOS_FBXSDK_HINTS}
		PATH_SUFFIXES ${BSOS_FBXSDK_LIBRARY_SUFFIXES_RELEASE}
	)
	find_library(FBXSDK_LIBRARY_DEBUG
		NAMES libfbxsdk-mtd libfbxsdk-mt fbxsdk libfbxsdk
		HINTS ${BSOS_FBXSDK_HINTS}
		PATH_SUFFIXES ${BSOS_FBXSDK_LIBRARY_SUFFIXES_DEBUG}
	)

	if(FBXSDK_INCLUDE_DIR AND (FBXSDK_LIBRARY_RELEASE OR FBXSDK_LIBRARY_DEBUG))
		set(BSOS_HAVE_FBXSDK ON)
		add_library(FBXSDK::FBXSDK UNKNOWN IMPORTED)
		set_target_properties(FBXSDK::FBXSDK PROPERTIES
			INTERFACE_INCLUDE_DIRECTORIES "${FBXSDK_INCLUDE_DIR}"
		)

		if(FBXSDK_LIBRARY_DEBUG)
			set_property(TARGET FBXSDK::FBXSDK APPEND PROPERTY IMPORTED_CONFIGURATIONS DEBUG)
			set_target_properties(FBXSDK::FBXSDK PROPERTIES IMPORTED_LOCATION_DEBUG "${FBXSDK_LIBRARY_DEBUG}")
		endif()
		if(FBXSDK_LIBRARY_RELEASE)
			foreach(config IN ITEMS RELEASE RELWITHDEBINFO MINSIZEREL)
				set_property(TARGET FBXSDK::FBXSDK APPEND PROPERTY IMPORTED_CONFIGURATIONS ${config})
				set_target_properties(FBXSDK::FBXSDK PROPERTIES IMPORTED_LOCATION_${config} "${FBXSDK_LIBRARY_RELEASE}")
			endforeach()
		endif()
		if(NOT FBXSDK_LIBRARY_RELEASE)
			set_target_properties(FBXSDK::FBXSDK PROPERTIES IMPORTED_LOCATION "${FBXSDK_LIBRARY_DEBUG}")
		elseif(NOT FBXSDK_LIBRARY_DEBUG)
			set_target_properties(FBXSDK::FBXSDK PROPERTIES IMPORTED_LOCATION "${FBXSDK_LIBRARY_RELEASE}")
		endif()
	endif()
endif()

if(BSOS_HAVE_FBXSDK)
	find_library(FBXSDK_XML2_LIBRARY_RELEASE
		NAMES libxml2-mt xml2 libxml2
		HINTS ${BSOS_FBXSDK_HINTS}
		PATH_SUFFIXES ${BSOS_FBXSDK_LIBRARY_SUFFIXES_RELEASE}
	)
	find_library(FBXSDK_XML2_LIBRARY_DEBUG
		NAMES libxml2-mtd libxml2-mt xml2 libxml2
		HINTS ${BSOS_FBXSDK_HINTS}
		PATH_SUFFIXES ${BSOS_FBXSDK_LIBRARY_SUFFIXES_DEBUG}
	)
	find_library(FBXSDK_ZLIB_LIBRARY_RELEASE
		NAMES zlib-mt zlib z
		HINTS ${BSOS_FBXSDK_HINTS}
		PATH_SUFFIXES ${BSOS_FBXSDK_LIBRARY_SUFFIXES_RELEASE}
	)
	find_library(FBXSDK_ZLIB_LIBRARY_DEBUG
		NAMES zlib-mtd zlib-mt zlib z
		HINTS ${BSOS_FBXSDK_HINTS}
		PATH_SUFFIXES ${BSOS_FBXSDK_LIBRARY_SUFFIXES_DEBUG}
	)
	find_package(LibXml2 QUIET)
	find_package(ZLIB QUIET)
	message(STATUS "FBX SDK found: ${FBXSDK_INCLUDE_DIR}")
elseif(BSOS_ENABLE_FBXSDK AND NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
	message(STATUS "FBX SDK support is disabled for 32-bit builds")
elseif(BSOS_ENABLE_FBXSDK)
	message(STATUS "FBX SDK not found; Outfit Studio will build without FBX support")
else()
	message(STATUS "FBX SDK support disabled")
endif()

set(BSOS_HAVE_BULLET OFF)
if(BSOS_ENABLE_BULLET)
	# vcpkg and modern Bullet installs provide a config package; classic
	# installs (e.g. libbullet-dev) are covered by CMake's FindBullet module.
	# A Bullet source build installed beside the repository (like the
	# wxWidgets/FBX SDK convention the vcxproj files use) is found without
	# any configuration.
	find_package(Bullet CONFIG QUIET HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../bullet3/install")
	if(NOT BULLET_FOUND)
		find_package(Bullet QUIET)
	endif()

	if(BULLET_FOUND)
		set(BSOS_HAVE_BULLET ON)
		# BULLET_INCLUDE_DIRS may be relative to BULLET_ROOT_DIR depending on
		# how the package was built; normalize to absolute paths.
		set(BSOS_BULLET_INCLUDE_DIRS)
		foreach(bullet_include_dir IN LISTS BULLET_INCLUDE_DIRS)
			if(NOT IS_ABSOLUTE "${bullet_include_dir}" AND DEFINED BULLET_ROOT_DIR)
				set(bullet_include_dir "${BULLET_ROOT_DIR}/${bullet_include_dir}")
			endif()
			list(APPEND BSOS_BULLET_INCLUDE_DIRS "${bullet_include_dir}")
		endforeach()
		message(STATUS "Bullet found: ${BSOS_BULLET_INCLUDE_DIRS}")
	else()
		message(STATUS "Bullet not found; building without physics preview support")
	endif()
else()
	message(STATUS "Bullet physics preview support disabled")
endif()

set(BSOS_HAVE_OPENEXR OFF)
if(BSOS_ENABLE_OPENEXR)
	# OpenEXR 3 ships a config package on every platform that matters here
	# (vcpkg, and libopenexr-dev on Debian and Ubuntu). Imath comes with it and
	# is looked up first because the OpenEXR config package depends on it. A
	# source build installed beside the repository is found without any
	# configuration, the same way Bullet is.
	set(BSOS_OPENEXR_HINTS
		"${CMAKE_CURRENT_SOURCE_DIR}/../openexr/install"
		"${CMAKE_CURRENT_SOURCE_DIR}/../Imath/install"
	)
	find_package(Imath CONFIG QUIET HINTS ${BSOS_OPENEXR_HINTS})
	find_package(OpenEXR CONFIG QUIET HINTS ${BSOS_OPENEXR_HINTS})

	# Only the C core is linked, never the C++ Imf library. The FBX SDK carries
	# its own static copy of Iex, which the C++ one also defines, and the two
	# cannot go into the same executable. The core also needs no Imath.
	if(TARGET OpenEXR::OpenEXRCore)
		set(BSOS_HAVE_OPENEXR ON)
		message(STATUS "OpenEXR found: HDRi environments enabled")
	else()
		message(STATUS "OpenEXR not found; building without HDRi environment support")
	endif()
else()
	message(STATUS "HDRi environment support disabled")
endif()

set(BSOS_COMMON_INCLUDE_DIRS
	${CMAKE_CURRENT_SOURCE_DIR}/lib
	${CMAKE_CURRENT_SOURCE_DIR}/lib/gli
	${CMAKE_CURRENT_SOURCE_DIR}/lib/fkYAML/include
	${CMAKE_CURRENT_SOURCE_DIR}/lib/nlohmannjson/include
	${CMAKE_CURRENT_SOURCE_DIR}/lib/nifly/include
	${CMAKE_CURRENT_SOURCE_DIR}/lib/TinyXML-2
	${CMAKE_CURRENT_SOURCE_DIR}/lib/cpp-httplib
	${CMAKE_CURRENT_SOURCE_DIR}/src
)

set(BSOS_PLATFORM_DEFINITIONS GLM_FORCE_SILENT_WARNINGS)
if(WIN32)
	list(APPEND BSOS_PLATFORM_DEFINITIONS _WINDOWS _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX)
	if(CMAKE_SIZEOF_VOID_P EQUAL 8)
		list(APPEND BSOS_PLATFORM_DEFINITIONS WIN64)
	else()
		list(APPEND BSOS_PLATFORM_DEFINITIONS WIN32)
	endif()
endif()

# Settings every target shares: include folders, definitions, warnings and wxWidgets.
add_library(bsos_options INTERFACE)
target_include_directories(bsos_options INTERFACE ${BSOS_COMMON_INCLUDE_DIRS})
# Third-party headers nifly bundles (half.hpp, Miniball.hpp), whose warnings aren't ours: newer MSVC flags the
# discarded std::frexp result of half.hpp in every file that includes it
target_include_directories(bsos_options SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/lib/nifly/external)
if(NOT TARGET OpenGL::GL AND OPENGL_INCLUDE_DIR)
	target_include_directories(bsos_options SYSTEM INTERFACE ${OPENGL_INCLUDE_DIR})
endif()
if(UNIX AND NOT APPLE AND NOT TARGET GLEW::GLEW AND GLEW_INCLUDE_DIRS)
	target_include_directories(bsos_options SYSTEM INTERFACE ${GLEW_INCLUDE_DIRS})
endif()
target_compile_definitions(bsos_options INTERFACE ${BSOS_PLATFORM_DEFINITIONS})
target_link_libraries(bsos_options INTERFACE ${BSOS_WX_LIBRARIES} Threads::Threads)
if(WIN32)
	# dbghelp: stack traces in crash reports. winmm: timeBeginPeriod, needed to pace
	# animation playback above the default ~15.6 ms system clock tick.
	target_link_libraries(bsos_options INTERFACE dbghelp winmm)
endif()
if(MSVC)
	target_compile_options(bsos_options INTERFACE /W4 /bigobj /wd26812)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(bsos_options INTERFACE -Wall)
endif()

function(bsos_link_config_libraries target debug_library release_library)
	if(debug_library AND release_library)
		target_link_libraries(${target} PUBLIC
			$<$<CONFIG:Debug>:${debug_library}>
			$<$<NOT:$<CONFIG:Debug>>:${release_library}>
		)
	elseif(debug_library)
		target_link_libraries(${target} PUBLIC ${debug_library})
	elseif(release_library)
		target_link_libraries(${target} PUBLIC ${release_library})
	endif()
endfunction()

# The libraries below are layered: each one may only use the ones it links.
#   bsos_vendor   third-party code in lib/, except SOIL2
#   bsos_core     src/utils, src/files and src/components: no GL, no windows
#   bsos_render   src/render, OpenGL drawing, and the SOIL2 texture loader, which calls OpenGL
#   bsos_physics  src/physics, the Bullet based physics preview, drawn through bsos_render
#   bsos_ui       src/ui, dialogs and widgets both applications use
#   bsos_fbx      the FBX SDK wrapper, only for Outfit Studio
#   bsos_project  src/project, the Outfit Studio project, its operations and automation without the window
#   bsos_mcp      src/mcp, the MCP server and its tools, which work on an IStudioSession
# Each source file is compiled once and shared by the applications and the tests.

add_library(bsos_vendor STATIC
	lib/FSEngine/FSBSA.cpp
	lib/FSEngine/FSEngine.cpp
	lib/FSEngine/FSManager.cpp
	lib/gli/glm/detail/glm.cpp
	lib/LZ4F/lz4.c
	lib/LZ4F/lz4file.c
	lib/LZ4F/lz4frame.c
	lib/LZ4F/lz4hc.c
	lib/LZ4F/xxhash.c
	lib/nifly/src/Animation.cpp
	lib/nifly/src/BasicTypes.cpp
	lib/nifly/src/bhk.cpp
	lib/nifly/src/ExtraData.cpp
	lib/nifly/src/Factory.cpp
	lib/nifly/src/Geometry.cpp
	lib/nifly/src/NifFile.cpp
	lib/nifly/src/NifUtil.cpp
	lib/nifly/src/Nodes.cpp
	lib/nifly/src/Object3d.cpp
	lib/nifly/src/Objects.cpp
	lib/nifly/src/Particles.cpp
	lib/nifly/src/Shaders.cpp
	lib/nifly/src/Skin.cpp
	lib/TinyXML-2/tinyxml2.cpp
)
target_link_libraries(bsos_vendor PUBLIC bsos_options)

add_library(bsos_core STATIC
	src/utils/AABBTree.cpp
	src/utils/ConfigurationManager.cpp
	src/utils/GameUtil.cpp
	src/utils/Log.cpp
	src/utils/MainThreadDispatcher.cpp
	src/utils/PlatformUtil.cpp
	src/utils/ProjectUtil.cpp
	src/utils/StackTrace.cpp
	src/utils/StringStuff.cpp
	src/utils/WxBuildConfigCheck.cpp
	src/files/CBPCollisionFile.cpp
	src/files/EXRImage.cpp
	src/files/GameDataStream.cpp
	src/files/HkxFile.cpp
	src/files/MaskFile.cpp
	src/files/MaterialFile.cpp
	src/files/ObjFile.cpp
	src/files/PhysicsXmlFile.cpp
	src/files/SFLayeredMaterial.cpp
	src/files/SFMaterialDatabase.cpp
	src/files/SFMaterialFile.cpp
	src/files/SFMaterialGraph.cpp
	src/files/SFMaterialResolver.cpp
	src/files/SFMorphFile.cpp
	src/files/SFResourceHash.cpp
	src/files/TriFile.cpp
	src/files/wxDDSImage.cpp
	src/components/AddOnSliders.cpp
	src/components/Anim.cpp
	src/components/ArchiveIndex.cpp
	src/components/Automation.cpp
	src/components/AutomationJson.cpp
	src/components/Automorph.cpp
	src/components/CBPCPhysics.cpp
	src/components/BuildSelection.cpp
	src/components/ClippingFixer.cpp
	src/components/ClothData.cpp
	src/components/DiffData.cpp
	src/components/MaskOps.cpp
	src/components/MaskTransfer.cpp
	src/components/Mesh.cpp
	src/components/MeshAnalysis.cpp
	src/components/MeshDeform.cpp
	src/components/MeshRefine.cpp
	src/components/NormalGenLayers.cpp
	src/components/PhysicsChains.cpp
	src/components/PoseData.cpp
	src/components/PoseDataHkx.cpp
	src/components/PoseDataJson.cpp
	src/components/PoseDataYaml.cpp
	src/components/PoseFit.cpp
	src/components/PoseMath.cpp
	src/components/RefTemplates.cpp
	src/components/SliderCategories.cpp
	src/components/SliderData.cpp
	src/components/SliderGroup.cpp
	src/components/SliderManager.cpp
	src/components/SliderPresets.cpp
	src/components/SliderSet.cpp
	src/components/SliderSetIndex.cpp
	src/components/SliderSetInheritance.cpp
	src/components/SurfaceFit.cpp
	src/components/TextureConvert.cpp
	src/components/TweakBrush.cpp
	src/components/UndoHistory.cpp
	src/components/WeightNorm.cpp
)
target_link_libraries(bsos_core PUBLIC bsos_vendor)
if(BSOS_HAVE_OPENEXR)
	target_compile_definitions(bsos_core PUBLIC USE_OPENEXR)
	target_link_libraries(bsos_core PUBLIC OpenEXR::OpenEXRCore)
endif()

add_library(bsos_render STATIC
	lib/SOIL2/wfETC.c
	lib/SOIL2/image_DXT.c
	lib/SOIL2/image_array.c
	lib/SOIL2/image_helper.c
	lib/SOIL2/SOIL2.c
	src/render/GLCanvas.cpp
	src/render/GLDialog.cpp
	src/render/GLExtensions.cpp
	src/render/GLHDRiEnvironment.cpp
	src/render/GLMaterial.cpp
	src/render/GLOffscreenBuffer.cpp
	src/render/GLShader.cpp
	src/render/GLSurface.cpp
	src/render/MeshBuffers.cpp
	src/render/ResourceLoader.cpp
)
target_link_libraries(bsos_render PUBLIC bsos_core ${BSOS_OPENGL_LIBRARIES} ${BSOS_GLEW_LIBRARY})

# Physics preview sources compile to empty translation units unless USE_BULLET
# is defined (same convention as FBXWrangler.cpp with USE_FBXSDK), so builds
# without Bullet stay valid.
set(BSOS_PHYSICS_SOURCES
	src/physics/Controller.cpp
	src/physics/DebugDraw.cpp
	src/physics/SystemBuilder.cpp
	src/physics/hdt/XmlReader.cpp
	src/physics/hdt/hdtBoneScaleConstraint.cpp
	src/physics/hdt/hdtCollider.cpp
	src/physics/hdt/hdtConeTwistConstraint.cpp
	src/physics/hdt/hdtDispatcher.cpp
	src/physics/hdt/hdtGeneric6DofConstraint.cpp
	src/physics/hdt/hdtSkinnedMeshAlgorithm.cpp
	src/physics/hdt/hdtSkinnedMeshBody.cpp
	src/physics/hdt/hdtSkinnedMeshBone.cpp
	src/physics/hdt/hdtSkinnedMeshShape.cpp
	src/physics/hdt/hdtSkinnedMeshSystem.cpp
	src/physics/hdt/hdtSkinnedMeshWorld.cpp
	src/physics/hdt/hdtStiffSpringConstraint.cpp
	src/physics/hdt/hdtVertex.cpp
)
add_library(bsos_physics STATIC ${BSOS_PHYSICS_SOURCES})
target_link_libraries(bsos_physics PUBLIC bsos_render)

add_library(bsos_ui STATIC
	src/ui/GroupManager.cpp
	src/ui/PresetSaveDialog.cpp
	src/ui/SettingsDialogShared.cpp
	src/ui/AppSetup.cpp
	src/ui/wxFavoriteChoice.cpp
	src/ui/wxSliderPanel.cpp
	src/ui/wxStateButton.cpp
	src/ui/JoystickSlider.cpp
)
target_link_libraries(bsos_ui PUBLIC bsos_core)

# Built even without the FBX SDK, then FBXWrangler.cpp compiles to nothing.
add_library(bsos_fbx STATIC
	src/files/FBXWrangler.cpp
)
target_link_libraries(bsos_fbx PUBLIC bsos_core)

add_library(bsos_project STATIC
	src/project/AutomationRunner.cpp
	src/project/AutomationRunnerBones.cpp
	src/project/AutomationRunnerMasks.cpp
	src/project/AutomationRunnerProject.cpp
	src/project/AutomationRunnerProperties.cpp
	src/project/AutomationRunnerShapes.cpp
	src/project/AutomationRunnerSliders.cpp
	src/project/BrushStrokeController.cpp
	src/project/GameImport.cpp
	src/project/ProjectPacker.cpp
	src/project/OutfitProject.cpp
	src/project/OutfitProjectSymmetry.cpp
	src/project/OutfitProjectSliders.cpp
	src/project/OutfitProjectSave.cpp
	src/project/OutfitProjectReference.cpp
	src/project/OutfitProjectMorphFiles.cpp
	src/project/OutfitProjectMeshEdit.cpp
	src/project/OutfitProjectIO.cpp
	src/project/OutfitProjectConform.cpp
	src/project/OutfitProjectBones.cpp
	src/project/ProjectNifHelpers.cpp
	src/project/ProjectHost.cpp
	src/project/ProjectOperations.cpp
)
target_link_libraries(bsos_project PUBLIC bsos_core bsos_fbx)

add_library(bsos_mcp STATIC
	src/mcp/McpProtocol.cpp
	src/mcp/McpServer.cpp
	src/mcp/McpSnapshots.cpp
	src/mcp/McpToolsAnalysis.cpp
	src/mcp/McpToolsArchives.cpp
	src/mcp/McpToolsAutomation.cpp
	src/mcp/McpToolsBones.cpp
	src/mcp/McpToolsEdit.cpp
	src/mcp/McpToolsFitting.cpp
	src/mcp/McpToolsGames.cpp
	src/mcp/McpToolsGuides.cpp
	src/mcp/McpToolsMeasure.cpp
	src/mcp/McpToolsPhysics.cpp
	src/mcp/McpToolsProject.cpp
	src/mcp/McpToolsQuality.cpp
	src/mcp/McpToolsShapes.cpp
	src/mcp/McpToolsSliderFiles.cpp
	src/mcp/McpToolsSliders.cpp
	src/mcp/McpToolsTextures.cpp
	src/mcp/McpToolsView.cpp
	src/mcp/OutfitStudioMcp.cpp
)
target_link_libraries(bsos_mcp PUBLIC bsos_project bsos_render bsos_physics)

set(BSOS_OUTFIT_STUDIO_SOURCES
	src/outfitstudio/DropTargets.cpp
	src/outfitstudio/OutfitStudioSession.cpp
	src/outfitstudio/AnimationPlayer.cpp
	src/outfitstudio/FrameBones.cpp
	src/outfitstudio/FrameConform.cpp
	src/outfitstudio/FrameHelpers.cpp
	src/outfitstudio/FrameImportExport.cpp
	src/outfitstudio/FrameMasks.cpp
	src/outfitstudio/FramePack.cpp
	src/outfitstudio/PhysicsPreview.cpp
	src/outfitstudio/PosePanel.cpp
	src/outfitstudio/FrameProjectFile.cpp
	src/outfitstudio/SegmentPartitionEditor.cpp
	src/outfitstudio/FrameShapeOps.cpp
	src/outfitstudio/FrameShapes.cpp
	src/outfitstudio/FrameSliderFiles.cpp
	src/outfitstudio/FrameSliders.cpp
	src/outfitstudio/FrameTools.cpp
	src/outfitstudio/FrameView.cpp
	src/outfitstudio/GLPanel.cpp
	src/outfitstudio/GLPanelInput.cpp
	src/outfitstudio/GLPanelMasks.cpp
	src/outfitstudio/GLPanelOverlays.cpp
	src/outfitstudio/GLPanelTools.cpp
	src/outfitstudio/GLPanelTransform.cpp
	src/outfitstudio/GLPanelUndo.cpp
	src/outfitstudio/OutfitStudioApp.cpp
	src/outfitstudio/OutfitStudioFrame.cpp
	src/outfitstudio/OutfitStudioProjectHost.cpp
	src/ui/outfitstudio/AddProjectDialog.cpp
	src/ui/outfitstudio/ArchiveBrowser.cpp
	src/ui/outfitstudio/AutomationDialog.cpp
	src/ui/outfitstudio/BadBonesDialog.cpp
	src/ui/outfitstudio/ConvertBodyReferenceDialog.cpp
	src/ui/outfitstudio/EditUV.cpp
	src/ui/outfitstudio/FBXImportDialog.cpp
	src/ui/outfitstudio/ObjImportDialog.cpp
	src/ui/outfitstudio/ShapeProperties.cpp
	src/ui/outfitstudio/SliderDataDialog.cpp
	src/ui/outfitstudio/SliderDataImportDialog.cpp
	src/ui/outfitstudio/WeightCopyDialog.cpp
	src/ui/outfitstudio/wxBrushSettingsPopup.cpp
)

set(BSOS_BODYSLIDE_SOURCES
	src/bodyslide/BodySlideApp.cpp
	src/bodyslide/BodySlideFrameSliders.cpp
	src/bodyslide/BodySlideFramePreview.cpp
	src/bodyslide/BodySlideFrameOutfits.cpp
	src/bodyslide/BodySlideFrameBuild.cpp
	src/bodyslide/BodySlideFrame.cpp
	src/bodyslide/BodySlideAppSliders.cpp
	src/bodyslide/BodySlideAppPreviewMotion.cpp
	src/bodyslide/BodySlideAppPreviewCollision.cpp
	src/bodyslide/BodySlideAppPreview.cpp
	src/bodyslide/BodySlideAppPresets.cpp
	src/bodyslide/BodySlideAppOutfits.cpp
	src/bodyslide/BodySlideAppMorphFiles.cpp
	src/bodyslide/BodySlideAppGroups.cpp
	src/bodyslide/BodySlideAppBuildRecords.cpp
	src/bodyslide/BodySlideAppBuild.cpp
	src/bodyslide/SliderDisplay.cpp
	src/bodyslide/PreviewWindow.cpp
	src/ui/bodyslide/CBPCCollisionEditor.cpp
	src/ui/bodyslide/NormalsGenDialog.cpp
	src/ui/bodyslide/PreviewPanel.cpp
	src/ui/bodyslide/wxNormalsGenDlg.cpp
)

if(WIN32)
	list(APPEND BSOS_OUTFIT_STUDIO_SOURCES OutfitStudio.rc)
	list(APPEND BSOS_BODYSLIDE_SOURCES BodySlide.rc)
endif()

# BodyPhysics: previews a body with its head and hair and tunes its physics. It reads BodySlide's projects, presets and
# settings and is installed next to it.
set(BSOS_BODYPHYSICS_SOURCES
	src/bodyphysics/BodyPhysicsApp.cpp
	src/bodyphysics/BodyPhysicsFrame.cpp
	src/bodyphysics/ActorScene.cpp
	src/bodyphysics/ActorSceneEdit.cpp
	src/bodyphysics/ActorSceneMix.cpp
	src/bodyphysics/ActorScenePose.cpp
	src/bodyphysics/FsmpConfig.cpp
	src/bodyphysics/SaveDialog.cpp
	src/bodyphysics/ActorSceneSource.cpp
	src/bodyphysics/PhysicsSourceDialog.cpp
	src/bodyphysics/LibraryDialog.cpp
	src/bodyphysics/GenitalPanel.cpp
	src/bodyphysics/SoftbodyPanel.cpp
	src/bodyphysics/ActorSceneRegions.cpp
	src/bodyphysics/BodyPhysicsMcp.cpp
	src/bodyphysics/BodyPhysicsMcpMotion.cpp
	src/bodyphysics/FsmpPanel.cpp
	src/bodyphysics/IntroDialog.cpp
	src/bodyphysics/SmpXmlEdit.cpp
	src/bodyphysics/Descriptions.cpp
	src/bodyphysics/ActorPanel.cpp
	src/bodyphysics/CbpcPanel.cpp
	src/bodyphysics/OutfitPanel.cpp
	src/bodyphysics/SmpPanel.cpp
	src/bodyphysics/SceneView.cpp
	src/bodyphysics/ValueRanges.cpp
	src/bodyphysics/RangeSliders.cpp
	src/bodyphysics/TrackSlider.cpp
)
if(WIN32)
	list(APPEND BSOS_BODYPHYSICS_SOURCES BodyPhysics.rc)
endif()

add_executable(OutfitStudio ${BSOS_OUTFIT_STUDIO_SOURCES})
target_link_libraries(OutfitStudio PRIVATE bsos_project bsos_mcp bsos_ui bsos_render bsos_physics)

add_executable(BodySlide ${BSOS_BODYSLIDE_SOURCES})
target_link_libraries(BodySlide PRIVATE bsos_ui bsos_render bsos_physics)

add_executable(BodyPhysics ${BSOS_BODYPHYSICS_SOURCES})
target_link_libraries(BodyPhysics PRIVATE bsos_mcp bsos_ui bsos_render bsos_physics)

if(BSOS_BUILD_TESTS)
	find_package(Catch2 3 REQUIRED)
	foreach(catch2_target IN ITEMS Catch2::Catch2 Catch2::Catch2WithMain)
		if(TARGET ${catch2_target})
			set_property(TARGET ${catch2_target} PROPERTY MAP_IMPORTED_CONFIG_RELWITHDEBINFO RelWithDebInfo Release None NOCONFIG "")
		endif()
	endforeach()
	include(Catch)
	include(CTest)
	enable_testing()

	# The tests link the same libraries as the applications, so Catch2 has to be built
	# with the same MSVC runtime library (static by default, see CMAKE_MSVC_RUNTIME_LIBRARY).
	add_executable(BSOSTests
		tests/AddOnSlidersTest.cpp
		tests/AnimTest.cpp
		tests/CameraTest.cpp
		tests/ClothDataTest.cpp
		tests/ArchiveIndexTest.cpp
		tests/AutomationJsonTest.cpp
		tests/ArchiveTest.cpp
		tests/BuildSelectionTest.cpp
		tests/CBPCollisionFileTest.cpp
		tests/CBPCPhysicsTest.cpp
		tests/BodyPhysicsEditTest.cpp
		tests/FsmpConfigTest.cpp
		src/bodyphysics/FsmpConfig.cpp
		src/bodyphysics/SmpXmlEdit.cpp
		tests/HkxFileTest.cpp
		tests/MaterialFileTest.cpp
		tests/MainThreadDispatcherTest.cpp
		tests/MaskTransferTest.cpp
		tests/McpProtocolTest.cpp
		tests/MeshAnalysisTest.cpp
		tests/MeshDeformTest.cpp
		tests/MeshRefineTest.cpp
		tests/OutfitProjectTest.cpp
		tests/PhysicsChainsTest.cpp
		tests/PhysicsXmlFileTest.cpp
		tests/PoseDataJsonTest.cpp
		tests/PoseFitTest.cpp
		tests/PoseMathTest.cpp
		tests/ProjectUtilTest.cpp
		tests/GameUtilTest.cpp
		tests/ProjectPackerTest.cpp
		tests/SFMaterialDatabaseTest.cpp
		tests/SFLayeredMaterialTest.cpp
		tests/SFMaterialFileTest.cpp
		tests/SFMorphFileTest.cpp
		tests/SFResourceHashTest.cpp
		tests/SliderSetTest.cpp
		tests/StarfieldDataTest.cpp
		tests/StarfieldSpaceTest.cpp
		tests/StudioSessionTest.cpp
		tests/SurfaceFitTest.cpp
		tests/TextureConvertTest.cpp
	)
	target_compile_definitions(BSOSTests PRIVATE BSOS_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
	target_link_libraries(BSOSTests PRIVATE Catch2::Catch2WithMain bsos_project bsos_mcp)
	if(MSVC AND BSOS_HAVE_FBXSDK)
		target_link_options(BSOSTests PRIVATE /ignore:4099)
	endif()

	catch_discover_tests(BSOSTests
		WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
		PROPERTIES
			SKIP_RETURN_CODE 4
	)
endif()

if(BSOS_HAVE_FBXSDK)
	target_compile_definitions(bsos_fbx PUBLIC USE_FBXSDK)
	target_link_libraries(bsos_fbx PUBLIC FBXSDK::FBXSDK)
	bsos_link_config_libraries(bsos_fbx "${FBXSDK_XML2_LIBRARY_DEBUG}" "${FBXSDK_XML2_LIBRARY_RELEASE}")
	if(NOT FBXSDK_XML2_LIBRARY_DEBUG AND NOT FBXSDK_XML2_LIBRARY_RELEASE AND TARGET LibXml2::LibXml2)
		target_link_libraries(bsos_fbx PUBLIC LibXml2::LibXml2)
	endif()
	if(WIN32)
		# The libxml2 of FBX SDK 2020.3.11 seeds its random numbers with BCryptGenRandom
		target_link_libraries(bsos_fbx PUBLIC bcrypt)
	endif()
	bsos_link_config_libraries(bsos_fbx "${FBXSDK_ZLIB_LIBRARY_DEBUG}" "${FBXSDK_ZLIB_LIBRARY_RELEASE}")
	if(NOT FBXSDK_ZLIB_LIBRARY_DEBUG AND NOT FBXSDK_ZLIB_LIBRARY_RELEASE AND TARGET ZLIB::ZLIB)
		target_link_libraries(bsos_fbx PUBLIC ZLIB::ZLIB)
	endif()
endif()

if(BSOS_HAVE_BULLET)
	# BT_USE_SSE_IN_API exposes Bullet's SSE-based btVector3 API that the ported
	# physics code prefers. It only adds inline members (the storage is SSE-backed
	# either way), so it does not have to match how the Bullet libraries
	# themselves were compiled. It has no effect unless btScalar.h also turns on
	# BT_USE_SSE, which it does on Windows and macOS but not on Linux; the port
	# falls back to explicit conversions there (see hdt::toSimd in
	# hdtBulletHelper.h).
	target_compile_definitions(bsos_physics PUBLIC USE_BULLET BT_USE_SSE_IN_API)
	target_include_directories(bsos_physics SYSTEM PUBLIC ${BSOS_BULLET_INCLUDE_DIRS})

	# The port uses SSE4.1 intrinsics throughout, as the MSVC build does through
	# BT_ALLOW_SSE4. GCC and Clang only accept those with a matching -m flag, and
	# reject them in always_inline functions otherwise, so raise the instruction
	# set for the physics sources alone.
	if(NOT MSVC)
		include(CheckCXXCompilerFlag)
		check_cxx_compiler_flag("-msse4.1" BSOS_HAVE_SSE41_FLAG)
		if(BSOS_HAVE_SSE41_FLAG)
			set_source_files_properties(${BSOS_PHYSICS_SOURCES} PROPERTIES COMPILE_OPTIONS "-msse4.1")
		endif()
	endif()

	# The config package (BulletConfig.cmake) exports bare library names plus
	# a library directory; the FindBullet module exports full paths and no
	# directory. Normalize the directory the same way as the include dirs.
	set(BSOS_BULLET_LINK_LIBRARIES ${BULLET_LIBRARIES})

	# The port only uses the rigid body pipeline, but the config package lists
	# every Bullet module, and distro packages do not always ship all of them
	# (Ubuntu's libbullet-dev has no libBulletInverseDynamics). Drop the
	# modules the port never references so linking only needs the core ones.
	list(FILTER BSOS_BULLET_LINK_LIBRARIES EXCLUDE REGEX "Bullet3|BulletInverseDynamics|Bullet2FileLoader")

	if(DEFINED BULLET_LIBRARY_DIRS)
		set(BSOS_BULLET_LIBRARY_DIRS)
		foreach(bullet_library_dir IN LISTS BULLET_LIBRARY_DIRS)
			if(NOT IS_ABSOLUTE "${bullet_library_dir}" AND DEFINED BULLET_ROOT_DIR)
				set(bullet_library_dir "${BULLET_ROOT_DIR}/${bullet_library_dir}")
			endif()
			list(APPEND BSOS_BULLET_LIBRARY_DIRS "${bullet_library_dir}")

			# A Bullet source install keeps "_Debug"-suffixed debug variants
			# next to the release libraries; they must be picked for Debug
			# builds so the MSVC runtime (/MTd) matches. vcpkg installs have
			# no suffix and are handled by its toolchain instead.
			if(MSVC AND EXISTS "${bullet_library_dir}/BulletDynamics_Debug.lib")
				set(BSOS_BULLET_LINK_LIBRARIES
					"$<IF:$<CONFIG:Debug>,BulletDynamics_Debug,BulletDynamics>"
					"$<IF:$<CONFIG:Debug>,BulletCollision_Debug,BulletCollision>"
					"$<IF:$<CONFIG:Debug>,LinearMath_Debug,LinearMath>"
				)
			endif()
		endforeach()
		target_link_directories(bsos_physics PUBLIC ${BSOS_BULLET_LIBRARY_DIRS})
	endif()

	target_link_libraries(bsos_physics PUBLIC ${BSOS_BULLET_LINK_LIBRARIES})
endif()

if(MSVC)
	set_target_properties(OutfitStudio PROPERTIES WIN32_EXECUTABLE ON)
	set_target_properties(BodySlide PROPERTIES WIN32_EXECUTABLE ON)
	set_target_properties(BodyPhysics PROPERTIES WIN32_EXECUTABLE ON)
	target_link_options(OutfitStudio PRIVATE /ignore:4099 /MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/OutfitStudio.manifest)
	target_link_options(BodySlide PRIVATE /MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/BodySlide.manifest)
	# The same DPI and long path settings as BodySlide
	target_link_options(BodyPhysics PRIVATE /MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/BodySlide.manifest)
elseif(UNIX AND NOT APPLE)
	target_link_options(OutfitStudio PRIVATE -rdynamic)
	target_link_options(BodySlide PRIVATE -rdynamic)
	target_link_options(BodyPhysics PRIVATE -rdynamic)
endif()

set_target_properties(OutfitStudio PROPERTIES OUTPUT_NAME "OutfitStudio")
set_target_properties(BodySlide PROPERTIES OUTPUT_NAME "BodySlide")
set_target_properties(BodyPhysics PROPERTIES OUTPUT_NAME "BodyPhysics")

# Precompiled headers: the standard library, wxWidgets and nifly headers most files include, compiled once per
# library and program instead of once per file. Only C++ files use them; GL headers are left out because GLEW has
# to come before gl.h.
option(BSOS_PRECOMPILED_HEADERS "Precompile the common standard library, wxWidgets and nifly headers" ON)
set(BSOS_PRECOMPILED_HEADER_FILES
	<algorithm>
	<array>
	<atomic>
	<cfloat>
	<cmath>
	<cstddef>
	<cstdint>
	<cstdlib>
	<cstring>
	<filesystem>
	<fstream>
	<functional>
	<iterator>
	<limits>
	<map>
	<memory>
	<regex>
	<set>
	<sstream>
	<string>
	<unordered_map>
	<unordered_set>
	<utility>
	<vector>
	<wx/wx.h>
	<wx/dir.h>
	<wx/filename.h>
	<wx/log.h>
	<wx/tokenzr.h>
	<wx/xrc/xmlres.h>
	<NifFile.hpp>
)
if(BSOS_PRECOMPILED_HEADERS)
	set(bsos_pch_targets bsos_core bsos_render bsos_physics bsos_ui bsos_fbx bsos_project bsos_mcp OutfitStudio BodySlide BodyPhysics)
	if(BSOS_BUILD_TESTS)
		list(APPEND bsos_pch_targets BSOSTests)
	endif()
	foreach(target IN LISTS bsos_pch_targets)
		get_target_property(target_sources ${target} SOURCES)
		list(FILTER target_sources INCLUDE REGEX "\\.c$")
		if(target_sources)
			set_source_files_properties(${target_sources} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
		endif()
		target_precompile_headers(${target} PRIVATE ${BSOS_PRECOMPILED_HEADER_FILES})
	endforeach()
endif()
