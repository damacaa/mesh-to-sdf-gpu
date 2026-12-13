#include <glad/glad.h>
#include <SDL3/SDL.h>
#include <imgui.h>
#include <backends/imgui_impl_opengl3.h>
#include <backends/imgui_impl_sdl3.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

#include "renderer/Camera.h"
#include "renderer/PathTracerPipeline.h"
#include "renderer/Scenes.h"

#ifndef SHADERS_PATH
#define SHADERS_PATH "./shaders"
#endif

#ifndef ASSETS_PATH
#define ASSETS_PATH "./assets"
#endif

static void runViewer(SDL_Window* window, int windowWidth, int windowHeight, bool isTestMode);

static std::filesystem::path resourceRoot(const std::filesystem::path& path)
{
	if (path.is_absolute()) return path;
	const char* base = SDL_GetBasePath();
	if (!base) throw std::runtime_error(std::string("Cannot locate the executable. ") + SDL_GetError());
	return (std::filesystem::path(base) / path).lexically_normal();
}

int main(int argc, char* argv[])
{
	bool isTestMode = (argc > 1 && std::string(argv[1]) == "--test");

	if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS))
	{
		std::cerr << "Failed to initialize SDL3: " << SDL_GetError() << std::endl;
		return 1;
	}

	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 6);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

	int windowWidth = isTestMode ? 1920 : 1280;
	int windowHeight = isTestMode ? 1080 : 720;

	SDL_Window* window = SDL_CreateWindow(
		"Mesh-to-SDF Viewer",
		windowWidth,
		windowHeight,
		SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | (isTestMode ? SDL_WINDOW_HIDDEN : 0)
	);

	if (!window)
	{
		std::cerr << "Failed to create SDL3 window: " << SDL_GetError() << std::endl;
		SDL_Quit();
		return 1;
	}

	SDL_GLContext glContext = SDL_GL_CreateContext(window);
	if (!glContext)
	{
		std::cerr << "Failed to create OpenGL context: " << SDL_GetError() << std::endl;
		SDL_DestroyWindow(window);
		SDL_Quit();
		return 1;
	}

	if (!SDL_GL_MakeCurrent(window, glContext))
	{
		std::cerr << "Cannot activate the OpenGL context. " << SDL_GetError() << '\n';
		SDL_GL_DestroyContext(glContext);
		SDL_DestroyWindow(window);
		SDL_Quit();
		return 1;
	}
	SDL_GL_SetSwapInterval(0); // Uncapped framerate for rapid path tracing accumulation

	if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(SDL_GL_GetProcAddress)))
	{
		std::cerr << "Failed to initialize GLAD OpenGL loader!" << std::endl;
		SDL_GL_DestroyContext(glContext);
		SDL_DestroyWindow(window);
		SDL_Quit();
		return 1;
	}

	std::cout << "OpenGL Version: " << glGetString(GL_VERSION) << std::endl;
	std::cout << "GLSL Version:   " << glGetString(GL_SHADING_LANGUAGE_VERSION) << std::endl;
	std::cout << "GPU Renderer:   " << glGetString(GL_RENDERER) << std::endl;

	int result = 0;
	bool platformReady = false;
	bool rendererReady = false;
	try
	{
		if (!isTestMode)
		{
			IMGUI_CHECKVERSION();
			ImGui::CreateContext();
			ImGui::StyleColorsDark();
			auto& style = ImGui::GetStyle();
			style.WindowRounding = 8.0f;
			style.FrameRounding = 4.0f;
			style.WindowPadding = ImVec2(13, 12);
			style.FramePadding = ImVec2(7, 5);
			style.ItemSpacing = ImVec2(8, 7);
			style.Colors[ImGuiCol_WindowBg] = ImVec4(0.055f, 0.075f, 0.10f, 0.97f);
			platformReady = ImGui_ImplSDL3_InitForOpenGL(window, glContext);
			rendererReady = platformReady && ImGui_ImplOpenGL3_Init("#version 460");
			if (!rendererReady) throw std::runtime_error("Cannot initialize the viewer controls.");
		}
		runViewer(window, windowWidth, windowHeight, isTestMode);
	}
	catch (const std::exception& error)
	{
		std::cerr << "Viewer failed. " << error.what() << '\n';
		result = 1;
	}
	if (rendererReady) ImGui_ImplOpenGL3_Shutdown();
	if (platformReady) ImGui_ImplSDL3_Shutdown();
	if (ImGui::GetCurrentContext()) ImGui::DestroyContext();

	SDL_GL_DestroyContext(glContext);
	SDL_DestroyWindow(window);
	SDL_Quit();
	return result;
}

static void checkScene(renderer::PathTracerPipeline& pipeline, int index, const std::string& name)
{
	using Stage = renderer::PathTracerPipeline::LightingStage;
	const std::string label = "Scene " + std::to_string(index + 1) + " (" + name + ")";
	for (auto stage : {Stage::Raw, Stage::Filtered})
	{
		for (const auto& pixel : pipeline.readLighting(stage))
		{
			if (!std::isfinite(pixel.r) || !std::isfinite(pixel.g) || !std::isfinite(pixel.b))
			{
				const char* source = stage == Stage::Raw ? "raw" : "filtered";
				throw std::runtime_error(label + " has non-finite " + source + " lighting.");
			}
		}
	}

	const int width = pipeline.getConfig().renderWidth;
	const int height = pipeline.getConfig().renderHeight;
	std::vector<unsigned char> pixels(width * height * 3);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
	glPixelStorei(GL_PACK_ALIGNMENT, 4);
	if (glGetError() != GL_NO_ERROR) throw std::runtime_error(label + " failed the OpenGL check.");

	double sum = 0.0;
	for (unsigned char value : pixels) sum += value;
	std::cout << label << " Average Brightness: " << sum / (255.0 * pixels.size()) << '\n';

	const std::string file = "scene" + std::to_string(index + 1) + ".ppm";
	std::ofstream out(file, std::ios::binary);
	out << "P6\n" << width << " " << height << "\n255\n";
	for (int y = height - 1; y >= 0; --y)
		out.write(reinterpret_cast<const char*>(pixels.data() + y * width * 3), width * 3);
	out.close();
	if (!out) throw std::runtime_error("Cannot write " + file);
}

// The presentation order differs from the scene IDs in the thesis and the benchmarks.
static constexpr int viewerScenes[] = { 5, 3, 2, 0, 4, 1 };

static int selectViewerScene(const std::vector<renderer::SceneDefinition>& scenes, int current)
{
	ImGui::SetNextItemWidth(-1);
	if (ImGui::BeginCombo("##Scenes", scenes[current].name.c_str(), ImGuiComboFlags_HeightLargest))
	{
		for (int slot = 0; slot < IM_ARRAYSIZE(viewerScenes); ++slot)
		{
			if (slot == 0) ImGui::SeparatorText("Demonstrations");
			if (slot == 4) ImGui::SeparatorText("Validation");
			const int index = viewerScenes[slot];
			const std::string label = std::to_string(slot + 1) + "   " + scenes[index].name;
			if (ImGui::Selectable(label.c_str(), index == current))
				current = index;
			ImGui::SetItemTooltip("Benchmark scene S%d", index + 1);
			if (index == current) ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	ImGui::SetItemTooltip("Press 1 to 6 to switch scenes.");
	return current;
}

static void showCameraControls(renderer::PathTracerPipeline& pipeline, renderer::Camera& camera,
	int windowWidth, int windowHeight, float& moveSpeed)
{
	ImGui::SeparatorText("Camera Transform");
	if (ImGui::DragFloat3("Position", glm::value_ptr(camera.position), 0.05f))
	{
		camera.updateVectors();
		camera.updateMatrix(windowWidth, windowHeight);
		pipeline.resetAccumulation();
	}

	bool orientationChanged = false;
	if (ImGui::SliderFloat("Yaw", &camera.yaw, -360.0f, 360.0f, "%.1f\xC2\xB0"))
	{
		orientationChanged = true;
	}
	if (ImGui::SliderFloat("Pitch", &camera.pitch, -89.0f, 89.0f, "%.1f\xC2\xB0"))
	{
		orientationChanged = true;
	}
	if (orientationChanged)
	{
		camera.updateVectors();
		camera.updateMatrix(windowWidth, windowHeight);
		pipeline.resetAccumulation();
	}
	ImGui::SeparatorText("Optics & Projection");
	if (ImGui::SliderFloat("FOV", &camera.fov, 20.0f, 100.0f, "%.1f\xC2\xB0"))
	{
		camera.updateMatrix(windowWidth, windowHeight);
		pipeline.resetAccumulation();
	}
	if (ImGui::DragFloat("Near Plane", &camera.nearPlane, 0.01f, 0.01f, 5.0f, "%.2f m"))
	{
		camera.updateMatrix(windowWidth, windowHeight);
		pipeline.resetAccumulation();
	}
	if (ImGui::DragFloat("Far Plane", &camera.farPlane, 1.0f, 10.0f, 1000.0f, "%.1f m"))
	{
		camera.updateMatrix(windowWidth, windowHeight);
		pipeline.resetAccumulation();
	}

	ImGui::SeparatorText("Navigation & Speed");
	ImGui::SliderFloat("Move Speed", &moveSpeed, 1.0f, 20.0f, "%.1f m/s");
	ImGui::Spacing();
	ImGui::TextDisabled("Controls:");
	ImGui::BulletText("Hold Right Mouse Button: Look around");
	ImGui::BulletText("W / A / S / D: Move horizontally");
	ImGui::BulletText("E / Space: Move up");
	ImGui::BulletText("Q / Left Ctrl: Move down");
	ImGui::BulletText("Left Shift: Boost speed");
}

static void showMaterialControls(renderer::PathTracerPipeline& pipeline, renderer::SceneDefinition& scene, int sceneIndex)
{
	auto& currentMaterials = scene.materials;
	if (ImGui::Button("Reset to Defaults"))
	{
		currentMaterials = renderer::getPredefinedScenes()[sceneIndex].materials;
		pipeline.resetAccumulation(true);
	}

	static bool showAllSlots = false;
	ImGui::SameLine();
	ImGui::Checkbox("Show All 16 Slots", &showAllSlots);

	ImGui::Spacing();

	for (size_t i = 0; i < currentMaterials.size(); ++i)
	{
		auto& mat = currentMaterials[i];
		if (mat.name.empty() && !showAllSlots)
		{
			continue;
		}

		ImGui::PushID(static_cast<int>(i));

		char headerLabel[80];
		std::snprintf(headerLabel, sizeof(headerLabel), "[%d] %s###MaterialHeader_%d",
			static_cast<int>(i), mat.name.empty() ? "(Unused Slot)" : mat.name.c_str(), static_cast<int>(i));

		if (ImGui::CollapsingHeader(headerLabel, ImGuiTreeNodeFlags_None))
		{
			if (ImGui::ColorEdit3("Color", glm::value_ptr(mat.color)))
			{
				pipeline.resetAccumulation(true);
			}

			if (ImGui::SliderFloat("Metallic", &mat.metallic, 0.0f, 1.0f, "%.2f"))
			{
				pipeline.resetAccumulation(true);
			}

			if (ImGui::SliderFloat("Roughness", &mat.roughness, 0.0f, 1.0f, "%.2f"))
			{
				pipeline.resetAccumulation(true);
			}

			if (ImGui::DragFloat("Emission", &mat.emission, 0.1f, 0.0f, 50.0f, "%.2f"))
			{
				pipeline.resetAccumulation(true);
			}

			const char* patternNames[] = { "None", "Checkers", "Perlin Noise", "Waves" };
			int patternIdx = static_cast<int>(mat.pattern);
			if (ImGui::Combo("Pattern", &patternIdx, patternNames, IM_ARRAYSIZE(patternNames)))
			{
				mat.pattern = static_cast<renderer::MaterialPattern>(patternIdx);
				pipeline.resetAccumulation(true);
			}

			if (mat.pattern != renderer::MaterialPattern::None)
			{
				if (ImGui::ColorEdit3("Secondary Color", glm::value_ptr(mat.secondaryColor)))
				{
					pipeline.resetAccumulation(true);
				}
				if (ImGui::SliderFloat("Pattern Scale", &mat.patternScale, 0.1f, 20.0f, "%.2f"))
				{
					pipeline.resetAccumulation(true);
				}
			}

			ImGui::Spacing();
		}

		ImGui::PopID();
	}
}

static void showLightControls(renderer::PathTracerPipeline& pipeline, renderer::SceneDefinition& scene,
	int sceneIndex, const renderer::Camera& camera)
{
	auto& currentLights = scene.lights;
	ImGui::Text("Active Lights: %d / 8", static_cast<int>(currentLights.size()));

	if (currentLights.size() < 8)
	{
		if (ImGui::Button("+ Add Light"))
		{
			renderer::Light3D newLight;
			newLight.type = 1; // Point light
			newLight.position = camera.position + camera.orientation * 2.0f;
			newLight.direction = glm::vec3(0.0f, -1.0f, 0.0f);
			newLight.color = glm::vec4(1.0f, 1.0f, 1.0f, 2.0f);
			currentLights.push_back(newLight);
			pipeline.resetAccumulation(true);
		}
	}
	else
	{
		ImGui::BeginDisabled(true);
		ImGui::Button("+ Add Light");
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::TextDisabled("(Maximum 8 lights reached)");
	}

	ImGui::SameLine();
	if (ImGui::Button("Reset to Defaults"))
	{
		currentLights = renderer::getPredefinedScenes()[sceneIndex].lights;
		pipeline.resetAccumulation(true);
	}

	ImGui::Spacing();

	if (currentLights.empty())
	{
		ImGui::TextDisabled("No lights in current scene. Click \"+ Add Light\" to add one.");
	}

	int lightToDelete = -1;
	for (size_t i = 0; i < currentLights.size(); ++i)
	{
		auto& light = currentLights[i];
		ImGui::PushID(static_cast<int>(i));

		const char* typeNames[] = { "Directional", "Point", "Spot" };
		const char* currentTypeName = (light.type <= 2) ? typeNames[light.type] : "Unknown";

		char headerLabel[64];
		std::snprintf(headerLabel, sizeof(headerLabel), "Light %d: %s###LightHeader_%d",
			static_cast<int>(i + 1), currentTypeName, static_cast<int>(i));

		if (ImGui::CollapsingHeader(headerLabel, ImGuiTreeNodeFlags_None))
		{
			int selectedType = static_cast<int>(light.type);
			if (ImGui::Combo("Type", &selectedType, typeNames, IM_ARRAYSIZE(typeNames)))
			{
				light.type = static_cast<uint32_t>(selectedType);
				pipeline.resetAccumulation(true);
			}

			if (ImGui::ColorEdit3("Color", glm::value_ptr(light.color)))
			{
				pipeline.resetAccumulation(true);
			}

			if (ImGui::DragFloat("Intensity", &light.color.w, 0.05f, 0.0f, 50.0f, "%.2f"))
			{
				pipeline.resetAccumulation(true);
			}

			if (light.type == 1 || light.type == 2)
			{
				if (ImGui::DragFloat3("Position", glm::value_ptr(light.position), 0.05f))
				{
					pipeline.resetAccumulation(true);
				}

				if (ImGui::Button("Set to Camera Position"))
				{
					light.position = camera.position;
					pipeline.resetAccumulation(true);
				}
			}
			else
			{
				ImGui::BeginDisabled(true);
				ImGui::DragFloat3("Position (N/A)", glm::value_ptr(light.position), 0.05f);
				ImGui::EndDisabled();
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				{
					ImGui::SetTooltip("Directional lights do not use position.");
				}
			}

			if (light.type == 0 || light.type == 2)
			{
				if (ImGui::DragFloat3("Direction", glm::value_ptr(light.direction), 0.02f, -1.0f, 1.0f, "%.2f"))
				{
					if (glm::length(light.direction) > 0.0001f)
					{
						light.direction = glm::normalize(light.direction);
					}
					pipeline.resetAccumulation(true);
				}

				if (ImGui::Button("Set to Camera Direction"))
				{
					light.direction = camera.orientation;
					pipeline.resetAccumulation(true);
				}
			}
			else
			{
				ImGui::BeginDisabled(true);
				ImGui::DragFloat3("Direction (N/A)", glm::value_ptr(light.direction), 0.02f);
				ImGui::EndDisabled();
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				{
					ImGui::SetTooltip("Point lights radiate equally in all directions.");
				}
			}

			ImGui::Spacing();
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7f, 0.15f, 0.15f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.9f, 0.25f, 0.25f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(1.0f, 0.1f, 0.1f, 1.0f));
			if (ImGui::Button("Delete Light"))
			{
				lightToDelete = static_cast<int>(i);
			}
			ImGui::PopStyleColor(3);

			ImGui::Spacing();
		}

		ImGui::PopID();
	}

	if (lightToDelete >= 0 && lightToDelete < static_cast<int>(currentLights.size()))
	{
		currentLights.erase(currentLights.begin() + lightToDelete);
		pipeline.resetAccumulation(true);
	}
}

static std::string formatUnsigned(uint64_t value)
{
	std::string digits = std::to_string(value);
	for (int pos = static_cast<int>(digits.size()) - 3; pos > 0; pos -= 3)
	{
		digits.insert(static_cast<size_t>(pos), ",");
	}
	return digits;
}

static void showDynamicStatusOverlay(const renderer::PathTracerPipeline& pipeline, const ImGuiIO& io)
{
	const auto& config = pipeline.getConfig();
	using Object = renderer::PathTracerPipeline::DynamicObject;
	const bool isSuzanne = (config.dynamicObject == Object::MovingMesh);
	const int res = std::max(config.dynamicResolution, 8);

	ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - 12.0f, 12.0f), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
	ImGui::SetNextWindowSize(ImVec2(268.0f, 0.0f), ImGuiCond_Always);
	constexpr auto flags = ImGuiWindowFlags_NoMove
		| ImGuiWindowFlags_NoResize
		| ImGuiWindowFlags_NoCollapse
		| ImGuiWindowFlags_NoSavedSettings
		| ImGuiWindowFlags_NoTitleBar
		| ImGuiWindowFlags_NoFocusOnAppearing;
	if (!ImGui::Begin("##DynamicSdfOverlay", nullptr, flags))
	{
		ImGui::End();
		return;
	}

	ImGui::TextUnformatted("Dynamic SDF");
	char resLabel[32];
	std::snprintf(resLabel, sizeof(resLabel), "%d^3", res);
	const float resWidth = ImGui::CalcTextSize(resLabel).x;
	ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - resWidth);
	ImGui::TextDisabled("%s", resLabel);

	ImGui::TextDisabled("%s  |  %s",
		isSuzanne ? "Moving Suzanne" : "Stretching box",
		pipeline.getDynamicPhaseLabel());
	ImGui::Separator();

	const auto& timing = pipeline.getFrameGpuTimings();
	if (!timing)
	{
		ImGui::TextDisabled("Waiting for GPU timings...");
		ImGui::End();
		return;
	}

	if (ImGui::BeginTable("##DynamicSdfMetrics", 2, ImGuiTableFlags_SizingStretchProp))
	{
		ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, 0.58f);
		ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.42f);

		auto rightText = [](const char* text, const ImVec4* color = nullptr) {
			const float textW = ImGui::CalcTextSize(text).x;
			const float avail = ImGui::GetContentRegionAvail().x;
			if (avail > textW)
				ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - textW));
			if (color)
				ImGui::TextColored(*color, "%s", text);
			else
				ImGui::TextUnformatted(text);
		};

		const ImVec4 rebuildColor(1.0f, 0.62f, 0.18f, 1.0f);
		const ImVec4 reuseColor(0.28f, 0.88f, 0.46f, 1.0f);
		const ImVec4 idleColor(0.55f, 0.72f, 0.85f, 1.0f);
		const ImVec4 dimColor = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);

		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::TextUnformatted("JFA status");
		ImGui::TableNextColumn();
		if (!timing->hasDynamicBreakdown)
		{
			rightText("IDLE", &idleColor);
		}
		else if (timing->dynamicRebuilt)
		{
			rightText("REBUILD", &rebuildColor);
		}
		else
		{
			rightText("REUSE", &reuseColor);
		}

		if (timing->hasDynamicBreakdown)
		{
			const std::string modStr = formatUnsigned(timing->dynamicModifiedSeeds);
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted("Modified seeds");
			ImGui::TableNextColumn();
			rightText(modStr.c_str());

			char deltaBuf[48];
			std::snprintf(deltaBuf, sizeof(deltaBuf), "+%u / -%u",
				timing->dynamicAddedSeeds, timing->dynamicRemovedSeeds);
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextDisabled("Added / Removed");
			ImGui::TableNextColumn();
			rightText(deltaBuf, &dimColor);

			char msBuf[32];
			auto timingRow = [&](const char* label, float ms, bool dimmed) {
				std::snprintf(msBuf, sizeof(msBuf), "%.2f ms", ms);
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				if (dimmed) ImGui::TextDisabled("%s", label);
				else ImGui::TextUnformatted(label);
				ImGui::TableNextColumn();
				rightText(msBuf, dimmed ? &dimColor : nullptr);
			};

			const bool skipped = !timing->dynamicRebuilt;
			timingRow("Seed generation", timing->dynamicSeedMs, false);
			timingRow("Jump flooding", timing->dynamicFloodMs, skipped);
			timingRow("Finalization", timing->dynamicFinalizeMs, skipped);

			const float totalMs = timing->dynamicSeedMs + timing->dynamicFloodMs + timing->dynamicFinalizeMs;
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::Separator();
			ImGui::TableNextColumn();
			ImGui::Separator();
			timingRow("Total", totalMs, false);
		}

		const auto counters = pipeline.getDynamicReuseCounters();
		if (counters.totalFrames > 0)
		{
			const double pct = 100.0 * static_cast<double>(counters.skippedFrames)
				/ static_cast<double>(counters.totalFrames);
			char skipBuf[48];
			std::snprintf(skipBuf, sizeof(skipBuf), "%.1f%% (%llu/%llu)",
				pct,
				static_cast<unsigned long long>(counters.skippedFrames),
				static_cast<unsigned long long>(counters.totalFrames));
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextDisabled("Skipped JFA");
			ImGui::TableNextColumn();
			rightText(skipBuf, &dimColor);
		}

		ImGui::EndTable();
	}

	ImGui::End();
}

static void showSceneControls(renderer::PathTracerPipeline& pipeline, renderer::SceneDefinition& scene,
	int sceneIndex, renderer::Camera& camera, int windowWidth, int windowHeight, float& moveSpeed,
	bool& showDynamicHud)
{
	int view = pipeline.getConfig().showTexturedMeshes ? 1 : 0;
	if (ImGui::Combo("Geometry", &view, "Generated SDF\0Original textured meshes\0"))
		pipeline.getConfig().showTexturedMeshes = view == 1;
	ImGui::Checkbox("Geometry Preview", &pipeline.getConfig().geometryPreview);
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Inspect the surfaces with camera lighting. Disable the preview for full lighting.");
	}

	if (scene.hasDynamicObject)
	{
		ImGui::SeparatorText("Dynamic volume");
		auto& config = pipeline.getConfig();
		using Object = renderer::PathTracerPipeline::DynamicObject;
		int object = static_cast<int>(config.dynamicObject);
		if (ImGui::Combo("Object", &object, "Moving Suzanne\0Stretching box\0"))
			config.dynamicObject = static_cast<Object>(object);
		if (ImGui::Button(config.dynamicObject == Object::MovingMesh
			? "Switch to stretching box" : "Switch to moving Suzanne"))
		{
			config.dynamicObject = (config.dynamicObject == Object::MovingMesh)
				? Object::StretchingBox : Object::MovingMesh;
		}
		ImGui::SetItemTooltip("Press Tab to switch between Suzanne and the stretching box.");
		const int dynResValues[] = { 24, 32, 48, 64, 96, 128 };
		const char* dynResLabels[] = {
			"24 x 24 x 24",
			"32 x 32 x 32",
			"48 x 48 x 48",
			"64 x 64 x 64",
			"96 x 96 x 96",
			"128 x 128 x 128"
		};
		int dynResIdx = 2;
		int bestDiff = std::abs(config.dynamicResolution - dynResValues[dynResIdx]);
		for (int i = 0; i < IM_ARRAYSIZE(dynResValues); ++i)
		{
			const int diff = std::abs(config.dynamicResolution - dynResValues[i]);
			if (diff < bestDiff)
			{
				bestDiff = diff;
				dynResIdx = i;
			}
		}
		if (ImGui::Combo("Resolution", &dynResIdx, dynResLabels, IM_ARRAYSIZE(dynResLabels)))
			config.dynamicResolution = dynResValues[dynResIdx];
		ImGui::SliderFloat("Size (m)", &config.dynamicGridSize,
			0.5f, 12.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::Checkbox("Pause animation", &config.pauseDynamicObject);
		if (config.dynamicObject == Object::MovingMesh)
		{
			ImGui::Checkbox("Reference shadows", &config.useDynamicReference);
			ImGui::SetItemTooltip("Use the full mesh as the reference for shadows.");
			if (ImGui::Button("Clear observations")) pipeline.clearDynamicCapture();
			ImGui::SameLine();
			if (ImGui::Button("Restart experiment")) pipeline.restartDynamicExperiment();
		}
		else
		{
			ImGui::SliderFloat("Box thickness (mm)", &pipeline.getConfig().boxThicknessMm,
				0.1f, 100.0f, "%.1f", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
			ImGui::Checkbox("Use fixed box pose", &pipeline.getConfig().fixedBoxPose);
			if (ImGui::Button("Restart cycle")) pipeline.restartDynamicExperiment();
		}
		ImGui::Checkbox("Show status overlay", &showDynamicHud);
		if (const auto& timing = pipeline.getFrameGpuTimings(); timing && timing->hasDynamicBreakdown)
		{
			const ImVec4 statusColor = timing->dynamicRebuilt
				? ImVec4(1.0f, 0.62f, 0.18f, 1.0f)
				: ImVec4(0.28f, 0.88f, 0.46f, 1.0f);
			const float totalMs = timing->dynamicSeedMs + timing->dynamicFloodMs + timing->dynamicFinalizeMs;
			ImGui::TextColored(statusColor, "%s", timing->dynamicRebuilt ? "REBUILD" : "REUSE");
			ImGui::SameLine();
			ImGui::TextDisabled("|  %u seeds  |  %.2f ms", timing->dynamicModifiedSeeds, totalMs);
		}
	}
	if (!ImGui::CollapsingHeader("Advanced settings")) return;
	if (ImGui::TreeNode("Camera"))
	{
		showCameraControls(pipeline, camera, windowWidth, windowHeight, moveSpeed);
		ImGui::TreePop();
	}
	if (ImGui::TreeNode("Materials"))
	{
		showMaterialControls(pipeline, scene, sceneIndex);
		ImGui::TreePop();
	}
	if (ImGui::TreeNode("Lights"))
	{
		showLightControls(pipeline, scene, sceneIndex, camera);
		ImGui::TreePop();
	}
}

static bool showMeshSettings(renderer::PathTracerPipeline& pipeline,
	const std::filesystem::path& assetsRoot, std::string& meshError)
{
	bool needsRegen = false;
	auto selectMesh = [&](const std::string& path) {
		try
		{
			pipeline.selectSdfModel(path);
			needsRegen = true;
			meshError.clear();
		}
		catch (const std::exception& error)
		{
			meshError = error.what();
		}
	};

	static std::vector<std::string> discoveredGltfAssets;
	static bool assetsScanned = false;
	auto scanGltfAssets = [&]() {
		discoveredGltfAssets.clear();
		std::error_code ec;
		const auto& rootPath = assetsRoot;
		if (std::filesystem::exists(rootPath, ec))
		{
			for (const auto& entry : std::filesystem::recursive_directory_iterator(rootPath, ec))
			{
				const auto ext = entry.path().extension();
				if (entry.is_regular_file(ec) && (ext == ".gltf" || ext == ".glb"))
				{
					std::filesystem::path rel = std::filesystem::relative(entry.path(), rootPath, ec);
					if (!ec)
					{
						discoveredGltfAssets.push_back("assets/" + rel.generic_string());
					}
				}
			}
			std::sort(discoveredGltfAssets.begin(), discoveredGltfAssets.end());
		}
		assetsScanned = true;
	};

	if (!assetsScanned)
	{
		scanGltfAssets();
	}

	if (!discoveredGltfAssets.empty())
	{
		int selectedAssetIdx = -1;
		for (int i = 0; i < static_cast<int>(discoveredGltfAssets.size()); ++i)
		{
			if (discoveredGltfAssets[i] == pipeline.getConfig().sdfModelPath)
			{
				selectedAssetIdx = i;
				break;
			}
		}
		const char* previewLabel = (selectedAssetIdx >= 0)
			? discoveredGltfAssets[selectedAssetIdx].c_str()
			: "<Custom Path>";
		if (ImGui::BeginCombo("Mesh Asset", previewLabel))
		{
			for (int i = 0; i < static_cast<int>(discoveredGltfAssets.size()); ++i)
			{
				const bool isSelected = (selectedAssetIdx == i);
				if (ImGui::Selectable(discoveredGltfAssets[i].c_str(), isSelected))
				{
					selectMesh(discoveredGltfAssets[i]);
				}
				if (isSelected)
				{
					ImGui::SetItemDefaultFocus();
				}
			}
			ImGui::EndCombo();
		}
	}

	static char modelPathBuffer[512] = {};
	static std::string lastSyncedModelPath;
	if (lastSyncedModelPath != pipeline.getConfig().sdfModelPath)
	{
		lastSyncedModelPath = pipeline.getConfig().sdfModelPath;
		const size_t copyLen = std::min(lastSyncedModelPath.size(), sizeof(modelPathBuffer) - 1);
		std::copy_n(lastSyncedModelPath.data(), copyLen, modelPathBuffer);
		modelPathBuffer[copyLen] = '\0';
	}

	const bool entered = ImGui::InputText("Mesh path", modelPathBuffer,
		sizeof(modelPathBuffer), ImGuiInputTextFlags_EnterReturnsTrue);
	ImGui::SameLine();
	if (ImGui::Button("Apply") || entered) selectMesh(modelPathBuffer);
	if (ImGui::Checkbox("Auto-Fit Mesh to Volume", &pipeline.getConfig().autoFitSdfMesh))
	{
		needsRegen = true;
	}

	if (ImGui::Checkbox("Two-Sided Surface (Unsigned Distance)", &pipeline.getConfig().unsignedMeshDistance))
	{
		needsRegen = true;
	}
	if (ImGui::SliderFloat("World Size (m)", &pipeline.getConfig().sdfTextureWorldSize, 1.0f, 40.0f, "%.2f"))
	{
		needsRegen = true;
	}

	if (ImGui::DragFloat3("World Offset (m)", glm::value_ptr(pipeline.getConfig().sdfTextureOffset), 0.05f))
	{
		needsRegen = true;
	}

	ImGui::BeginDisabled(pipeline.getConfig().sdfMethod == renderer::SdfMethod::ExactBaseline);
	ImGui::Checkbox("Real-Time Update (Every Frame)", &pipeline.getConfig().realtimeSdfUpdate);
	ImGui::EndDisabled();
	return needsRegen;
}

static void showGenerationControls(renderer::PathTracerPipeline& pipeline,
	const std::filesystem::path& assetsRoot, std::string& meshError)
{
	if (ImGui::Checkbox("Enable 3D SDF Texture", &pipeline.getConfig().enableSdf3DTexture))
	{
		pipeline.resetAccumulation(true);
	}

	if (pipeline.getConfig().enableSdf3DTexture || pipeline.getConfig().enableSliceInspector)
	{
		bool needsRegen = false;
		const char* methodNames[] = { "Exact baseline", "JFA - triangle shell", "JFA - six views", "JFA - live camera" };
		const char* methodTips[] = {
			"Measure the distance to every triangle. Use a small grid for reference comparisons.",
			"Seed the grid from mesh triangles, including hidden surfaces.",
			"Capture the mesh from six directions. Occluded surfaces can be missing.",
			"Capture surfaces visible to the camera. Move around the mesh to collect more samples."
		};
		const int methodIdx = static_cast<int>(pipeline.getConfig().sdfMethod);
		if (ImGui::BeginCombo("Method", methodNames[methodIdx]))
		{
			for (int i = 0; i < IM_ARRAYSIZE(methodNames); ++i)
			{
				const auto method = static_cast<renderer::SdfMethod>(i);
				ImGui::BeginDisabled(method == renderer::SdfMethod::ExactBaseline && !pipeline.canRunExactSdf());
				if (ImGui::Selectable(methodNames[i], methodIdx == i) && methodIdx != i)
				{
					pipeline.selectSdfMethod(method);
					needsRegen = true;
				}
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
					ImGui::SetTooltip("%s", methodTips[i]);
				if (methodIdx == i) ImGui::SetItemDefaultFocus();
				ImGui::EndDisabled();
			}
			ImGui::EndCombo();
		}

		ImGui::SetItemTooltip("%s", methodTips[methodIdx]);
		if (pipeline.getConfig().sdfMethod != renderer::SdfMethod::ExactBaseline)
		{
			const char* jfaVariants[] = { "Standard JFA", "JFA+1", "1+JFA" };
			int variantIdx = static_cast<int>(pipeline.getConfig().jfaVariant);
			if (ImGui::Combo("JFA Variant", &variantIdx, jfaVariants, IM_ARRAYSIZE(jfaVariants)))
			{
				pipeline.getConfig().jfaVariant = static_cast<renderer::JfaVariant>(variantIdx);
				needsRegen = true;
			}
		}

		const char* formatNames[] = { "GL_R32F (32-bit)", "GL_R16F (16-bit)" };
		int formatIdx = static_cast<int>(pipeline.getConfig().sdfFormat);
		if (ImGui::Combo("Volume Format", &formatIdx, formatNames, IM_ARRAYSIZE(formatNames)))
		{
			pipeline.getConfig().sdfFormat = static_cast<renderer::SdfFormat>(formatIdx);
			needsRegen = true;
		}

		const char* resOptions[] = { "32 x 32 x 32", "64 x 64 x 64", "128 x 128 x 128", "256 x 256 x 256" };
		int currentResIdx = 1;
		if (pipeline.getConfig().sdfTextureResolution <= 32) currentResIdx = 0;
		else if (pipeline.getConfig().sdfTextureResolution <= 64) currentResIdx = 1;
		else if (pipeline.getConfig().sdfTextureResolution <= 128) currentResIdx = 2;
		else currentResIdx = 3;

		if (ImGui::Combo("Resolution", &currentResIdx, resOptions, IM_ARRAYSIZE(resOptions)))
		{
			int resolutions[] = { 32, 64, 128, 256 };
			pipeline.getConfig().sdfTextureResolution = resolutions[currentResIdx];
			needsRegen = true;
		}
		if (pipeline.getConfig().sdfMethod == renderer::SdfMethod::JfaCameraGBuffer)
		{
			if (ImGui::Checkbox("Accumulate seeds", &pipeline.getConfig().accumulateCameraSdfSeeds))
			{
				pipeline.clearAccumulatedSdfSeeds();
				needsRegen = true;
			}
			ImGui::SameLine();
			if (ImGui::Button("Reset Seeds"))
			{
				pipeline.clearAccumulatedSdfSeeds();
				needsRegen = true;
			}
		}
		if (ImGui::CollapsingHeader("Advanced settings"))
		{
			if (showMeshSettings(pipeline, assetsRoot, meshError)) needsRegen = true;
		}
		if (!meshError.empty()) ImGui::TextWrapped("%s", meshError.c_str());

		if (ImGui::Button("Generate 3D SDF") || needsRegen)
		{
			pipeline.generateSdf3DTexture();
			pipeline.resetAccumulation(true);
		}
		ImGui::SameLine();
		const bool exactAllowed = pipeline.canRunExactSdf();
		ImGui::BeginDisabled(!exactAllowed);
		if (ImGui::Button("Compare with exact R32F"))
		{
			pipeline.runReferenceComparison();
		}
		ImGui::EndDisabled();
		if (!exactAllowed)
		{
			ImGui::TextWrapped("This grid exceeds the limit for exact generation and comparison. "
				"Select a smaller grid or use JFA.");
		}

		const auto& stats = pipeline.getLastSdfStats();
		ImGui::SeparatorText("Generation metrics");
		ImGui::Text("Triangles: %d | Grid: %d^3", stats.triangleCount, pipeline.getConfig().sdfTextureResolution);
		ImGui::Text("GPU time: %.2f ms", stats.totalGpuMs);
		ImGui::SetItemTooltip("Seed %.3f ms  |  Flood %.3f ms  |  Final %.3f ms",
			stats.seedGpuMs, stats.floodGpuMs, stats.finalizeGpuMs);
		ImGui::Text("VRAM: Static %.2f MiB | Temp %.2f MiB", stats.staticVramMb, stats.tempVramMb);
		if (stats.hasReferenceComparison)
		{
			ImGui::TextWrapped("MAE: %.5f | RMSE: %.5f | Max: %.5f", stats.mae, stats.rmse, stats.maxError);
			if (!pipeline.getConfig().unsignedMeshDistance)
			{
				ImGui::Text("Sign Match: %.2f%%", stats.signMatchPercent);
			}
		}
		else if (exactAllowed)
		{
			ImGui::TextDisabled("Compare with the reference to see errors.");
		}
	}
}

static void showInspectorControls(renderer::PathTracerPipeline& pipeline)
{
	ImGui::Checkbox("Show SDF volume corners", &pipeline.getConfig().showVolumeBounds);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("Cyan marks the static volume. Pink marks the dynamic volume.");
	ImGui::SeparatorText("2D Orthogonal Slice Inspector");
	if (ImGui::Checkbox("Show slice", &pipeline.getConfig().enableSliceInspector))
	{
		if (pipeline.getConfig().enableSliceInspector
			&& pipeline.getConfig().sliceViewMode == 1
			&& !pipeline.getLastSdfStats().hasReferenceComparison)
		{
			pipeline.runReferenceComparison();
		}
	}

	if (pipeline.getConfig().enableSliceInspector)
	{
		const char* sliceAxes[] = { "X Axis (YZ Plane)", "Y Axis (XZ Plane)", "Z Axis (XY Plane)" };
		ImGui::Combo("Slice Axis", &pipeline.getConfig().sliceAxis, sliceAxes, IM_ARRAYSIZE(sliceAxes));
		ImGui::SliderFloat("Slice Position", &pipeline.getConfig().slicePosition, 0.0f, 1.0f, "%.3f");

		const char* isolines = pipeline.getConfig().unsignedMeshDistance ? "Distance Isolines" : "SDF Isolines & Sign";
		const char* sliceModes[] = { isolines, "Absolute error heatmap" };
		ImGui::BeginDisabled(!pipeline.canRunExactSdf());
		if (ImGui::Combo("Slice view", &pipeline.getConfig().sliceViewMode, sliceModes, IM_ARRAYSIZE(sliceModes)))
		{
			if (pipeline.getConfig().sliceViewMode == 1 && !pipeline.getLastSdfStats().hasReferenceComparison)
			{
				pipeline.runReferenceComparison();
			}
		}
		ImGui::EndDisabled();
	}
}

static void showRenderingControls(renderer::PathTracerPipeline& pipeline, int windowWidth, int windowHeight,
	bool& enableFpsLimit, int& targetFps, float smoothedIdleMs, float smoothedWorkMs,
	const float (&fpsHistory)[120], int fpsOffset)
{
	ImGui::SeparatorText("Path tracing");
	if (ImGui::SliderInt("Bounces", &pipeline.getConfig().rayBounces, 1, 8))
	{
		pipeline.resetAccumulation(true);
	}
	if (ImGui::SliderFloat("Contrast", &pipeline.getConfig().contrast, 1.0f, 3.0f))
	{
		pipeline.resetAccumulation();
	}
	ImGui::SeparatorText("Denoising & Accumulation");
	if (ImGui::Checkbox("Enable SVGF Denoiser", &pipeline.getConfig().enableDenoising))
	{
		pipeline.resetAccumulation(true);
	}
	if (ImGui::Checkbox("Spatiotemporal Blue Noise (STBN)", &pipeline.getConfig().enableBlueNoise))
	{
		pipeline.resetAccumulation(true);
	}
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Switch between Spatiotemporal Blue Noise (NVIDIA STBN) and White Noise (PCG).\nSTBN can reduce residual noise after filtering, especially while the camera is still.");
	}

	if (pipeline.getConfig().enableDenoising)
	{
		const char* debugViewNames[] = {
			"Final Denoised",
			"Raw 1-SPP Noisy",
			"Denoised Irradiance",
			"Estimated Variance",
			"Surface Normals",
			"Surface Albedo"
		};
		ImGui::Combo("View Mode", &pipeline.getConfig().debugView, debugViewNames, IM_ARRAYSIZE(debugViewNames));
	}
	else
	{
		if (ImGui::SliderInt("Max Accumulation", &pipeline.getConfig().maxAccumulationFrames, 10, 1000))
		{
			pipeline.resetAccumulation();
		}

		int currentFrames = pipeline.getFrameCounter();
		int maxFrames = pipeline.getConfig().maxAccumulationFrames;
		float progress = static_cast<float>(std::min(currentFrames, maxFrames)) / static_cast<float>(maxFrames);

		ImGui::ProgressBar(progress, ImVec2(0.0f, 0.0f));
		ImGui::SameLine();
		ImGui::Text("%d / %d", currentFrames, maxFrames);

		if (ImGui::Button("Reset Accumulation"))
		{
			pipeline.resetAccumulation(true);
		}
	}

	ImGui::SeparatorText("Resolution and frame rate");
	float scalePercent = pipeline.getConfig().renderScale * 100.0f;
	if (ImGui::SliderFloat("Render Scale", &scalePercent, 10.0f, 100.0f, "%.0f%%"))
	{
		pipeline.getConfig().renderScale = scalePercent / 100.0f;
		int targetRenderW = std::max(1, static_cast<int>(windowWidth * pipeline.getConfig().renderScale));
		int targetRenderH = std::max(1, static_cast<int>(windowHeight * pipeline.getConfig().renderScale));
		if (targetRenderW != static_cast<int>(pipeline.getConfig().renderWidth) ||
			targetRenderH != static_cast<int>(pipeline.getConfig().renderHeight))
		{
			pipeline.resize(targetRenderW, targetRenderH);
			pipeline.resetAccumulation(true);
		}
	}
	ImGui::TextDisabled("Render %d x %d  |  Window %d x %d",
		pipeline.getConfig().renderWidth, pipeline.getConfig().renderHeight,
		windowWidth, windowHeight);
	ImGui::Checkbox("Limit FPS", &enableFpsLimit);
	ImGui::SameLine();
	if (!enableFpsLimit) ImGui::BeginDisabled(true);
	ImGui::SetNextItemWidth(130.0f);
	ImGui::SliderInt("##TargetFPS", &targetFps, 15, 240, "%d FPS");
	if (!enableFpsLimit) ImGui::EndDisabled();

	if (!ImGui::CollapsingHeader("Advanced settings")) return;
	if (pipeline.getConfig().enableDenoising)
	{
		ImGui::SeparatorText("SVGF");
		ImGui::SliderInt("\xC3\x80-Trous Iterations", &pipeline.getConfig().atrousIterations, 0, 5, "%d", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SliderFloat("Temporal Alpha", &pipeline.getConfig().temporalAlpha,
			renderer::PathTracerPipeline::Config::minViewerTemporalAlpha, 0.5f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SliderInt("History Fix Frames", &pipeline.getConfig().historyFixFrames, 0, 8);
		ImGui::SliderFloat("Max Radius Scale", &pipeline.getConfig().maxFilterRadiusScale, 1.0f, 8.0f, "%.1f");
		ImGui::SliderFloat("Normal Sensitivity", &pipeline.getConfig().phiNormal, 4.0f, 128.0f, "%.1f");
		ImGui::SliderFloat("Depth Sensitivity", &pipeline.getConfig().phiDepth, 0.01f, 1.0f, "%.2f");
		ImGui::SliderFloat("Luminance Sensitivity", &pipeline.getConfig().phiLuminance, 0.5f, 10.0f, "%.1f");
		if (ImGui::Checkbox("Demodulate Albedo", &pipeline.getConfig().demodulateAlbedo))
		{
			pipeline.resetAccumulation(true);
		}
	}
	ImGui::SeparatorText("Upscaling");
	const char* upscaleFilters[] = { "Point (Nearest)", "Linear (Bilinear)" };
	ImGui::Combo("Upscale Filtering", &pipeline.getConfig().upscaleFilter, upscaleFilters, IM_ARRAYSIZE(upscaleFilters));

	ImGui::SeparatorText("Post-Processing Anti-Aliasing (FXAA)");
	ImGui::Checkbox("Enable FXAA", &pipeline.getConfig().enableFxaa);
	if (pipeline.getConfig().enableFxaa)
	{
		const char* fxaaModes[] = { "Standard FXAA (Multi-Tap)", "Derivative FXAA (dFdx / dFdy)" };
		ImGui::Combo("FXAA Algorithm", &pipeline.getConfig().fxaaMode, fxaaModes, IM_ARRAYSIZE(fxaaModes));
		if (pipeline.getConfig().fxaaMode == 1)
		{
			ImGui::SliderFloat("Derivative Threshold", &pipeline.getConfig().fxaaThreshold, 0.01f, 0.2f, "%.3f");
		}
	}
	ImGui::SeparatorText("Performance");
	if (enableFpsLimit) ImGui::Text("Work %.2f ms  |  Idle %.2f ms", smoothedWorkMs, smoothedIdleMs);
	float maxFpsVal = 60.0f;
	for (int n = 0; n < IM_ARRAYSIZE(fpsHistory); n++)
	{
		if (fpsHistory[n] > maxFpsVal) maxFpsVal = fpsHistory[n];
	}
	maxFpsVal = std::ceil(maxFpsVal / 30.0f) * 30.0f;

	ImGui::PlotLines("##FPSGraph", fpsHistory, IM_ARRAYSIZE(fpsHistory), fpsOffset, nullptr, 0.0f, maxFpsVal, ImVec2(0.0f, 45.0f));

	if (const auto& timing = pipeline.getFrameGpuTimings())
	{
		ImGui::TextWrapped("GPU (ms)  SDF build %.2f  |  Render %.2f", timing->sdfBuildMs, timing->renderMs);
		if (timing->hasDynamicBreakdown)
		{
			ImGui::TextWrapped("Dynamic (ms)  Seed %.2f  |  Flood %.2f  |  Fin %.2f",
				timing->dynamicSeedMs, timing->dynamicFloodMs, timing->dynamicFinalizeMs);
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("Seed stages (ms)  Clear %.3f  |  G-Buffer splat %.3f  |  Resolve %.3f",
					timing->dynamicClearMs, timing->dynamicSplatMs, timing->dynamicResolveMs);
			}
		}
		ImGui::Text("Tracing pass %.2f ms within render", timing->pathTraceMs);
		ImGui::TextDisabled("Last SDF build %.2f ms", pipeline.getLastSdfStats().totalGpuMs);
	}
	else
	{
		ImGui::TextDisabled("Waiting for GPU timings");
	}
}

static void runViewer(SDL_Window* window, int windowWidth, int windowHeight, bool isTestMode)
{
	// Predefined scenes
	auto scenes = renderer::getPredefinedScenes();
	int currentSceneIndex = isTestMode ? 0 : viewerScenes[0];

	// Setup camera
	renderer::Camera camera(scenes[currentSceneIndex].cameraPosition);
	camera.yaw = scenes[currentSceneIndex].cameraYaw;
	camera.pitch = scenes[currentSceneIndex].cameraPitch;
	camera.updateVectors();
	camera.updateMatrix(windowWidth, windowHeight);

	// Setup Path Tracer pipeline
	renderer::PathTracerPipeline::Config config;
	config.renderWidth = windowWidth;
	config.renderHeight = windowHeight;
	config.rayBounces = 2;
	config.maxAccumulationFrames = 150;
	config.contrast = 1.0f;
	config.collectGpuTimings = !isTestMode;

	const auto shadersRoot = resourceRoot(SHADERS_PATH);
	const auto assetsRoot = resourceRoot(ASSETS_PATH);
	renderer::PathTracerPipeline pipeline(config, shadersRoot.string(), assetsRoot.string());
	if (!pipeline.isBlueNoiseAvailable())
		throw std::runtime_error("The viewer needs both STBN textures in " + (assetsRoot / "stbn").string());
	pipeline.setScene(scenes[currentSceneIndex], currentSceneIndex);

	std::string meshError;
	auto switchScene = [&](int newIndex) {
		if (newIndex >= 0 && newIndex < static_cast<int>(scenes.size()) && newIndex != currentSceneIndex)
		{
			scenes[currentSceneIndex].enableSdf3DTexture = pipeline.getConfig().enableSdf3DTexture;
			scenes[currentSceneIndex].sdfTextureResolution = pipeline.getConfig().sdfTextureResolution;
			scenes[currentSceneIndex].sdfTextureWorldSize = pipeline.getConfig().sdfTextureWorldSize;
			scenes[currentSceneIndex].sdfTextureOffset = pipeline.getConfig().sdfTextureOffset;
			scenes[currentSceneIndex].sdfMethod = pipeline.getConfig().sdfMethod;
			scenes[currentSceneIndex].jfaVariant = pipeline.getConfig().jfaVariant;
			scenes[currentSceneIndex].sdfFormat = pipeline.getConfig().sdfFormat;
			scenes[currentSceneIndex].sdfModelPath = pipeline.getConfig().sdfModelPath;
			scenes[currentSceneIndex].autoFitSdfMesh = pipeline.getConfig().autoFitSdfMesh;
			scenes[currentSceneIndex].unsignedMeshDistance = pipeline.getConfig().unsignedMeshDistance;
			scenes[currentSceneIndex].realtimeSdfUpdate = pipeline.getConfig().realtimeSdfUpdate;
			scenes[currentSceneIndex].accumulateCameraSdfSeeds = pipeline.getConfig().accumulateCameraSdfSeeds;
			scenes[currentSceneIndex].showTexturedMeshes = pipeline.getConfig().showTexturedMeshes;

			currentSceneIndex = newIndex;
			meshError.clear();
			pipeline.setScene(scenes[currentSceneIndex], currentSceneIndex);
			camera.position = scenes[currentSceneIndex].cameraPosition;
			camera.yaw = scenes[currentSceneIndex].cameraYaw;
			camera.pitch = scenes[currentSceneIndex].cameraPitch;
			camera.updateVectors();
			camera.updateMatrix(windowWidth, windowHeight);
		}
	};

	if (isTestMode)
	{
		// Use a fixed clock so that scene motion does not depend on GPU speed.
		constexpr int frames = 20;
		for (int i = 0; i < static_cast<int>(scenes.size()); ++i)
		{
			switchScene(i);
			camera.updateMatrix(windowWidth, windowHeight);
			for (int frame = 0; frame < frames; ++frame)
			{
				SDL_PumpEvents();
				pipeline.render(camera, (i * frames + frame) / 60.0, scenes[i], windowWidth, windowHeight);
				if (frame == frames - 1) checkScene(pipeline, i, scenes[i].name);
				if (!SDL_GL_SwapWindow(window)) throw std::runtime_error(SDL_GetError());
			}
		}
		std::cout << "All scenes rendered successfully without errors." << std::endl;
		return;
	}

	ImGuiIO& io = ImGui::GetIO();

	bool running = true;
	bool mouseLooking = false;
	float moveSpeed = 4.0f;
	bool takeScreenshotRequested = false;
	std::string lastScreenshotPath;
	bool showUi = true;
	bool showDynamicHud = true;
	bool enableFpsLimit = true;
	int targetFps = 60;
	float smoothedWorkMs = 0.0f;
	float smoothedIdleMs = 0.0f;

	auto lastTime = std::chrono::high_resolution_clock::now();
	auto startTime = lastTime;

	while (running)
	{
		auto frameStartTime = std::chrono::high_resolution_clock::now();
		auto currentTime = frameStartTime;
		float deltaTime = std::chrono::duration<float>(currentTime - lastTime).count();
		lastTime = currentTime;
		double totalTime = std::chrono::duration<double>(currentTime - startTime).count();

		SDL_Event event;
		while (SDL_PollEvent(&event))
		{
			ImGui_ImplSDL3_ProcessEvent(&event);

			switch (event.type)
			{
				case SDL_EVENT_QUIT:
					running = false;
					break;

				case SDL_EVENT_KEY_DOWN:
					if (event.key.scancode == SDL_SCANCODE_F3 && !event.key.repeat)
					{
						showUi = !showUi;
						break;
					}

					if (!io.WantCaptureKeyboard && !event.key.repeat)
					{
						if (event.key.scancode == SDL_SCANCODE_TAB && scenes[currentSceneIndex].hasDynamicObject)
						{
							using Object = renderer::PathTracerPipeline::DynamicObject;
							auto& obj = pipeline.getConfig().dynamicObject;
							obj = (obj == Object::MovingMesh) ? Object::StretchingBox : Object::MovingMesh;
							break;
						}
						const int slot = event.key.scancode - SDL_SCANCODE_1;
						if (slot >= 0 && slot < IM_ARRAYSIZE(viewerScenes))
							switchScene(viewerScenes[slot]);
					}
					break;

				case SDL_EVENT_WINDOW_RESIZED:
				case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
				{
					int newW = 0, newH = 0;
					SDL_GetWindowSizeInPixels(window, &newW, &newH);
					if (newW > 0 && newH > 0 && (newW != windowWidth || newH != windowHeight))
					{
						windowWidth = newW;
						windowHeight = newH;
						int targetRenderW = std::max(1, static_cast<int>(windowWidth * pipeline.getConfig().renderScale));
						int targetRenderH = std::max(1, static_cast<int>(windowHeight * pipeline.getConfig().renderScale));
						pipeline.resize(targetRenderW, targetRenderH);
						camera.updateMatrix(windowWidth, windowHeight);
					}
					break;
				}

				case SDL_EVENT_MOUSE_BUTTON_DOWN:
					if (event.button.button == SDL_BUTTON_RIGHT && !io.WantCaptureMouse)
					{
						mouseLooking = true;
						SDL_SetWindowRelativeMouseMode(window, true);
					}
					break;

				case SDL_EVENT_MOUSE_BUTTON_UP:
					if (event.button.button == SDL_BUTTON_RIGHT)
					{
						mouseLooking = false;
						SDL_SetWindowRelativeMouseMode(window, false);
					}
					break;

				case SDL_EVENT_MOUSE_MOTION:
					if (mouseLooking)
					{
						camera.processMouseMovement(event.motion.xrel, event.motion.yrel);
						pipeline.resetAccumulation();
					}
					break;

				case SDL_EVENT_MOUSE_WHEEL:
					if (!io.WantCaptureMouse && event.wheel.y != 0.0f)
					{
						camera.fov = std::clamp(camera.fov - event.wheel.y * 2.5f, 20.0f, 100.0f);
						pipeline.resetAccumulation();
					}
					break;

				default:
					break;
			}
		}

		// Keyboard input for camera motion
		if (!io.WantCaptureKeyboard || mouseLooking)
		{
			const bool* keyStates = SDL_GetKeyboardState(nullptr);
			float fwd = 0.0f, right = 0.0f, up = 0.0f;

			if (keyStates[SDL_SCANCODE_W]) fwd += 1.0f;
			if (keyStates[SDL_SCANCODE_S]) fwd -= 1.0f;
			if (keyStates[SDL_SCANCODE_D]) right += 1.0f;
			if (keyStates[SDL_SCANCODE_A]) right -= 1.0f;
			if (keyStates[SDL_SCANCODE_E] || keyStates[SDL_SCANCODE_SPACE]) up += 1.0f;
			if (keyStates[SDL_SCANCODE_Q] || keyStates[SDL_SCANCODE_LCTRL]) up -= 1.0f;

			float currentSpeed = moveSpeed;
			if (keyStates[SDL_SCANCODE_LSHIFT])
			{
				currentSpeed *= 2.5f;
			}

			if (fwd != 0.0f || right != 0.0f || up != 0.0f)
			{
				camera.processKeyboard(fwd, right, up, deltaTime, currentSpeed);
				pipeline.resetAccumulation();
			}
		}

		camera.updateMatrix(windowWidth, windowHeight);

		// Start ImGui frame
		ImGui_ImplOpenGL3_NewFrame();
		ImGui_ImplSDL3_NewFrame();
		ImGui::NewFrame();

		// Keep the scene selector and common actions visible above the scrolling tabs.
		if (showUi)
		{
			const ImVec2 available(std::max(1.0f, io.DisplaySize.x - 24), std::max(1.0f, io.DisplaySize.y - 24));
			ImGui::SetNextWindowPos(ImVec2(12, 12), ImGuiCond_Always);
			ImGui::SetNextWindowSize(ImVec2(400, 498), ImGuiCond_Once);
			ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(380.0f, available.x), std::min(275.0f, available.y)), available);
			constexpr auto flags = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
			ImGui::Begin("Mesh-to-SDF Viewer", nullptr, flags);
			ImGui::Text("%.1f FPS   %.2f ms/frame", io.Framerate, 1000.0f / std::max(io.Framerate, 1.0f));
			ImGui::SameLine();
			ImGui::TextDisabled("    F3  Hide panel");
			switchScene(selectViewerScene(scenes, currentSceneIndex));

			if (ImGui::Button("Reset camera"))
			{
				camera = renderer::Camera(scenes[currentSceneIndex].cameraPosition);
				camera.yaw = scenes[currentSceneIndex].cameraYaw;
				camera.pitch = scenes[currentSceneIndex].cameraPitch;
				camera.updateVectors();
				camera.updateMatrix(windowWidth, windowHeight);
				pipeline.resetAccumulation(true);
			}
			ImGui::SameLine();
			if (ImGui::Button("Screenshot")) takeScreenshotRequested = true;
			if (!lastScreenshotPath.empty())
			{
				ImGui::SameLine();
				if (ImGui::SmallButton("Open last"))
					SDL_OpenURL(("file://" + lastScreenshotPath).c_str());
				ImGui::SetItemTooltip("%s", lastScreenshotPath.c_str());
			}

			static float fpsHistory[120] = { 0.0f };
			static int fpsOffset = 0;
			fpsHistory[fpsOffset] = io.Framerate;
			fpsOffset = (fpsOffset + 1) % IM_ARRAYSIZE(fpsHistory);

			if (ImGui::BeginTabBar("ControlsTabBar"))
			{
				auto tab = [](const char* title, auto draw) {
					if (!ImGui::BeginTabItem(title)) return;
					if (ImGui::BeginChild(title))
					{
						ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.56f);
						draw();
						ImGui::PopItemWidth();
					}
					ImGui::EndChild();
					ImGui::EndTabItem();
				};
				tab("Scene", [&] {
					showSceneControls(pipeline, scenes[currentSceneIndex], currentSceneIndex, camera, windowWidth, windowHeight, moveSpeed, showDynamicHud);
				});
				tab("SDF Generation", [&] { showGenerationControls(pipeline, assetsRoot, meshError); });
				tab("Inspector", [&] { showInspectorControls(pipeline); });
				tab("Rendering", [&] {
					showRenderingControls(pipeline, windowWidth, windowHeight, enableFpsLimit, targetFps,
						smoothedIdleMs, smoothedWorkMs, fpsHistory, fpsOffset);
				});
				ImGui::EndTabBar();
			}
			ImGui::End();
			if (showDynamicHud && scenes[currentSceneIndex].hasDynamicObject)
			{
				showDynamicStatusOverlay(pipeline, io);
			}
		}

		// Render Pipeline
		pipeline.render(camera, totalTime, scenes[currentSceneIndex], windowWidth, windowHeight);

		// Screenshot capture
		if (takeScreenshotRequested)
		{
			takeScreenshotRequested = false;
			std::time_t t = std::time(nullptr);
			char timeBuf[32];
			struct tm tmBuf;
#if defined(_WIN32)
			localtime_s(&tmBuf, &t);
#else
			localtime_r(&t, &tmBuf);
#endif
			std::strftime(timeBuf, sizeof(timeBuf), "%Y%m%d_%H%M%S", &tmBuf);
			std::string filename = std::string("screenshot_") + timeBuf + ".png";
			pipeline.saveScreenshot(filename);
			lastScreenshotPath = std::filesystem::absolute(filename).string();
		}

		// Render ImGui
		ImGui::Render();
		ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

		SDL_GL_SwapWindow(window);

		if (enableFpsLimit && targetFps > 0)
		{
			glFinish();
			auto workEndTime = std::chrono::high_resolution_clock::now();
			double targetSec = 1.0 / static_cast<double>(targetFps);

			auto now = workEndTime;
			double elapsed = std::chrono::duration<double>(now - frameStartTime).count();
			while (elapsed < targetSec)
			{
				double remaining = targetSec - elapsed;
				if (remaining > 0.002)
				{
					SDL_Delay(static_cast<uint32_t>((remaining - 0.0015) * 1000.0));
				}
				else
				{
					std::this_thread::yield();
				}
				now = std::chrono::high_resolution_clock::now();
				elapsed = std::chrono::duration<double>(now - frameStartTime).count();
			}

			auto frameEndTime = now;
			double totalSec = std::chrono::duration<double>(frameEndTime - frameStartTime).count();
			double idleSec = std::chrono::duration<double>(frameEndTime - workEndTime).count();
			if (idleSec < 0.0) idleSec = 0.0;
			double workSec = totalSec - idleSec;
			if (workSec < 0.0) workSec = 0.0;

			float workMs = static_cast<float>(workSec * 1000.0);
			float idleMs = static_cast<float>(idleSec * 1000.0);
			smoothedWorkMs = (smoothedWorkMs <= 0.0f) ? workMs : (smoothedWorkMs * 0.90f + workMs * 0.10f);
			smoothedIdleMs = (smoothedIdleMs <= 0.0f) ? idleMs : (smoothedIdleMs * 0.90f + idleMs * 0.10f);
		}
		else
		{
			auto frameEndTime = std::chrono::high_resolution_clock::now();
			double totalSec = std::chrono::duration<double>(frameEndTime - frameStartTime).count();
			float totalMs = static_cast<float>(totalSec * 1000.0);
			smoothedWorkMs = (smoothedWorkMs <= 0.0f) ? totalMs : (smoothedWorkMs * 0.90f + totalMs * 0.10f);
			smoothedIdleMs = 0.0f;
		}
	}
}
