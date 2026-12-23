#include "TrailerTimeline.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace trailer
{
	namespace
	{
		renderer::PathTracerPipeline::Config makeBaseConfig(int renderW, int renderH, int atrousIterations)
		{
			renderer::PathTracerPipeline::Config cfg;
			cfg.renderWidth = static_cast<unsigned int>(renderW);
			cfg.renderHeight = static_cast<unsigned int>(renderH);
			cfg.rayBounces = 2;
			cfg.enableDenoising = true;
			cfg.atrousIterations = std::clamp(atrousIterations, 0, 5);
			// Use power-of-two steps without extra scaling when 4 or 5 passes run.
			cfg.maxFilterRadiusScale = (cfg.atrousIterations >= 4) ? 1.0f : 4.0f;
			// Minimum temporal alpha reduces residual Monte Carlo noise.
			cfg.temporalAlpha = renderer::PathTracerPipeline::Config::minViewerTemporalAlpha;
			cfg.maxHistoryFrames = 64;
			cfg.enableBlueNoise = true;
			cfg.enableFxaa = true;
			cfg.fxaaMode = 0;
			cfg.collectGpuTimings = false;
			cfg.realtimeSdfUpdate = false;
			return cfg;
		}

		// Compute square UV crop matching shaders/postprocess/linear_to_srgb.frag.
		glm::vec4 computeSliceSquareCrop(int renderW, int renderH)
		{
			const float aspect = static_cast<float>(renderW) / static_cast<float>(std::max(renderH, 1));
			const float boxScale = 0.90f * std::min(aspect, 1.0f);
			const float halfU = 0.5f * boxScale / aspect;
			const float halfV = 0.5f * boxScale;
			return glm::vec4(0.5f - halfU, 0.5f - halfV, 0.5f + halfU, 0.5f + halfV);
		}

		// Convert top-down ImGui pixel rectangle to normalized bottom-up GL UV rectangle.
		glm::vec4 glRectFromImGui(float x0, float y0, float x1, float y1, int outW, int outH)
		{
			const float w = static_cast<float>(outW);
			const float h = static_cast<float>(outH);
			return glm::vec4(x0 / w, 1.0f - y1 / h, x1 / w, 1.0f - y0 / h);
		}

		// Compute a centered UV crop inside a 16:9 texture matching target panel aspect ratio.
		glm::vec4 computeAspectCrop(int srcW, int srcH, float targetAspect)
		{
			const float srcAspect = static_cast<float>(srcW) / static_cast<float>(std::max(srcH, 1));
			if (srcAspect > targetAspect)
			{
				const float halfU = 0.5f * (targetAspect / srcAspect);
				return glm::vec4(0.5f - halfU, 0.0f, 0.5f + halfU, 1.0f);
			}
			const float halfV = 0.5f * (srcAspect / targetAspect);
			return glm::vec4(0.0f, 0.5f - halfV, 1.0f, 0.5f + halfV);
		}

		// Use the open skylight sun angle with higher intensity so moving shadows pop against the sunlit floor.
		void applySunlitSponzaLight(renderer::SceneDefinition& scene)
		{
			if (!scene.lights.empty())
			{
				scene.lights[0].direction = glm::normalize(glm::vec3(0.12f, 0.97f, 0.12f));
				scene.lights[0].color = glm::vec4(1.0f, 0.94f, 0.82f, 5.6f);
			}
		}

		float lowerThirdAlpha(float localTime, float duration, float delayIn, float delayOut)
		{
			const float inA = easeOutCubic((localTime - delayIn) / 0.70f);
			const float outA = 1.0f - easeInOutCubic((localTime - (duration - delayOut)) / 0.70f);
			return clamp01(inA * outA);
		}

		float lerpF(float a, float b, float t)
		{
			return a + (b - a) * clamp01(t);
		}

		glm::vec3 lerpV(const glm::vec3& a, const glm::vec3& b, float t)
		{
			return a + (b - a) * clamp01(t);
		}
	} // namespace

	TrailerTimeline::TrailerTimeline(
		int outWidth,
		int outHeight,
		int renderWidth,
		int renderHeight,
		int fps,
		const std::string& shadersRoot,
		const std::string& assetsRoot,
		const std::string& musicCredit,
		int subframes,
		int atrousIterations,
		int boxSubframes)
		: m_outWidth(outWidth)
		, m_outHeight(outHeight)
		, m_renderWidth(renderWidth)
		, m_renderHeight(renderHeight)
		, m_fps(fps)
		, m_subframes(std::max(1, subframes))
		, m_atrousIterations(std::clamp(atrousIterations, 0, 5))
		, m_boxSubframes((boxSubframes > 0) ? boxSubframes : m_subframes)
		, m_musicCredit(musicCredit)
		, m_baseScenes(renderer::getPredefinedScenes())
		, m_pipelineA(makeBaseConfig(renderWidth, renderHeight, m_atrousIterations), shadersRoot, assetsRoot)
		, m_pipelineB(makeBaseConfig(renderWidth, renderHeight, m_atrousIterations), shadersRoot, assetsRoot)
		, m_pipelineC(makeBaseConfig(renderWidth, renderHeight, m_atrousIterations), shadersRoot, assetsRoot)
	{
		m_shots = {
			{ 0, "title",
			  "Opening Title Card",
			  0.0, 4.0,
			  "Dark academic title card with drifting SDF isolines." },
			{ 1, "sponza_hero",
			  "Sponza Hero -> Split -> Pure 3D SDF",
			  4.0, 16.0,
			  "PBR Sponza with moving Suzanne; wipe pauses at 50%, slides left, holds pure 128^3 SDF." },
			{ 2, "pipeline",
			  "How It Works: Mesh to SDF (JFA+1)",
			  16.0, 26.0,
			  "4-step pipeline diagram synced with 7-pass coarse-to-fine 64x64 JFA+1 animation." },
			{ 3, "slice_explainer",
			  "Reading 2D Cross-Sections",
			  26.0, 34.0,
			  "3D Suzanne with projected cyan cutting plane paired with live 2D slice and legend." },
			{ 4, "sponza_compare",
			  "Model 1: Sponza (Exact vs Shell)",
			  34.0, 46.0,
			  "Real-time 1:1 timing race: JfaVoxelShell (21.19 ms) vs ExactBaseline (10.03 s); pure SDF crossfades to textured PBR with moving sun." },
			{ 5, "suzanne_3way",
			  "Model 2: Suzanne (3-Way Compare)",
			  46.0, 58.0,
			  "ExactBaseline vs JfaVoxelShell vs JfaGBufferSplat in 3D and 2D error heatmaps with time bars." },
			{ 6, "moving_mesh",
			  "Live Camera vs Exact (MovingMesh)",
			  58.0, 68.0,
			  "Sunlit 10 s MovingMesh pass showing Suzanne and soft shadows across the 180-deg turn." },
			{ 7, "box_compare",
			  "Model 3: Deforming Occluder (StretchingBox)",
			  68.0, 78.0,
			  "Full 8 s vertex-shader deformation cycle with live camera G-Buffer cost card." },
			{ 8, "summary",
			  "Benchmark Summary & Method Guide",
			  78.0, 90.0,
			  "3-method log-scale GPU build times (with broken-interior callout), 4 method verdict cards, and VRAM trade-off." },
			{ 9, "credits",
			  "End Card and Credits",
			  90.0, 96.0,
			  "Thesis title, author, stack, repository, third-party credits, fade to black." },
		};

		m_keyframes = {
			{ 2.0,  "00_title.png" },
			{ 6.0,  "01a_sponza_pbr.png" },
			{ 9.5,  "01b_sponza_split.png" },
			{ 14.0, "01c_sponza_sdf.png" },
			{ 21.5, "02_jfa_step.png" },
			{ 30.0, "03_slice_explainer.png" },
			{ 34.2, "04_sponza_race_start.png" },
			{ 35.5, "04_sponza_race_35s.png" },
			{ 44.5, "04_sponza_race_pbr_end.png" },
			{ 48.0, "05a_suzanne_3way_3d.png" },
			{ 53.5, "05b_suzanne_3way_err.png" },
			{ 62.5, "06_moving_suzanne.png" },
			{ 73.5, "07_stretching_box.png" },
			{ 84.0, "08_summary.png" },
			{ 92.5, "09_credits.png" },
		};
	}

	int TrailerTimeline::findShotIndex(double timeSec) const
	{
		for (const auto& shot : m_shots)
		{
			if (timeSec >= shot.startSec && timeSec < shot.endSec)
			{
				return shot.index;
			}
		}
		return static_cast<int>(m_shots.size()) - 1;
	}

	void TrailerTimeline::applyCameraLookAt(
		renderer::Camera& cam,
		const glm::vec3& pos,
		const glm::vec3& target,
		float fovDeg) const
	{
		cam.position = pos;
		const glm::vec3 dir = glm::normalize(target - pos);
		cam.pitch = glm::degrees(std::asin(std::clamp(dir.y, -0.99f, 0.99f)));
		cam.yaw = glm::degrees(std::atan2(dir.z, dir.x));
		cam.fov = fovDeg;
		cam.updateVectors();
		cam.updateMatrix(m_renderWidth, m_renderHeight);
	}

	void TrailerTimeline::resetPipelineForScene(
		renderer::PathTracerPipeline& pipeline,
		const renderer::SceneDefinition& scene,
		int sceneIndex,
		bool showTextured,
		bool showBounds,
		renderer::SdfMethod method,
		renderer::SdfFormat format,
		int resolution,
		bool unsignedDistance,
		bool sliceInspector,
		int sliceAxis,
		int sliceViewMode,
		float slicePosition,
		renderer::PathTracerPipeline::DynamicObject dynObj,
		int dynRes,
		bool pauseDyn,
		bool useDynamicRef)
	{
		renderer::SceneDefinition configured = scene;
		configured.showTexturedMeshes = showTextured;
		configured.sdfMethod = method;
		configured.jfaVariant = renderer::JfaVariant::JfaPlus1;
		configured.sdfFormat = format;
		configured.sdfTextureResolution = resolution;
		configured.unsignedMeshDistance = unsignedDistance;
		configured.realtimeSdfUpdate = false;
		configured.dynamicResolution = dynRes;

		pipeline.setScene(configured, sceneIndex);

		auto& cfg = pipeline.getConfig();
		cfg.enableSdf3DTexture = configured.enableSdf3DTexture;
		cfg.showTexturedMeshes = showTextured;
		cfg.showVolumeBounds = showBounds;
		cfg.sdfMethod = method;
		cfg.jfaVariant = renderer::JfaVariant::JfaPlus1;
		cfg.sdfFormat = format;
		cfg.sdfTextureResolution = resolution;
		cfg.sdfTextureWorldSize = configured.sdfTextureWorldSize;
		cfg.sdfTextureOffset = configured.sdfTextureOffset;
		cfg.sdfTextureMaterialId = configured.sdfTextureMaterialId;
		cfg.sdfModelPath = configured.sdfModelPath;
		cfg.autoFitSdfMesh = configured.autoFitSdfMesh;
		cfg.unsignedMeshDistance = unsignedDistance;
		cfg.realtimeSdfUpdate = false;
		cfg.enableSliceInspector = sliceInspector;
		cfg.sliceAxis = sliceAxis;
		cfg.sliceViewMode = sliceViewMode;
		cfg.slicePosition = slicePosition;
		cfg.dynamicObject = dynObj;
		cfg.dynamicResolution = dynRes;
		cfg.dynamicGridSize = configured.dynamicGridSize;
		cfg.pauseDynamicObject = pauseDyn;
		cfg.useDynamicReference = useDynamicRef;
		cfg.debugView = 0;
		cfg.atrousIterations = m_atrousIterations;
		cfg.maxFilterRadiusScale = (m_atrousIterations >= 4) ? 1.0f : 4.0f;
		cfg.temporalAlpha = renderer::PathTracerPipeline::Config::minViewerTemporalAlpha;
		cfg.maxHistoryFrames = 64;

		pipeline.restartDynamicExperiment();
		pipeline.resetAccumulation(true);
		pipeline.restartSampling(42);
	}

	void TrailerTimeline::warmUp(
		renderer::PathTracerPipeline& pipeline,
		const renderer::Camera& cam,
		const renderer::SceneDefinition& scene,
		int frames,
		double timeSec)
	{
		for (int i = 0; i < frames; ++i)
		{
			pipeline.render(cam, timeSec, scene, m_renderWidth, m_renderHeight);
		}
	}

	void TrailerTimeline::renderSubframes(
		renderer::PathTracerPipeline& pipeline,
		const renderer::Camera& cam,
		const renderer::SceneDefinition& scene,
		double timeSec,
		int overridePasses)
	{
		// Skip extra passes for deterministic 2D slice inspector views.
		const int basePasses = (overridePasses > 0) ? overridePasses : m_subframes;
		const int passes = pipeline.getConfig().enableSliceInspector ? 1 : basePasses;
		for (int s = 0; s < passes; ++s)
		{
			pipeline.render(cam, timeSec, scene, m_renderWidth, m_renderHeight);
		}
	}

	void TrailerTimeline::prepareShot(int shotIdx, double shotTimeSec)
	{
		std::cout << "[Trailer] Preparing shot " << shotIdx << " (" << m_shots[shotIdx].title << ")..." << std::endl;
		m_currentShot = shotIdx;
		m_currentSubShot = -1;
		m_dynClock = 0.0;

		using DynObj = renderer::PathTracerPipeline::DynamicObject;

		switch (shotIdx)
		{
		case 0: // Title card
		case 2: // 4-step pipeline walkthrough
		case 8: // Summary benchmark slide
		case 9: // End card
			break;

		case 1: // Sponza hero dolly -> split -> full pure SDF (kept identical to v2)
		{
			m_activeSceneA = m_baseScenes[5];
			m_activeSceneA.hasDynamicObject = true;
			m_activeSceneB = m_activeSceneA;
			resetPipelineForScene(m_pipelineA, m_activeSceneA, 5, true, false,
				renderer::SdfMethod::JfaVoxelShell, renderer::SdfFormat::R16F, 128, true,
				false, 1, 0, 0.5f, DynObj::MovingMesh, 48, true);
			resetPipelineForScene(m_pipelineB, m_activeSceneB, 5, false, true,
				renderer::SdfMethod::JfaVoxelShell, renderer::SdfFormat::R16F, 128, true,
				false, 1, 0, 0.5f, DynObj::MovingMesh, 48, true);
			applyCameraLookAt(m_camA, glm::vec3(-6.5f, 2.30f, 0.0f), glm::vec3(2.0f, 1.85f, 0.0f), 48.0f);
			warmUp(m_pipelineA, m_camA, m_activeSceneA, 44, 0.0);
			warmUp(m_pipelineB, m_camA, m_activeSceneB, 44, 0.0);
			m_pipelineA.getConfig().pauseDynamicObject = false;
			m_pipelineB.getConfig().pauseDynamicObject = false;
			break;
		}

		case 3: // Cross-section explainer (kept identical to v2)
		{
			m_activeSceneA = m_baseScenes[3];
			m_activeSceneB = m_baseScenes[3];
			resetPipelineForScene(m_pipelineA, m_activeSceneA, 3, false, true,
				renderer::SdfMethod::JfaVoxelShell, renderer::SdfFormat::R16F, 128, false,
				false, 1, 0, 0.5f, DynObj::MovingMesh, 48, true);
			resetPipelineForScene(m_pipelineB, m_activeSceneB, 3, false, false,
				renderer::SdfMethod::JfaVoxelShell, renderer::SdfFormat::R16F, 128, false,
				true, 1, 0, 0.26f, DynObj::MovingMesh, 48, true);
			const float ang = glm::radians(-8.0f);
			const glm::vec3 center = m_activeSceneA.sdfTextureOffset;
			const glm::vec3 pos = center + glm::vec3(5.9f * std::sin(ang), 0.72f, 5.9f * std::cos(ang));
			applyCameraLookAt(m_camA, pos, center, 42.0f);
			applyCameraLookAt(m_camB, pos, center, 42.0f);
			warmUp(m_pipelineA, m_camA, m_activeSceneA, 42, 0.0);
			warmUp(m_pipelineB, m_camB, m_activeSceneB, 2, 0.0);
			break;
		}

		case 4: // Model 1: Sponza (ExactBaseline vs JfaVoxelShell timing race)
		{
			m_activeSceneA = m_baseScenes[5];
			m_activeSceneA.hasDynamicObject = false;
			m_activeSceneA.showTexturedMeshes = false;
			m_activeSceneA.unsignedMeshDistance = true;

			m_activeSceneB = m_baseScenes[5];
			m_activeSceneB.hasDynamicObject = false;
			m_activeSceneB.showTexturedMeshes = true;
			m_activeSceneB.unsignedMeshDistance = true;

			resetPipelineForScene(m_pipelineA, m_activeSceneA, 5, false, false,
				renderer::SdfMethod::JfaVoxelShell, renderer::SdfFormat::R32F, 128, true,
				false, 1, 0, 0.42f, DynObj::MovingMesh, 48, true);
			resetPipelineForScene(m_pipelineB, m_activeSceneB, 5, true, false,
				renderer::SdfMethod::JfaVoxelShell, renderer::SdfFormat::R32F, 128, true,
				false, 1, 0, 0.42f, DynObj::MovingMesh, 48, true);
			// Raise temporal alpha on the PBR view so moving sun shadows respond quickly.
			m_pipelineB.getConfig().temporalAlpha = 0.12f;

			// Start on the open central courtyard axis (z = 0), clear of walls and columns.
			applyCameraLookAt(m_camA, glm::vec3(-6.0f, 3.35f, 0.0f), glm::vec3(2.5f, 1.95f, 0.0f), 48.0f);
			warmUp(m_pipelineA, m_camA, m_activeSceneA, 44, 0.0);

			// Warm up the PBR pipeline at the parked camera pose where the crossfade begins.
			applyCameraLookAt(m_camA, glm::vec3(-4.8f, 3.05f, 0.0f), glm::vec3(2.5f, 1.95f, 0.0f), 48.0f);
			warmUp(m_pipelineB, m_camA, m_activeSceneB, 44, 0.0);

			applyCameraLookAt(m_camA, glm::vec3(-6.0f, 3.35f, 0.0f), glm::vec3(2.5f, 1.95f, 0.0f), 48.0f);
			break;
		}

		case 5: // Model 2: Suzanne 3-way (ExactBaseline vs JfaVoxelShell vs JfaGBufferSplat)
		{
			m_activeSceneA = m_baseScenes[3];
			m_activeSceneB = m_baseScenes[3];
			m_activeSceneC = m_baseScenes[3];
			resetPipelineForScene(m_pipelineA, m_activeSceneA, 3, false, false,
				renderer::SdfMethod::ExactBaseline, renderer::SdfFormat::R32F, 128, false,
				false, 1, 0, 0.45f, DynObj::MovingMesh, 48, true);
			resetPipelineForScene(m_pipelineB, m_activeSceneB, 3, false, false,
				renderer::SdfMethod::JfaVoxelShell, renderer::SdfFormat::R32F, 128, false,
				false, 1, 1, 0.45f, DynObj::MovingMesh, 48, true);
			resetPipelineForScene(m_pipelineC, m_activeSceneC, 3, false, false,
				renderer::SdfMethod::JfaGBufferSplat, renderer::SdfFormat::R32F, 128, false,
				false, 1, 1, 0.45f, DynObj::MovingMesh, 48, true);
			m_pipelineB.runReferenceComparison();
			m_pipelineC.runReferenceComparison();
			const float ang = glm::radians(-7.0f);
			const glm::vec3 center = m_activeSceneA.sdfTextureOffset;
			const glm::vec3 pos = center + glm::vec3(5.8f * std::sin(ang), 0.60f, 5.8f * std::cos(ang));
			applyCameraLookAt(m_camA, pos, center, 42.0f);
			warmUp(m_pipelineA, m_camA, m_activeSceneA, 42, 0.0);
			warmUp(m_pipelineB, m_camA, m_activeSceneB, 42, 0.0);
			warmUp(m_pipelineC, m_camA, m_activeSceneC, 42, 0.0);
			break;
		}

		case 6: // Dynamic MovingMesh: sunlit courtyard Live Camera vs Exact Reference (10 s)
		{
			m_activeSceneA = m_baseScenes[5];
			m_activeSceneA.hasDynamicObject = true;
			applySunlitSponzaLight(m_activeSceneA);
			m_activeSceneB = m_activeSceneA;
			resetPipelineForScene(m_pipelineA, m_activeSceneA, 5, true, true,
				renderer::SdfMethod::JfaVoxelShell, renderer::SdfFormat::R16F, 128, true,
				false, 1, 0, 0.5f, DynObj::MovingMesh, 48, false, false);
			resetPipelineForScene(m_pipelineB, m_activeSceneB, 5, true, false,
				renderer::SdfMethod::JfaVoxelShell, renderer::SdfFormat::R16F, 128, true,
				false, 1, 0, 0.5f, DynObj::MovingMesh, 48, false, true);

			// Fast-jump internal m_dynamicTime cleanly to 5.8 s (bright sunlit central courtyard pass).
			constexpr double startDynTime = 5.8;
			applyCameraLookAt(m_camA, glm::vec3(-6.3f, 2.55f, 0.25f), glm::vec3(-0.1f, 1.35f, -0.05f), 48.0f);
			m_pipelineA.render(m_camA, 0.0, m_activeSceneA, m_renderWidth, m_renderHeight);
			m_pipelineB.render(m_camA, 0.0, m_activeSceneB, m_renderWidth, m_renderHeight);
			m_pipelineA.render(m_camA, startDynTime, m_activeSceneA, m_renderWidth, m_renderHeight);
			m_pipelineB.render(m_camA, startDynTime, m_activeSceneB, m_renderWidth, m_renderHeight);

			// Pause briefly so SVGF and persistent seeds converge at the starting sunlit pose.
			m_pipelineA.getConfig().pauseDynamicObject = true;
			m_pipelineB.getConfig().pauseDynamicObject = true;
			warmUp(m_pipelineA, m_camA, m_activeSceneA, 44, startDynTime);
			warmUp(m_pipelineB, m_camA, m_activeSceneB, 44, startDynTime);
			m_pipelineA.getConfig().pauseDynamicObject = false;
			m_pipelineB.getConfig().pauseDynamicObject = false;
			m_dynClock = startDynTime;
			break;
		}

		case 7: // Model 3: Deforming Box (StretchingBox) — sunlit Live Camera only
		{
			m_activeSceneA = m_baseScenes[5];
			m_activeSceneA.hasDynamicObject = true;
			applySunlitSponzaLight(m_activeSceneA);
			m_activeSceneB = m_activeSceneA;
			resetPipelineForScene(m_pipelineA, m_activeSceneA, 5, true, false,
				renderer::SdfMethod::JfaVoxelShell, renderer::SdfFormat::R16F, 128, true,
				false, 1, 0, 0.5f, DynObj::StretchingBox, 48, true);
			resetPipelineForScene(m_pipelineB, m_activeSceneB, 5, false, true,
				renderer::SdfMethod::JfaVoxelShell, renderer::SdfFormat::R16F, 128, true,
				false, 1, 0, 0.5f, DynObj::StretchingBox, 48, true);
			applyCameraLookAt(m_camA, glm::vec3(-5.2f, 2.60f, 0.40f), glm::vec3(0.0f, 1.35f, -0.05f), 50.0f);
			warmUp(m_pipelineA, m_camA, m_activeSceneA, 44, 0.0);
			warmUp(m_pipelineB, m_camA, m_activeSceneB, 44, 0.0);
			m_pipelineA.getConfig().pauseDynamicObject = false;
			m_pipelineB.getConfig().pauseDynamicObject = false;
			break;
		}
		}

		// Fast-forward simulation clock when jumping straight to a keyframe inside dynamic shots.
		if (shotTimeSec > 0.01 && (shotIdx == 1 || shotIdx == 6 || shotIdx == 7))
		{
			const int simFrames = std::max(1, static_cast<int>(std::round(shotTimeSec * m_fps)));
			const double dt = 1.0 / static_cast<double>(m_fps);
			for (int i = 0; i < simFrames; ++i)
			{
				m_dynClock += dt;
				if (shotIdx == 6)
				{
					const float phase = 0.5f * static_cast<float>(m_dynClock);
					const float objX = 1.5f + 4.0f * std::sin(phase);
					const float st = static_cast<float>(i) / static_cast<float>(std::max(1, static_cast<int>(std::round(10.0 * m_fps))));
					const glm::vec3 camPos = lerpV(glm::vec3(-6.3f, 2.55f, 0.25f), glm::vec3(-5.4f, 2.45f, 0.20f), easeInOutCubic(st));
					const glm::vec3 target(lerpF(-0.1f, objX * 0.45f, 0.40f), 1.35f, -0.05f);
					applyCameraLookAt(m_camA, camPos, target, 48.0f);
				}
				m_pipelineA.render(m_camA, m_dynClock, m_activeSceneA, m_renderWidth, m_renderHeight);
				m_pipelineB.render(m_camA, m_dynClock, m_activeSceneB, m_renderWidth, m_renderHeight);
			}
		}
	}

	void TrailerTimeline::renderFrame(
		double globalTimeSec,
		TrailerCompositor& compositor,
		TrailerOverlay& overlay)
	{
		const int shotIdx = findShotIndex(globalTimeSec);
		const auto& shot = m_shots[shotIdx];
		const float localTime = static_cast<float>(std::max(0.0, globalTimeSec - shot.startSec));
		const float duration = static_cast<float>(shot.endSec - shot.startSec);
		const float u = clamp01(localTime / std::max(duration, 1e-4f));

		if (shotIdx != m_currentShot)
		{
			prepareShot(shotIdx, 0.0);
		}

		CompositeParams comp{};
		comp.time = static_cast<float>(globalTimeSec);
		comp.fade = 1.0f;
		comp.vignette = 0.14f;
		comp.zoom = 1.0f;

		const double dt = 1.0 / static_cast<double>(m_fps);
		m_dynClock += dt;

		const float edgeFade = clamp01(
			easeOutCubic(localTime / 0.80f)
			* (1.0f - easeInOutCubic((localTime - (duration - 0.80f)) / 0.80f)));

		switch (shotIdx)
		{
		case 0: // Opening Title Card
		{
			comp.mode = 0;
			comp.fade = clamp01(
				easeOutCubic(localTime / 0.85f)
				* (1.0f - easeInOutCubic((localTime - (duration - 0.85f)) / 0.85f)));
			compositor.renderComposite(comp, nullptr, nullptr);
			overlay.beginFrame();
			overlay.drawTitleCard(localTime, duration, m_musicCredit);
			overlay.endFrame();
			break;
		}

		case 1: // Sponza hero dolly -> split -> slider moves left -> full pure 3D SDF hold
		{
			const glm::vec3 camPos = lerpV(glm::vec3(-6.5f, 2.30f, 0.0f), glm::vec3(-5.1f, 2.22f, 0.0f), easeInOutCubic(u));
			const glm::vec3 target = lerpV(glm::vec3(2.0f, 1.85f, 0.0f), glm::vec3(3.0f, 1.85f, 0.0f), easeInOutCubic(u));
			applyCameraLookAt(m_camA, camPos, target, 48.0f);
			renderSubframes(m_pipelineA, m_camA, m_activeSceneA, m_dynClock);
			renderSubframes(m_pipelineB, m_camA, m_activeSceneB, m_dynClock);

			const bool inSplit = (localTime >= 3.5f && localTime < 7.5f);
			const bool fullSdf = (localTime >= 7.5f);
			float splitPos = 1.0f;
			if (localTime < 3.5f)
			{
				comp.mode = 1;
				comp.fade = edgeFade;
				compositor.renderComposite(comp, &m_pipelineA.getOutputTexture(), nullptr);
			}
			else if (inSplit)
			{
				if (localTime < 4.8f) splitPos = lerpF(1.0f, 0.50f, easeInOutCubic((localTime - 3.5f) / 1.3f));
				else if (localTime < 6.2f) splitPos = 0.50f;
				else splitPos = lerpF(0.50f, 0.0f, easeInOutCubic((localTime - 6.2f) / 1.3f));
				comp.mode = 2;
				comp.splitPos = splitPos;
				comp.fade = edgeFade;
				compositor.renderComposite(comp, &m_pipelineA.getOutputTexture(), &m_pipelineB.getOutputTexture());
			}
			else
			{
				comp.mode = 1;
				comp.fade = edgeFade;
				compositor.renderComposite(comp, &m_pipelineB.getOutputTexture(), nullptr);
			}

			overlay.beginFrame();
			if (inSplit)
			{
				const float ba = clamp01(easeOutCubic((localTime - 3.5f) / 0.35f) * (1.0f - easeOutCubic((localTime - 7.15f) / 0.35f)));
				overlay.drawTopSplitBadges(
					"PBR MESH + SDF SHADOWS",
					"PURE 3D SDF VOLUME + BOUNDS",
					splitPos, ba);
			}
			else if (fullSdf)
			{
				const float ba = clamp01(easeOutCubic((localTime - 7.5f) / 0.35f) * (1.0f - easeOutCubic((localTime - 11.4f) / 0.4f)));
				overlay.drawTopSplitBadges("", "PURE 3D SDF VOLUME + BOUNDS", 0.0f, ba);
			}

			if (localTime < 7.4f)
			{
				const float ltA = lowerThirdAlpha(localTime, 7.4f, 0.45f, 0.45f);
				overlay.drawLowerThird(
					"01 · THE GOAL",
					"Interactive Lighting with Volumetric Distance Fields",
					"Crytek Sponza (262,266 tris)  ·  PBR + 128³ SDF: 5.08 ms (197 FPS eq. at 960×540)",
					ltA,
					(1.0f - ltA) * 18.0f);
			}
			else
			{
				const float ltA = lowerThirdAlpha(localTime - 7.4f, duration - 7.4f, 0.35f, 0.50f);
				overlay.drawLowerThird(
					"01 · UNDER THE HOOD",
					"128³ Distance Volume Powers Shadows & Indirect Rays",
					"Pure SDF mode: 3.44 ms (291 FPS eq. at 960×540)  ·  PBR mesh keeps fine visual detail",
					ltA,
					(1.0f - ltA) * 18.0f);
			}
			overlay.endFrame();
			break;
		}

		case 2: // 4-step pipeline walkthrough synced with GLSL 2D JFA+1 animation
		{
			const float jfaPhase = clamp01(localTime / duration);
			const float gX0 = 1060.0f;
			const float gX1 = 1760.0f;
			const float gY0 = 200.0f;
			const float gY1 = 900.0f;

			comp.mode = 4;
			comp.jfaPhase = jfaPhase;
			comp.rectB = glRectFromImGui(gX0, gY0, gX1, gY1, 1920, 1080);
			comp.fade = edgeFade;
			compositor.renderComposite(comp, nullptr, nullptr);

			overlay.beginFrame();
			overlay.drawPipelineWalkthrough(localTime, duration, jfaPhase, edgeFade, gX0, gX1, gY0, gY1);
			overlay.endFrame();
			break;
		}

		case 3: // Cross-section explainer (3D Suzanne + projected cyan slice plane + 2D slice)
		{
			const float ang = glm::radians(lerpF(-8.0f, 8.0f, easeInOutCubic(u)));
			const glm::vec3 center = m_activeSceneA.sdfTextureOffset;
			const glm::vec3 pos = center + glm::vec3(5.9f * std::sin(ang), 0.72f, 5.9f * std::cos(ang));
			applyCameraLookAt(m_camA, pos, center, 42.0f);

			float slicePos = 0.50f;
			if (u < 0.42f) slicePos = lerpF(0.26f, 0.50f, easeInOutCubic(u / 0.42f));
			else if (u < 0.58f) slicePos = 0.50f;
			else slicePos = lerpF(0.50f, 0.72f, easeInOutCubic((u - 0.58f) / 0.42f));

			m_pipelineB.getConfig().sliceViewMode = 0;
			m_pipelineB.getConfig().slicePosition = slicePos;
			m_pipelineB.getConfig().sliceAxis = 1;

			renderSubframes(m_pipelineA, m_camA, m_activeSceneA, m_dynClock);
			renderSubframes(m_pipelineB, m_camB, m_activeSceneB, m_dynClock);

			const float padL = 88.0f;
			const float panelTop = 186.0f;
			const float panelH = 690.0f;
			const float rightW = panelH;
			const float gap = 48.0f;
			const float leftW = 1920.0f - padL * 2.0f - gap - rightW;
			const float leftX0 = padL;
			const float leftX1 = leftX0 + leftW;
			const float rightX0 = leftX1 + gap;
			const float rightX1 = rightX0 + rightW;

			const glm::vec4 rectA = glRectFromImGui(leftX0, panelTop, leftX1, panelTop + panelH, 1920, 1080);
			const glm::vec4 rectB = glRectFromImGui(rightX0, panelTop, rightX1, panelTop + panelH, 1920, 1080);
			const glm::vec4 uvCropA = computeAspectCrop(m_renderWidth, m_renderHeight, leftW / panelH);
			const glm::vec4 uvCropB = computeSliceSquareCrop(m_renderWidth, m_renderHeight);

			comp.mode = 3;
			comp.rectA = rectA;
			comp.rectB = rectB;
			comp.uvCropA = uvCropA;
			comp.uvCropB = uvCropB;
			comp.fade = edgeFade;
			compositor.renderComposite(comp, &m_pipelineA.getOutputTexture(), &m_pipelineB.getOutputTexture());

			overlay.beginFrame();
			overlay.drawTopBar(
				"02 · READING 2D CROSS-SECTIONS",
				"HORIZONTAL SLICE THROUGH SUZANNE (128³)",
				edgeFade);
			char sliceBadge[48];
			std::snprintf(sliceBadge, sizeof(sliceBadge), "Y = %.2f", slicePos);
			overlay.drawPanelHeader(leftX0 / 1920.0f, leftX1 / 1920.0f, 148.0f,
				"3D VOLUMETRIC SDF  (CUTTING PLANE)",
				"BOUNDS ON",
				edgeFade, true);
			overlay.drawPanelHeader(rightX0 / 1920.0f, rightX1 / 1920.0f, 148.0f,
				"2D CROSS-SECTION  (SIGNED DISTANCE)",
				sliceBadge, edgeFade, true);

			overlay.drawSlicePlaneOverlay(
				m_camA.cameraMatrix,
				m_activeSceneA.sdfTextureOffset,
				m_activeSceneA.sdfTextureWorldSize,
				slicePos,
				rectA,
				uvCropA,
				edgeFade);

			overlay.drawSliceLegendBar(936.0f, false, edgeFade);
			overlay.endFrame();
			break;
		}

		case 4: // Model 1: Sponza (262,266 tris) — ExactBaseline vs JfaVoxelShell timing race
		{
			const float camT = clamp01(localTime / 5.0f);
			const glm::vec3 camPos = lerpV(
				glm::vec3(-6.0f, 3.35f, 0.0f),
				glm::vec3(-4.8f, 3.05f, 0.0f),
				easeInOutCubic(camT));
			applyCameraLookAt(m_camA, camPos, glm::vec3(2.5f, 1.95f, 0.0f), 48.0f);

			const float texBlend = easeInOutCubic(clamp01((localTime - 5.0f) / 1.2f));
			const float lt = clamp01((localTime - 5.8f) / 6.2f);
			const float sx = (lt < 0.45f)
				? lerpF(0.14f, -0.32f, easeInOutCubic(lt / 0.45f))
				: lerpF(-0.32f, 0.36f, easeInOutCubic((lt - 0.45f) / 0.55f));
			const float sz = (lt < 0.50f)
				? lerpF(0.14f, -0.36f, easeInOutCubic(lt / 0.50f))
				: lerpF(-0.36f, 0.34f, easeInOutCubic((lt - 0.50f) / 0.50f));
			const glm::vec3 sunDir = glm::normalize(glm::vec3(sx, 0.86f, sz));
			const float sunIntensity = lerpF(4.6f, 5.2f, texBlend);
			if (!m_activeSceneA.lights.empty())
			{
				m_activeSceneA.lights[0].direction = sunDir;
				m_activeSceneA.lights[0].color = glm::vec4(1.0f, 0.93f, 0.80f, sunIntensity);
			}
			if (!m_activeSceneB.lights.empty())
			{
				m_activeSceneB.lights[0].direction = sunDir;
				m_activeSceneB.lights[0].color = glm::vec4(1.0f, 0.93f, 0.80f, sunIntensity);
			}

			m_pipelineA.getConfig().enableSliceInspector = false;
			m_pipelineB.getConfig().enableSliceInspector = false;
			if (texBlend < 0.999f)
			{
				renderSubframes(m_pipelineA, m_camA, m_activeSceneA, m_dynClock);
			}
			if (texBlend > 0.001f)
			{
				renderSubframes(m_pipelineB, m_camA, m_activeSceneB, m_dynClock, std::max(m_subframes, 4));
			}

			const float x0A = 72.0f;
			const float x1A = 1140.0f;
			const float panelTop = 210.0f;
			const float panelH = 600.0f;

			comp.mode = 3;
			comp.rectA = glRectFromImGui(x0A, panelTop, x1A, panelTop + panelH, 1920, 1080);
			comp.rectB = glm::vec4(0.0f);
			comp.uvCropA = computeAspectCrop(m_renderWidth, m_renderHeight, (x1A - x0A) / panelH);
			comp.panelABlend = texBlend;
			comp.fade = edgeFade;
			compositor.renderComposite(comp, &m_pipelineA.getOutputTexture(), &m_pipelineB.getOutputTexture());

			overlay.beginFrame();
			overlay.drawTopBar(
				"03 · MODEL 1: CRYTEK SPONZA (262,266 TRIS)",
				"EXACT BASELINE vs TRIANGLE SHELL (128³)",
				edgeFade);
			if (texBlend >= 0.5f)
			{
				overlay.drawPanelHeader(x0A / 1920.0f, x1A / 1920.0f, 170.0f,
					"PBR MESH + JfaVoxelShell SHADOWS",
					"DYNAMIC SUN SWEEP",
					edgeFade, true);
			}
			else
			{
				overlay.drawPanelHeader(x0A / 1920.0f, x1A / 1920.0f, 170.0f,
					"JfaVoxelShell  ·  PURE 3D SDF ATRIUM",
					"128³ UNSIGNED (17.74 ms)",
					edgeFade, true);
			}
			overlay.drawSponzaTimingRace(localTime, 1196.0f, 1848.0f, 210.0f, 810.0f, edgeFade);
			overlay.drawCenteredCaption(
				"JfaVoxelShell finishes in 21.19 ms (signed) / 17.74 ms (unsigned) vs. 10,030 ms / 4,304 ms Exact*",
				910.0f,
				edgeFade);
			overlay.endFrame();
			break;
		}

		case 5: // Model 2: Suzanne 3-way (5A 3D, 5B 2D error)
		{
			const float x0[3] = { 64.0f, 680.0f, 1296.0f };
			const float x1[3] = { 624.0f, 1240.0f, 1856.0f };
			const float panelTop = 176.0f;
			const float panelSize = 560.0f;
			const float switchFade = (localTime < 4.0f)
				? (1.0f - easeInOutCubic((localTime - 3.65f) / 0.35f))
				: easeOutCubic((localTime - 4.0f) / 0.35f);
			const float contentAlpha = edgeFade * switchFade;

			if (localTime < 4.0f)
			{
				const float st = localTime / 4.0f;
				const float ang = glm::radians(lerpF(-7.0f, 7.0f, easeInOutCubic(st)));
				const glm::vec3 center = m_activeSceneA.sdfTextureOffset;
				const glm::vec3 pos = center + glm::vec3(5.8f * std::sin(ang), 0.60f, 5.8f * std::cos(ang));
				applyCameraLookAt(m_camA, pos, center, 42.0f);

				m_pipelineA.getConfig().enableSliceInspector = false;
				m_pipelineB.getConfig().enableSliceInspector = false;
				m_pipelineC.getConfig().enableSliceInspector = false;
				renderSubframes(m_pipelineA, m_camA, m_activeSceneA, m_dynClock);
				renderSubframes(m_pipelineB, m_camA, m_activeSceneB, m_dynClock);
				renderSubframes(m_pipelineC, m_camA, m_activeSceneC, m_dynClock);

				const glm::vec4 crop = computeAspectCrop(m_renderWidth, m_renderHeight, 1.0f);

				comp.mode = 5;
				comp.rectA = glRectFromImGui(x0[0], panelTop, x1[0], panelTop + panelSize, 1920, 1080);
				comp.rectB = glRectFromImGui(x0[1], panelTop, x1[1], panelTop + panelSize, 1920, 1080);
				comp.rectC = glRectFromImGui(x0[2], panelTop, x1[2], panelTop + panelSize, 1920, 1080);
				comp.uvCropA = crop;
				comp.uvCropB = crop;
				comp.uvCropC = crop;
				comp.fade = contentAlpha;
				compositor.renderComposite(comp,
					&m_pipelineA.getOutputTexture(),
					&m_pipelineB.getOutputTexture(),
					&m_pipelineC.getOutputTexture());

				overlay.beginFrame();
				overlay.drawTopBar(
					"03 · MODEL 2: SUZANNE (3,936 TRIS)",
					"EXACT vs TRIANGLE SHELL vs 6-VIEW ATLAS (128³)",
					edgeFade);
				overlay.drawPanelHeader(x0[0] / 1920.0f, x1[0] / 1920.0f, 138.0f, "EXACT BASELINE", "REF", contentAlpha, true);
				overlay.drawPanelHeader(x0[1] / 1920.0f, x1[1] / 1920.0f, 138.0f,
					"JfaVoxelShell", "MAE 0.008 Δx", contentAlpha, true);
				overlay.drawPanelHeader(x0[2] / 1920.0f, x1[2] / 1920.0f, 138.0f,
					"6-VIEW ATLAS", "MAE 0.035 Δx", contentAlpha, false);
				overlay.drawTripleTimeBars(x0, x1, 768.0f, localTime / 1.4f, edgeFade);
				overlay.drawCenteredCaption(
					"All three produce similar exterior silhouettes — cross-sections reveal concave interior differences",
					912.0f,
					contentAlpha);
				overlay.endFrame();
			}
			else
			{
				const float st = (localTime - 4.0f) / 8.0f;
				const float slicePos = lerpF(0.45f, 0.56f, easeInOutCubic(st));
				m_pipelineA.getConfig().enableSliceInspector = true;
				m_pipelineA.getConfig().sliceAxis = 1;
				m_pipelineA.getConfig().sliceViewMode = 0;
				m_pipelineA.getConfig().slicePosition = slicePos;
				m_pipelineB.getConfig().enableSliceInspector = true;
				m_pipelineB.getConfig().sliceAxis = 1;
				m_pipelineB.getConfig().sliceViewMode = 1;
				m_pipelineB.getConfig().slicePosition = slicePos;
				m_pipelineC.getConfig().enableSliceInspector = true;
				m_pipelineC.getConfig().sliceAxis = 1;
				m_pipelineC.getConfig().sliceViewMode = 1;
				m_pipelineC.getConfig().slicePosition = slicePos;

				renderSubframes(m_pipelineA, m_camA, m_activeSceneA, m_dynClock);
				renderSubframes(m_pipelineB, m_camA, m_activeSceneB, m_dynClock);
				renderSubframes(m_pipelineC, m_camA, m_activeSceneC, m_dynClock);

				const glm::vec4 sqCrop = computeSliceSquareCrop(m_renderWidth, m_renderHeight);

				comp.mode = 5;
				comp.rectA = glRectFromImGui(x0[0], panelTop, x1[0], panelTop + panelSize, 1920, 1080);
				comp.rectB = glRectFromImGui(x0[1], panelTop, x1[1], panelTop + panelSize, 1920, 1080);
				comp.rectC = glRectFromImGui(x0[2], panelTop, x1[2], panelTop + panelSize, 1920, 1080);
				comp.uvCropA = sqCrop;
				comp.uvCropB = sqCrop;
				comp.uvCropC = sqCrop;
				comp.fade = contentAlpha;
				compositor.renderComposite(comp,
					&m_pipelineA.getOutputTexture(),
					&m_pipelineB.getOutputTexture(),
					&m_pipelineC.getOutputTexture());

				overlay.beginFrame();
				char badge[48];
				std::snprintf(badge, sizeof(badge), "Y = %.2f", slicePos);
				overlay.drawTopBar(
					"03 · MODEL 2: SUZANNE  ·  GROUND TRUTH vs |ERROR|",
					badge, edgeFade);
				overlay.drawPanelHeader(x0[0] / 1920.0f, x1[0] / 1920.0f, 138.0f,
					"EXACT (ISOLINES)", "GROUND TRUTH", contentAlpha, true);
				overlay.drawPanelHeader(x0[1] / 1920.0f, x1[1] / 1920.0f, 138.0f,
					"|SHELL − EXACT|", "MAE 0.0080 Δx", contentAlpha, true);
				overlay.drawPanelHeader(x0[2] / 1920.0f, x1[2] / 1920.0f, 138.0f,
					"|6-VIEW − EXACT|", "MAE 0.0351 Δx", contentAlpha, false);
				overlay.drawTripleTimeBars(x0, x1, 768.0f, 1.0f, edgeFade);
				overlay.drawErrorColorbar(560.0f, 1120.0f, 888.0f, contentAlpha);
				overlay.drawCenteredCaption(
					"JfaVoxelShell closely approximates Exact (MAE 0.008 Δx, 18.1× faster)  ·  6-view atlas misses occluded eye sockets",
					972.0f,
					contentAlpha);
				overlay.endFrame();
			}
			break;
		}

		case 6: // Dynamic MovingMesh: Live Camera vs Exact Reference (10 s, sunlit floor shadows!)
		{
			const float phase = 0.5f * static_cast<float>(m_dynClock);
			const float objX = 1.5f + 4.0f * std::sin(phase);
			const glm::vec3 camPos = lerpV(glm::vec3(-6.3f, 2.55f, 0.25f), glm::vec3(-5.4f, 2.45f, 0.20f), easeInOutCubic(u));
			const glm::vec3 target(lerpF(-0.1f, objX * 0.45f, 0.40f), 1.35f, -0.05f);
			applyCameraLookAt(m_camA, camPos, target, 48.0f);
			m_pipelineA.getConfig().showVolumeBounds = (localTime >= 2.0f && localTime <= 8.5f);
			renderSubframes(m_pipelineA, m_camA, m_activeSceneA, m_dynClock);
			renderSubframes(m_pipelineB, m_camA, m_activeSceneB, m_dynClock);

			float splitPos = 0.50f;
			if (u < 0.30f) splitPos = lerpF(0.84f, 0.16f, easeInOutCubic(u / 0.30f));
			else if (u < 0.65f) splitPos = lerpF(0.16f, 0.84f, easeInOutCubic((u - 0.30f) / 0.35f));
			else splitPos = lerpF(0.84f, 0.50f, easeInOutCubic((u - 0.65f) / 0.35f));

			comp.mode = 2;
			comp.splitPos = splitPos;
			comp.fade = edgeFade;
			compositor.renderComposite(comp, &m_pipelineA.getOutputTexture(), &m_pipelineB.getOutputTexture());

			overlay.beginFrame();
			overlay.drawTopSplitBadges(
				"LIVE CAMERA CAPTURE  (0.281 ms)",
				"EXACT 48³ REFERENCE SHADOWS",
				splitPos,
				clamp01(easeOutCubic(localTime / 0.35f)));
			const float ltA = lowerThirdAlpha(localTime, duration, 0.4f, 0.5f);
			overlay.drawLowerThird(
				"04 · DYNAMIC RIGID MESH  ·  MOVING SUZANNE (48³ GL_R16F)",
				"Live Camera Capture Replicates Exact Shadows in 0.281 ms",
				"1.68% of 60 FPS budget  ·  Persistent local seeds skip JFA in 89.9% of Cycle 2 frames",
				ltA,
				(1.0f - ltA) * 16.0f);
			overlay.endFrame();
			break;
		}

		case 7: // Model 3: Deforming Box (StretchingBox) — Live Camera Only
		{
			const glm::vec3 camPos = lerpV(glm::vec3(-5.2f, 2.60f, 0.40f), glm::vec3(-4.5f, 2.48f, 0.32f), easeInOutCubic(u));
			applyCameraLookAt(m_camA, camPos, glm::vec3(0.0f, 1.35f, -0.05f), 50.0f);
			renderSubframes(m_pipelineA, m_camA, m_activeSceneA, m_dynClock, m_boxSubframes);
			renderSubframes(m_pipelineB, m_camA, m_activeSceneB, m_dynClock, m_boxSubframes);

			const bool inWipe = (localTime >= 3.5f);
			float splitPos = 1.0f;
			if (localTime < 3.5f)
			{
				comp.mode = 1;
				comp.fade = edgeFade;
				compositor.renderComposite(comp, &m_pipelineA.getOutputTexture(), nullptr);
			}
			else if (localTime < 7.4f)
			{
				if (localTime < 5.0f) splitPos = lerpF(1.0f, 0.46f, easeInOutCubic((localTime - 3.5f) / 1.5f));
				else if (localTime < 6.2f) splitPos = 0.46f;
				else splitPos = lerpF(0.46f, 0.0f, easeInOutCubic((localTime - 6.2f) / 1.2f));
				comp.mode = 2;
				comp.splitPos = splitPos;
				comp.fade = edgeFade;
				compositor.renderComposite(comp, &m_pipelineA.getOutputTexture(), &m_pipelineB.getOutputTexture());
			}
			else
			{
				splitPos = 0.0f;
				comp.mode = 1;
				comp.fade = edgeFade;
				compositor.renderComposite(comp, &m_pipelineB.getOutputTexture(), nullptr);
			}

			overlay.beginFrame();
			if (inWipe)
			{
				const float ba = clamp01(easeOutCubic((localTime - 3.5f) / 0.35f) * (1.0f - easeOutCubic((localTime - 9.4f) / 0.40f)));
				overlay.drawTopSplitBadges(
					"PBR MESH + DYNAMIC SHADOW",
					"LIVE 48³ SDF VOLUME + BOUNDS",
					splitPos, ba);
			}
			overlay.drawLiveCameraOnlyCard(1320.0f, 1856.0f, 132.0f, edgeFade);
			const float ltA = lowerThirdAlpha(localTime, duration, 0.4f, 0.55f);
			overlay.drawLowerThird(
				"04 · MODEL 3: DEFORMING OCCLUDER (StretchingBox)",
				"Live Camera G-Buffer Tracks Per-Frame Deformation",
				"JfaCameraGBuffer 48³ GL_R16F  ·  0.194 ms median (reuses field during holds)",
				ltA,
				(1.0f - ltA) * 18.0f);
			overlay.endFrame();
			break;
		}

		case 8: // Quantitative summary & method selection slide
		{
			comp.mode = 0;
			comp.fade = easeOutCubic(localTime / 0.80f);
			compositor.renderComposite(comp, nullptr, nullptr);
			overlay.beginFrame();
			overlay.drawBenchmarkSlide(localTime, duration, edgeFade);
			overlay.endFrame();
			break;
		}

		case 9: // End card & credits
		{
			comp.mode = 0;
			comp.fade = 1.0f - easeInOutCubic((localTime - (duration - 1.2f)) / 1.2f);
			compositor.renderComposite(comp, nullptr, nullptr);
			overlay.beginFrame();
			overlay.drawEndCard(localTime, duration, m_musicCredit);
			if (localTime > duration - 1.2f)
			{
				overlay.drawCornerFade(easeInOutCubic((localTime - (duration - 1.2f)) / 1.2f));
			}
			overlay.endFrame();
			break;
		}
		}
	}

	void TrailerTimeline::writeCueSheet(const std::string& path) const
	{
		std::ofstream out(path);
		if (!out)
		{
			throw std::runtime_error("Cannot write cue sheet: " + path);
		}
		out << "# Trailer Music Cue Sheet (120 BPM)\n\n";
		out << "- **Total duration**: 96.0 s (192 beats, 48 bars in 4/4)\n";
		out << "- **Bar length**: 2.0 s | **Beat length**: 0.5 s\n";
		out << "- **Output**: `out/damaca_Trailer.mp4` (1920x1080, " << m_fps << " fps, silent H.264)\n\n";
		out << "| Shot | Start (s) | End (s) | Bars | Beats | Visual Action |\n";
		out << "| :--- | ---: | ---: | :---: | :---: | :--- |\n";
		for (const auto& shot : m_shots)
		{
			const int startBar = static_cast<int>(std::round(shot.startSec / kBarSec)) + 1;
			const int endBar = static_cast<int>(std::round(shot.endSec / kBarSec));
			const int startBeat = static_cast<int>(std::round(shot.startSec * (kBpm / 60.0))) + 1;
			const int endBeat = static_cast<int>(std::round(shot.endSec * (kBpm / 60.0)));
			out << "| " << shot.index << " — " << shot.title
				<< " | " << shot.startSec
				<< " | " << shot.endSec
				<< " | " << startBar << "–" << endBar
				<< " | " << startBeat << "–" << endBeat
				<< " | " << shot.cueNote << " |\n";
		}
		out << "\n## Key Sync Hits\n\n";
		out << "- **4.0 s (Bar 3, Beat 9)**: Cut into Sponza atrium hero dolly.\n";
		out << "- **7.5–11.5 s**: Split wipe pauses at 50%, slides left to 0%, holds pure 128^3 SDF Sponza (11.5–16.0 s).\n";
		out << "- **16.0 s (Bar 9, Beat 33)**: 4-step Mesh-to-SDF walkthrough & 7-pass 64x64 JFA+1 animation.\n";
		out << "- **26.0 s (Bar 14, Beat 53)**: Suzanne 2D cross-section explainer with 3D cutting plane.\n";
		out << "- **34.0 s (Bar 18, Beat 69)**: Model 1 (Sponza, open courtyard axis) real-time 1:1 timing race.\n";
		out << "- **39.0 s**: Camera stops; pure 3D SDF crossfades to textured PBR with sweeping skylight sun.\n";
		out << "- **44.0 s**: ExactBaseline real-time clock hits 10,030 ms (473.4× slower than JfaVoxelShell).\n";
		out << "- **46.0 s (Bar 24, Beat 93)**: Shot 5A — Model 2 (Suzanne) 3-way 3D comparison.\n";
		out << "- **50.0 s (Bar 26, Beat 101)**: Shot 5B — Model 2 (Suzanne) 3-way 2D error heatmaps.\n";
		out << "- **58.0 s (Bar 30, Beat 117)**: Sunlit MovingMesh (10 s) Live Camera vs Exact Reference shadows.\n";
		out << "- **68.0 s (Bar 35, Beat 137)**: Model 3 (StretchingBox) Live Camera G-Buffer.\n";
		out << "- **78.0 s (Bar 40, Beat 157)**: 3-method benchmark chart, 4 method verdict cards & VRAM trade-off.\n";
		out << "- **90.0 s (Bar 46, Beat 181)**: End title and credits.\n";
		out << "- **94.8–96.0 s**: Final fade to black.\n";
	}
} // namespace trailer
