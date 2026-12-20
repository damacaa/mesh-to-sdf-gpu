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
		int boxSubframes,
		Language lang)
		: m_outWidth(outWidth)
		, m_outHeight(outHeight)
		, m_renderWidth(renderWidth)
		, m_renderHeight(renderHeight)
		, m_fps(fps)
		, m_subframes(std::max(1, subframes))
		, m_atrousIterations(std::clamp(atrousIterations, 0, 5))
		, m_boxSubframes((boxSubframes > 0) ? boxSubframes : m_subframes)
		, m_lang(lang)
		, m_musicCredit(musicCredit)
		, m_baseScenes(renderer::getPredefinedScenes())
		, m_pipelineA(makeBaseConfig(renderWidth, renderHeight, m_atrousIterations), shadersRoot, assetsRoot)
		, m_pipelineB(makeBaseConfig(renderWidth, renderHeight, m_atrousIterations), shadersRoot, assetsRoot)
		, m_pipelineC(makeBaseConfig(renderWidth, renderHeight, m_atrousIterations), shadersRoot, assetsRoot)
	{
		m_shots = {
			{ 0, "title",
			  tr("Opening Title Card", "Portada inicial"),
			  0.0, 4.0,
			  tr("Dark academic title card with drifting SDF isolines.",
			     "Portada académica oscura con isolíneas SDF animadas.") },
			{ 1, "sponza_hero",
			  tr("Sponza Hero -> Split -> Full SDF", "Sponza: PBR -> división -> SDF puro"),
			  4.0, 18.0,
			  tr("PBR Sponza with moving Suzanne; wipe pauses at 50%, moves left to 0%, holds full pure 3D SDF.",
			     "Sponza PBR con Suzanne móvil; la cortina se detiene al 50 %, se mueve a la izquierda y muestra el SDF 3D puro.") },
			{ 2, "pipeline",
			  tr("How It Works: Mesh to SDF (JFA+1)", "Cómo funciona: de malla a SDF (JFA+1)"),
			  18.0, 28.0,
			  tr("4-step pipeline diagram synced with procedural 2D JFA+1 voxel grid.",
			     "Diagrama de 4 pasos sincronizado con la rejilla 2D procedural de JFA+1.") },
			{ 3, "slice_explainer",
			  tr("Understanding 2D Cross-Sections", "Inspector de cortes 2D"),
			  28.0, 36.0,
			  tr("3D Suzanne with projected cyan cutting plane paired with live 2D slice and legend.",
			     "Suzanne 3D con plano de corte cian proyectado junto al corte 2D y su leyenda.") },
			{ 4, "sponza_compare",
			  tr("Model 1: Sponza (Exact vs Shell)", "Modelo 1: Sponza (Exact vs Shell)"),
			  36.0, 48.0,
			  tr("Real-time wall-clock race: JfaVoxelShell (21.19 ms) vs ExactBaseline (10.03 s); pure SDF fades to textured PBR with moving sun.",
			     "Carrera en tiempo real: JfaVoxelShell (21,19 ms) frente a ExactBaseline (10,03 s); transición a malla PBR con barrido solar.") },
			{ 5, "suzanne_3way",
			  tr("Model 2: Suzanne (3-Way Compare)", "Modelo 2: Suzanne (comparativa triple)"),
			  48.0, 60.0,
			  tr("ExactBaseline vs JfaVoxelShell vs JfaGBufferSplat in 3D and 2D error heatmaps with time bars.",
			     "ExactBaseline frente a JfaVoxelShell y JfaGBufferSplat en 3D y mapas de error 2D con barras de tiempo.") },
			{ 6, "moving_mesh",
			  tr("Live Camera vs Exact (MovingMesh)", "Captura desde cámara frente a exacta (MovingMesh)"),
			  60.0, 70.0,
			  tr("Sunlit 10 s MovingMesh pass showing Suzanne and her soft shadow across the entire courtyard.",
			     "Recorrido iluminado de 10 s de MovingMesh con Suzanne y su sombra suave sobre el atrio.") },
			{ 7, "box_compare",
			  tr("Model 3: Deforming Box (Live G-Buffer)", "Modelo 3: Oclusor deformable (G-Buffer de cámara)"),
			  70.0, 80.0,
			  tr("Full 8 s vertex deformation cycle with sunlit shadow and live camera G-buffer callout.",
			     "Ciclo de deformación de 8 s con sombra iluminada y tarjeta de coste del G-Buffer de cámara.") },
			{ 8, "summary",
			  tr("Benchmark Summary & Method Guide", "Resumen y guía de selección"),
			  80.0, 90.0,
			  tr("Log-scale GPU build times (incl. 12-tri cube) and 3 method selection cards.",
			     "Tiempos medianos en GPU (escala logarítmica, incl. cubo de 12 triángulos) y 3 tarjetas de selección.") },
			{ 9, "credits",
			  tr("End Card and Credits", "Portada final y créditos"),
			  90.0, 96.0,
			  tr("Thesis title, author, stack, repository, third-party credits, fade to black.",
			     "Título del TFM, autor, tecnologías, repositorio, recursos de terceros y fundido a negro.") },
		};

		m_keyframes = {
			{ 40.0, "01_sponza_race_3d.png" },
			{ 46.8, "02_sponza_race_pbr_sun.png" },
			{ 50.5, "03_suzanne_3way_3d.png" },
			{ 56.5, "04_suzanne_3way_err.png" },
			{ 61.5, "05_moving_shadow_early.png" },
			{ 64.5, "06_moving_shadow_turn.png" },
			{ 68.0, "07_moving_shadow_late.png" },
			{ 72.0, "08_box_shadow_pbr.png" },
			{ 75.5, "09_box_shadow_wipe.png" },
			{ 77.8, "10_box_full_sdf.png" },
			{ 86.0, "11_summary.png" },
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

			applyCameraLookAt(m_camA, glm::vec3(-6.2f, 2.30f, 0.0f), glm::vec3(2.2f, 1.90f, 0.0f), 48.0f);
			warmUp(m_pipelineA, m_camA, m_activeSceneA, 44, 0.0);

			// Warm up the PBR pipeline at the parked camera pose where the crossfade begins.
			applyCameraLookAt(m_camA, glm::vec3(-5.0f, 2.25f, 0.0f), glm::vec3(2.2f, 1.90f, 0.0f), 48.0f);
			warmUp(m_pipelineB, m_camA, m_activeSceneB, 44, 0.0);
			applyCameraLookAt(m_camA, glm::vec3(-6.2f, 2.30f, 0.0f), glm::vec3(2.2f, 1.90f, 0.0f), 48.0f);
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

			const bool inSplit = (localTime >= 4.0f && localTime < 8.5f);
			const bool fullSdf = (localTime >= 8.5f);
			float splitPos = 1.0f;
			if (localTime < 4.0f)
			{
				comp.mode = 1;
				comp.fade = edgeFade;
				compositor.renderComposite(comp, &m_pipelineA.getOutputTexture(), nullptr);
			}
			else if (inSplit)
			{
				if (localTime < 5.5f) splitPos = lerpF(1.0f, 0.50f, easeInOutCubic((localTime - 4.0f) / 1.5f));
				else if (localTime < 7.0f) splitPos = 0.50f;
				else splitPos = lerpF(0.50f, 0.0f, easeInOutCubic((localTime - 7.0f) / 1.5f));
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
				const float ba = clamp01(easeOutCubic((localTime - 4.0f) / 0.35f) * (1.0f - easeOutCubic((localTime - 8.15f) / 0.35f)));
				overlay.drawTopSplitBadges(
					tr("PBR MESH + SDF SHADOWS", "MALLA PBR + SOMBRAS SDF"),
					tr("PURE 3D SDF VOLUME + BOUNDS", "VOLUMEN SDF 3D PURO + LÍMITES"),
					splitPos, ba);
			}
			else if (fullSdf)
			{
				const float ba = clamp01(easeOutCubic((localTime - 8.5f) / 0.35f) * (1.0f - easeOutCubic((localTime - 13.6f) / 0.4f)));
				overlay.drawTopSplitBadges("", tr("PURE 3D SDF VOLUME + BOUNDS", "VOLUMEN SDF 3D PURO + LÍMITES"), 0.0f, ba);
			}

			if (localTime < 8.4f)
			{
				const float ltA = lowerThirdAlpha(localTime, 8.4f, 0.45f, 0.45f);
				overlay.drawLowerThird(
					tr("01 · THE GOAL", "01 · EL OBJETIVO"),
					tr("Real-Time Lighting with Volumetric Distance Fields", "Iluminación global interactiva con campos de distancia"),
					tr("Crytek Sponza (262,266 tris)  ·  128³ static SDF + 48³ dynamic volume",
					   "Crytek Sponza (262 266 tris)  ·  SDF estático 128³ + volumen dinámico 48³"),
					ltA,
					(1.0f - ltA) * 18.0f);
			}
			else
			{
				const float ltA = lowerThirdAlpha(localTime - 8.4f, duration - 8.4f, 0.35f, 0.50f);
				overlay.drawLowerThird(
					tr("01 · UNDER THE HOOD", "01 · TRAZADO SOBRE VOLUMEN"),
					tr("Entire Scene Traced from 3D Distance Textures", "Escena completa trazada sobre texturas 3D de distancia"),
					tr("5.08 ms GPU (197 FPS eq. at 960×540)  ·  1-SPP Path Tracing + SVGF",
					   "5,08 ms GPU (197 FPS eq. a 960×540)  ·  Path Tracing 1 SPP + SVGF"),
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
				tr("02 · READING 2D CROSS-SECTIONS", "02 · INSPECTOR DE CORTES 2D"),
				tr("HORIZONTAL SLICE THROUGH SUZANNE (128³)", "CORTE HORIZONTAL (XZ) DE SUZANNE (128³)"),
				edgeFade);
			char sliceBadge[48];
			std::snprintf(sliceBadge, sizeof(sliceBadge), "Y = %.2f", slicePos);
			localizeDecimal(sliceBadge);
			overlay.drawPanelHeader(leftX0 / 1920.0f, leftX1 / 1920.0f, 148.0f,
				tr("3D VOLUMETRIC SDF  (CUTTING PLANE)", "SDF VOLUMÉTRICO 3D  (PLANO DE CORTE)"),
				tr("BOUNDS ON", "LÍMITES ACT."),
				edgeFade, true);
			overlay.drawPanelHeader(rightX0 / 1920.0f, rightX1 / 1920.0f, 148.0f,
				tr("2D CROSS-SECTION  (SIGNED DISTANCE)", "CORTE 2D  (ISOLÍNEAS Y SIGNO)"),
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
			const glm::vec3 camPos = lerpV(glm::vec3(-6.2f, 2.30f, 0.0f), glm::vec3(-5.0f, 2.25f, 0.0f), easeInOutCubic(camT));
			applyCameraLookAt(m_camA, camPos, glm::vec3(2.2f, 1.90f, 0.0f), 48.0f);

			const float texBlend = easeInOutCubic(clamp01((localTime - 5.0f) / 1.4f));
			const float lt = clamp01((localTime - 6.0f) / 6.0f);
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
			comp.rectB = glm::vec4(0.0f); // Hide empty second panel; timing race renders in right column.
			comp.uvCropA = computeAspectCrop(m_renderWidth, m_renderHeight, (x1A - x0A) / panelH);
			comp.panelABlend = texBlend;
			comp.fade = edgeFade;
			compositor.renderComposite(comp, &m_pipelineA.getOutputTexture(), &m_pipelineB.getOutputTexture());

			overlay.beginFrame();
			overlay.drawTopBar(
				tr("03 · MODEL 1: CRYTEK SPONZA (262,266 TRIS)", "03 · MODELO 1: CRYTEK SPONZA (262 266 TRIS)"),
				tr("EXACT BASELINE vs TRIANGLE SHELL (128³)", "EXACT BASELINE vs VOXELIZACIÓN DE TRIÁNGULOS (128³)"),
				edgeFade);
			if (texBlend >= 0.5f)
			{
				overlay.drawPanelHeader(x0A / 1920.0f, x1A / 1920.0f, 170.0f,
					tr("PBR MESH + JfaVoxelShell SHADOWS", "MALLA PBR + SOMBRAS JfaVoxelShell"),
					tr("DYNAMIC SUN SWEEP", "BARRIDO SOLAR DINÁMICO"),
					edgeFade, true);
			}
			else
			{
				overlay.drawPanelHeader(x0A / 1920.0f, x1A / 1920.0f, 170.0f,
					tr("JfaVoxelShell  ·  PURE 3D SDF ATRIUM", "JfaVoxelShell  ·  ATRIO EN SDF 3D PURO"),
					tr("128³ UNSIGNED", "128³ SIN SIGNO"),
					edgeFade, true);
			}
			overlay.drawSponzaTimingRace(localTime, 1196.0f, 1848.0f, 210.0f, 810.0f, edgeFade);
			overlay.drawCenteredCaption(
				tr("Triangle shell finishes in 21.19 ms (signed) while ExactBaseline takes 10,030 ms on the same GPU",
				   "JfaVoxelShell termina en 21,19 ms (con signo) frente a 10 030 ms en ExactBaseline"),
				910.0f,
				edgeFade);
			overlay.endFrame();
			break;
		}

		case 5: // Model 2: Suzanne 3-way (ExactBaseline vs JfaVoxelShell vs JfaGBufferSplat)
		{
			const bool slicePhase = (localTime >= 4.0f);
			const float x0[3] = { 64.0f, 680.0f, 1296.0f };
			const float x1[3] = { 624.0f, 1240.0f, 1856.0f };

			if (!slicePhase)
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

				const float panelTop = 200.0f;
				const float panelH = 490.0f;
				const glm::vec4 crop = computeAspectCrop(m_renderWidth, m_renderHeight, 560.0f / panelH);

				comp.mode = 5;
				comp.rectA = glRectFromImGui(x0[0], panelTop, x1[0], panelTop + panelH, 1920, 1080);
				comp.rectB = glRectFromImGui(x0[1], panelTop, x1[1], panelTop + panelH, 1920, 1080);
				comp.rectC = glRectFromImGui(x0[2], panelTop, x1[2], panelTop + panelH, 1920, 1080);
				comp.uvCropA = crop;
				comp.uvCropB = crop;
				comp.uvCropC = crop;
				comp.fade = edgeFade;
				compositor.renderComposite(comp,
					&m_pipelineA.getOutputTexture(),
					&m_pipelineB.getOutputTexture(),
					&m_pipelineC.getOutputTexture());

				overlay.beginFrame();
				overlay.drawTopBar(
					tr("03 · MODEL 2: SUZANNE (3,936 TRIS)", "03 · MODELO 2: SUZANNE (3 936 TRIS)"),
					tr("EXACT vs TRIANGLE SHELL vs 6-VIEW ATLAS (128³)", "EXACT vs VOXELIZACIÓN vs ATLAS 6 VISTAS (128³)"),
					edgeFade);
				overlay.drawPanelHeader(x0[0] / 1920.0f, x1[0] / 1920.0f, 160.0f, "EXACT BASELINE", "REF", edgeFade, true);
				overlay.drawPanelHeader(x0[1] / 1920.0f, x1[1] / 1920.0f, 160.0f,
					tr("TRIANGLE SHELL", "JfaVoxelShell"),
					tr("MAE 0.008 Δx", "MAE 0,008 Δx"), edgeFade, true);
				overlay.drawPanelHeader(x0[2] / 1920.0f, x1[2] / 1920.0f, 160.0f,
					tr("6-VIEW ATLAS", "ATLAS 6 VISTAS"),
					tr("MAE 0.035 Δx", "MAE 0,035 Δx"), edgeFade, false);
				overlay.drawTripleTimeBars(x0, x1, 738.0f, localTime / 1.4f, edgeFade);
				overlay.drawCenteredCaption(
					tr("All three produce similar exterior silhouettes — cross-sections reveal concave interior differences",
					   "Los tres generan siluetas similares — los cortes 2D revelan diferencias en concavidades"),
					886.0f,
					edgeFade);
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

				const float panelTop = 176.0f;
				const float panelSize = 560.0f;
				const glm::vec4 sqCrop = computeSliceSquareCrop(m_renderWidth, m_renderHeight);

				comp.mode = 5;
				comp.rectA = glRectFromImGui(x0[0], panelTop, x1[0], panelTop + panelSize, 1920, 1080);
				comp.rectB = glRectFromImGui(x0[1], panelTop, x1[1], panelTop + panelSize, 1920, 1080);
				comp.rectC = glRectFromImGui(x0[2], panelTop, x1[2], panelTop + panelSize, 1920, 1080);
				comp.uvCropA = sqCrop;
				comp.uvCropB = sqCrop;
				comp.uvCropC = sqCrop;
				comp.fade = edgeFade;
				compositor.renderComposite(comp,
					&m_pipelineA.getOutputTexture(),
					&m_pipelineB.getOutputTexture(),
					&m_pipelineC.getOutputTexture());

				overlay.beginFrame();
				char badge[48];
				std::snprintf(badge, sizeof(badge), "Y = %.2f", slicePos);
				localizeDecimal(badge);
				overlay.drawTopBar(
					tr("03 · MODEL 2: SUZANNE  ·  GROUND TRUTH vs |ERROR|", "03 · MODELO 2: SUZANNE  ·  REFERENCIA vs |ERROR|"),
					badge, edgeFade);
				overlay.drawPanelHeader(x0[0] / 1920.0f, x1[0] / 1920.0f, 138.0f,
					tr("EXACT (ISOLINES)", "EXACT (ISOLÍNEAS)"),
					tr("GROUND TRUTH", "REFERENCIA"), edgeFade, true);
				overlay.drawPanelHeader(x0[1] / 1920.0f, x1[1] / 1920.0f, 138.0f,
					tr("|SHELL − EXACT|", "|JfaVoxelShell − EXACT|"),
					tr("MAE 0.0080 Δx", "MAE 0,0080 Δx"), edgeFade, true);
				overlay.drawPanelHeader(x0[2] / 1920.0f, x1[2] / 1920.0f, 138.0f,
					tr("|6-VIEW − EXACT|", "|ATLAS 6 VISTAS − EXACT|"),
					tr("MAE 0.0351 Δx", "MAE 0,0351 Δx"), edgeFade, false);
				overlay.drawTripleTimeBars(x0, x1, 768.0f, 1.0f, edgeFade);
				overlay.drawErrorColorbar(560.0f, 1120.0f, 888.0f, edgeFade);
				overlay.drawCenteredCaption(
					tr("Triangle shell matches Exact 18.1× faster  ·  6-view atlas misses concave eye sockets",
					   "JfaVoxelShell iguala la referencia 18,1× más rápido  ·  El atlas omite las cuencas oculares"),
					972.0f,
					edgeFade);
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
				tr("LIVE CAMERA CAPTURE  (0.281 ms · 89.9% Skipped)", "CAPTURA DESDE CÁMARA (0,281 ms · 89,9 % omitido)"),
				tr("EXACT 48³ REFERENCE SHADOWS", "SOMBRAS DE REFERENCIA EXACTA 48³"),
				splitPos,
				clamp01(easeOutCubic(localTime / 0.35f)));
			const float ltA = lowerThirdAlpha(localTime, duration, 0.4f, 0.5f);
			overlay.drawLowerThird(
				tr("04 · DYNAMIC RIGID MESH  ·  MOVING SUZANNE (48³ R16F)",
				   "04 · OBJETO MÓVIL (MovingMesh)  ·  SUZANNE (48³ GL_R16F)"),
				tr("Live Camera Capture Matches Exact Shadows at 0.281 ms",
				   "La captura desde cámara iguala las sombras exactas en 0,281 ms"),
				tr("1.68% of 60 FPS budget  ·  Persistent seeds skip 89.9% of propagation (Cycle 2)",
				   "1,68 % del frame budget (60 FPS)  ·  Semillas persistentes omiten el 89,9 % (ciclo 2)"),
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

			const bool inWipe = (localTime >= 3.5f && localTime < 8.4f);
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
			else if (localTime < 8.4f)
			{
				splitPos = 0.0f;
				comp.mode = 1;
				comp.fade = edgeFade;
				compositor.renderComposite(comp, &m_pipelineB.getOutputTexture(), nullptr);
			}
			else
			{
				comp.mode = 1;
				comp.fade = edgeFade;
				compositor.renderComposite(comp, &m_pipelineA.getOutputTexture(), nullptr);
			}

			overlay.beginFrame();
			if (inWipe)
			{
				const float ba = clamp01(easeOutCubic((localTime - 3.5f) / 0.35f) * (1.0f - easeOutCubic((localTime - 8.1f) / 0.30f)));
				overlay.drawTopSplitBadges(
					tr("PBR MESH + DYNAMIC SHADOW", "MALLA PBR + SOMBRA DINÁMICA"),
					tr("LIVE 48³ SDF VOLUME + BOUNDS", "VOLUMEN SDF 48³ DESDE CÁMARA + LÍMITES"),
					splitPos, ba);
			}
			overlay.drawLiveCameraOnlyCard(1360.0f, 1856.0f, 118.0f, edgeFade);
			const float ltA = lowerThirdAlpha(localTime, duration, 0.4f, 0.55f);
			overlay.drawLowerThird(
				tr("04 · MODEL 3: DEFORMING BOX (VERTEX SHADER)",
				   "04 · MODELO 3: OCLUSOR DEFORMABLE (StretchingBox)"),
				tr("Live Camera G-Buffer Tracks Per-Frame Deformation",
				   "El G-Buffer de cámara captura la deformación en cada fotograma"),
				tr("JfaCameraGBuffer 48³ R16F  ·  0.194 ms Median Rebuild (1.16% of 60 FPS Budget)",
				   "JfaCameraGBuffer 48³ GL_R16F  ·  Mediana de 0,194 ms (1,16 % del frame budget)"),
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
		if (m_lang == Language::Es)
		{
			out << "# Guion de sincronización musical del tráiler (120 BPM)\n\n";
			out << "- **Duración total**: 96,0 s (192 pulsos, 48 compases en 4/4)\n";
			out << "- **Duración de compás**: 2,0 s | **Duración de pulso**: 0,5 s\n";
			out << "- **Salida**: `out/damaca_Trailer_ES.mp4` (1920x1080, " << m_fps << " fps, H.264 sin audio)\n\n";
			out << "| Plano | Inicio (s) | Fin (s) | Compases | Pulsos | Acción visual |\n";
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
			out << "\n## Puntos clave de sincronización\n\n";
			out << "- **4,0 s (Compás 3, Pulso 9)**: Corte al recorrido por el atrio de Sponza.\n";
			out << "- **8,0–12,5 s**: La cortina dividida se detiene al 50 %, se desplaza a la izquierda y muestra el SDF 3D puro (12,5–18,0 s).\n";
			out << "- **18,0 s (Compás 10, Pulso 37)**: Diagrama de 4 pasos y animación JFA+1.\n";
			out << "- **28,0 s (Compás 15, Pulso 57)**: Explicación de cortes 2D de Suzanne con plano de corte 3D.\n";
			out << "- **36,0 s (Compás 19, Pulso 73)**: Modelo 1 (Sponza), carrera en tiempo real: JfaVoxelShell frente a ExactBaseline.\n";
			out << "- **41,0 s**: La cámara se detiene; transición del SDF 3D puro a malla PBR con barrido solar.\n";
			out << "- **46,0 s**: El reloj en tiempo real de ExactBaseline alcanza 10 030 ms (473,4× más lento).\n";
			out << "- **48,0 s (Compás 25, Pulso 97)**: Modelo 2 (Suzanne), comparativa triple en 3D.\n";
			out << "- **52,0 s (Compás 27, Pulso 105)**: Modelo 2 (Suzanne), cortes 2D y mapas de error.\n";
			out << "- **60,0 s (Compás 31, Pulso 121)**: Malla rígida móvil (10 s), captura desde cámara frente a referencia exacta.\n";
			out << "- **70,0 s (Compás 36, Pulso 141)**: Modelo 3 (oclusor deformable), G-Buffer de cámara.\n";
			out << "- **80,0 s (Compás 41, Pulso 161)**: Resumen de resultados y guía de selección.\n";
			out << "- **90,0 s (Compás 46, Pulso 181)**: Portada final y créditos.\n";
			out << "- **94,8–96,0 s**: Fundido final a negro.\n";
			return;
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
		out << "- **8.0–12.5 s**: Split wipe pauses at 50%, moves left to 0%, holds full pure 3D SDF Sponza (12.5–18.0 s).\n";
		out << "- **18.0 s (Bar 10, Beat 37)**: 4-step Mesh-to-SDF walkthrough & JFA+1 animation.\n";
		out << "- **28.0 s (Bar 15, Beat 57)**: Suzanne 2D cross-section explainer with 3D cutting plane.\n";
		out << "- **36.0 s (Bar 19, Beat 73)**: Model 1 (Sponza) real-time timing race: JfaVoxelShell vs ExactBaseline.\n";
		out << "- **41.0 s**: Camera stops; pure 3D SDF crossfades to textured PBR with sweeping skylight sun.\n";
		out << "- **46.0 s**: ExactBaseline real-time clock hits 10,030 ms (473.4× slower).\n";
		out << "- **48.0 s (Bar 25, Beat 97)**: Model 2 (Suzanne) 3-way comparison in 3D.\n";
		out << "- **52.0 s (Bar 27, Beat 105)**: Model 2 (Suzanne) 3-way cross-sections & error heatmaps.\n";
		out << "- **60.0 s (Bar 31, Beat 121)**: Sunlit MovingMesh (10 s) Live Camera vs Exact Reference shadows.\n";
		out << "- **70.0 s (Bar 36, Beat 141)**: Model 3 (Deforming Box) Live Camera G-Buffer.\n";
		out << "- **80.0 s (Bar 41, Beat 161)**: Benchmark summary & method selection slide.\n";
		out << "- **90.0 s (Bar 46, Beat 181)**: End title and credits.\n";
		out << "- **94.8–96.0 s**: Final fade to black.\n";
	}
} // namespace trailer
