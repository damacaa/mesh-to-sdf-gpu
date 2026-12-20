#include "renderer/PathTracerPipeline.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace renderer
{
	namespace
	{
		constexpr float defaultDynamicModelExtent = 3.0f;

		int clampedDynamicResolution(int resolution)
		{
			return std::max(resolution, 8);
		}

		float clampedDynamicGridSize(float gridSize)
		{
			return std::max(gridSize, 0.25f);
		}

		struct StretchingBoxState
		{
			float stretch = 0.0f;
			const char* phaseLabel = "Fixed pose";
		};

		// Cycle over 8 s: stretch to +1, hold 2 s, compress to -1, hold 2 s, return to 0.
		StretchingBoxState evaluateStretchingBox(double time, bool fixedPose, bool userPaused)
		{
			if (fixedPose)
			{
				return { 0.0f, "Fixed pose" };
			}
			constexpr double cycleSeconds = 8.0;
			constexpr double halfPi = 1.57079632679489661923;
			double t = std::fmod(time, cycleSeconds);
			if (t < 0.0)
			{
				t += cycleSeconds;
			}

			StretchingBoxState state{};
			if (t < 1.0)
			{
				state.stretch = static_cast<float>(std::sin(halfPi * t));
				state.phaseLabel = userPaused ? "Paused" : "Stretching";
			}
			else if (t < 3.0)
			{
				state.stretch = 1.0f;
				state.phaseLabel = userPaused ? "Paused" : "Hold (max width)";
			}
			else if (t < 5.0)
			{
				state.stretch = static_cast<float>(std::cos(halfPi * (t - 3.0)));
				state.phaseLabel = userPaused ? "Paused" : "Compressing";
			}
			else if (t < 7.0)
			{
				state.stretch = -1.0f;
				state.phaseLabel = userPaused ? "Paused" : "Hold (max height)";
			}
			else
			{
				state.stretch = static_cast<float>(-std::cos(halfPi * (t - 7.0)));
				state.phaseLabel = userPaused ? "Paused" : "Stretching";
			}
			return state;
		}

		template<class Program>
		void setDynamicBounds(const Program& shader, const glm::vec3& center, const glm::mat3& rotation, float gridSize)
		{
			shader.setUniform("dynamicGridCenter", center);
			shader.setUniform("dynamicGridInvRot", glm::transpose(rotation));
			shader.setUniform("dynamicGridSize", gridSize);
		}

		bool gridInView(const glm::mat4& viewProjection, const glm::vec3& center, const glm::mat3& rotation, float gridSize)
		{
			// Reject a cube only when all eight corners lie outside one clip plane.
			unsigned commonPlanes = 0x3fu;
			for (int corner = 0; corner < 8; ++corner)
			{
				glm::vec3 offset(corner & 1, (corner >> 1) & 1, (corner >> 2) & 1);
				glm::vec3 worldCorner = center + rotation * ((offset - 0.5f) * gridSize);
				glm::vec4 p = viewProjection * glm::vec4(worldCorner, 1.0f);
				unsigned planes = 0;
				for (int axis = 0; axis < 3; ++axis)
				{
					if (p[axis] < -p.w) planes |= 1u << (2 * axis);
					if (p[axis] > p.w) planes |= 2u << (2 * axis);
				}
				commonPlanes &= planes;
				if (commonPlanes == 0) return true;
			}
			return false;
		}
	}

	PathTracerPipeline::PathTracerPipeline(const Config& config, const std::string& shadersRoot, const std::string& assetsRoot)
		: m_config(config)
		, m_shadersRoot(shadersRoot)
		, m_assetsRoot(assetsRoot)
	{
		m_boundsShader = Shader(shadersRoot + "/3d/volume_bounds.vert", shadersRoot + "/3d/volume_bounds.frag");
		m_boxShader = Shader(shadersRoot + "/3d/stretching_box.vert", shadersRoot + "/3d/gbuffer.frag");
		m_gbufferShader = Shader(shadersRoot + "/3d/geometry.vert", shadersRoot + "/3d/gbuffer.frag");
		m_sdfShader = Shader(shadersRoot + "/common/screen_plane.vert", shadersRoot + "/3d/sdf_raymarching.frag");
		m_temporalShader = Shader(shadersRoot + "/common/screen_plane.vert", shadersRoot + "/denoise/svgf_temporal.frag");
		m_atrousShader = Shader(shadersRoot + "/common/screen_plane.vert", shadersRoot + "/denoise/svgf_atrous.frag");
		m_resolveShader = Shader(shadersRoot + "/common/screen_plane.vert", shadersRoot + "/postprocess/linear_to_srgb.frag");
		m_fxaaShader = Shader(shadersRoot + "/common/screen_plane.vert", shadersRoot + "/postprocess/fxaa.frag");
		m_blitShader = Shader(shadersRoot + "/common/screen_plane.vert", shadersRoot + "/postprocess/blit.frag");
		m_sdfGenerator.init(shadersRoot);

		if (m_config.enableAntialiasing)
		{
			m_sdfShader.addDefine("ANTIALIASING");
		}
		const std::string dynamicModelPath = assetsRoot + "/monkey/demo.gltf";
		if (!m_dynamicModel.loadGLTF(dynamicModelPath))
			throw std::runtime_error("Cannot load the dynamic model " + dynamicModelPath);
		const auto facingEntrance = glm::rotate(glm::mat4(1.0f), glm::radians(-90.0f), glm::vec3(0, 1, 0));
		m_dynamicMeshTransform = facingEntrance * m_dynamicModel.computeFitTransform(defaultDynamicModelExtent, glm::vec3(0), 0.33f);

		// Load Spatiotemporal Blue Noise (STBN) textures
		std::string stbn0Path = assetsRoot + "/stbn/stbn0.bin";
		std::string stbn1Path = assetsRoot + "/stbn/stbn1.bin";
		if (!m_stbnTexture0.loadFromFile(stbn0Path, 128, 128, 64, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, GL_NEAREST, GL_REPEAT))
		{
			std::cerr << "PathTracerPipeline: Failed to load STBN texture 0: " << stbn0Path << std::endl;
		}
		if (!m_stbnTexture1.loadFromFile(stbn1Path, 128, 128, 64, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, GL_NEAREST, GL_REPEAT))
		{
			std::cerr << "PathTracerPipeline: Failed to load STBN texture 1: " << stbn1Path << std::endl;
		}

		m_blueNoiseAvailable = m_stbnTexture0.id != 0 && m_stbnTexture1.id != 0;
		m_config.enableBlueNoise = m_config.enableBlueNoise && m_blueNoiseAvailable;

		auto predefinedScenes = getPredefinedScenes();
		initSceneTextures(predefinedScenes);
		resize(m_config.renderWidth, m_config.renderHeight);
		glGenVertexArrays(1, &m_proceduralVao);
	}

	PathTracerPipeline::~PathTracerPipeline()
	{
		for (const auto& queries : m_gpuQueries)
		{
			if (queries.timestamps.front() != 0)
			{
				glDeleteQueries(FrameGpuQueries::Count, queries.timestamps.data());
			}
		}
		if (m_dynamicStatsBuffer != 0)
		{
			glDeleteBuffers(1, &m_dynamicStatsBuffer);
			m_dynamicStatsBuffer = 0;
		}
		m_sceneVolumes.clear();
		glDeleteVertexArrays(1, &m_proceduralVao);
		m_proceduralVao = 0;
		m_referenceSdfTexture.dispose();
		m_sdfGenerator.dispose();
		m_stbnTexture0.dispose();
		m_stbnTexture1.dispose();
		freeResources();
	}

	void PathTracerPipeline::freeResources()
	{
		m_gbufferFbo.free();
		m_primaryFbo.free();
		m_temporalFbo[0].free();
		m_temporalFbo[1].free();
		m_atrousPingFbo.free();
		m_atrousPongFbo.free();
		m_accumFbo[0].free();
		m_accumFbo[1].free();
		m_resolvedFbo.free();
		m_outputFbo.free();

		m_gbufferAlbedo.dispose();
		m_gbufferWorldPos.dispose();
		m_gbufferNormal.dispose();
		m_gbufferMaterial.dispose();
		m_depthTexture.dispose();

		m_primaryIllum.dispose();
		m_primaryNormal.dispose();
		m_primaryWorldPos.dispose();
		m_primaryAlbedo.dispose();
		m_primaryDepth.dispose();

		m_temporalIllum[0].dispose();
		m_temporalIllum[1].dispose();
		m_temporalMoments[0].dispose();
		m_temporalMoments[1].dispose();
		m_temporalNormal[0].dispose();
		m_temporalNormal[1].dispose();
		m_temporalWorldPos[0].dispose();
		m_temporalWorldPos[1].dispose();

		m_atrousPingTexture.dispose();
		m_atrousPongTexture.dispose();

		m_accumTexture[0].dispose();
		m_accumTexture[1].dispose();
		m_resolvedTexture.dispose();
		m_outputTexture.dispose();
	}

	void PathTracerPipeline::resize(unsigned int width, unsigned int height)
	{
		freeResources();

		m_config.renderWidth = width;
		m_config.renderHeight = height;

		// 1. GBuffer textures & framebuffer (for mesh rasterization)
		m_gbufferAlbedo = Texture(width, height, Texture::TextureType::LinearData);
		m_gbufferWorldPos = Texture(width, height, Texture::TextureType::AccumulationData);
		m_gbufferNormal = Texture(width, height, Texture::TextureType::LinearData);
		m_gbufferMaterial = Texture(width, height, Texture::TextureType::IntData);
		m_depthTexture = Texture(width, height, Texture::TextureType::Depth);

		m_gbufferFbo = Framebuffer();
		m_gbufferFbo.attachColorTexture(m_gbufferAlbedo, 0);
		m_gbufferFbo.attachColorTexture(m_gbufferWorldPos, 1);
		m_gbufferFbo.attachColorTexture(m_gbufferNormal, 2);
		m_gbufferFbo.attachColorTexture(m_gbufferMaterial, 3);
		m_gbufferFbo.attachDepthTexture(m_depthTexture);

		// 2. Primary 1-SPP MRT Framebuffer
		m_primaryIllum = Texture(width, height, Texture::TextureType::LinearData);
		m_primaryNormal = Texture(width, height, Texture::TextureType::LinearData);
		m_primaryWorldPos = Texture(width, height, Texture::TextureType::LinearData);
		m_primaryAlbedo = Texture(width, height, Texture::TextureType::LinearData);
		m_primaryDepth = Texture(width, height, Texture::TextureType::Depth);

		m_primaryFbo = Framebuffer();
		m_primaryFbo.attachColorTexture(m_primaryIllum, 0);
		m_primaryFbo.attachColorTexture(m_primaryNormal, 1);
		m_primaryFbo.attachColorTexture(m_primaryWorldPos, 2);
		m_primaryFbo.attachColorTexture(m_primaryAlbedo, 3);
		m_primaryFbo.attachDepthTexture(m_primaryDepth);

		// 3. Temporal accumulation ping-pong buffers
		for (int i = 0; i < 2; ++i)
		{
			m_temporalIllum[i] = Texture(width, height, Texture::TextureType::LinearData);
			// Keep enough precision to subtract squared means on bright surfaces.
			m_temporalMoments[i] = Texture(width, height, Texture::TextureType::AccumulationData);
			m_temporalNormal[i] = Texture(width, height, Texture::TextureType::LinearData);
			m_temporalWorldPos[i] = Texture(width, height, Texture::TextureType::LinearData);

			m_temporalFbo[i] = Framebuffer();
			m_temporalFbo[i].attachColorTexture(m_temporalIllum[i], 0);
			m_temporalFbo[i].attachColorTexture(m_temporalMoments[i], 1);
			m_temporalFbo[i].attachColorTexture(m_temporalNormal[i], 2);
			m_temporalFbo[i].attachColorTexture(m_temporalWorldPos[i], 3);
		}

		m_historyValid = false;

		// 4. A-Trous Wavelet filter ping-pong buffers
		m_atrousPingTexture = Texture(width, height, Texture::TextureType::LinearData);
		m_atrousPongTexture = Texture(width, height, Texture::TextureType::LinearData);

		m_atrousPingFbo = Framebuffer();
		m_atrousPingFbo.attachColorTexture(m_atrousPingTexture, 0);

		m_atrousPongFbo = Framebuffer();
		m_atrousPongFbo.attachColorTexture(m_atrousPongTexture, 0);

		// 5. Legacy accumulation ping-pong buffers (RGBA32F)
		m_accumTexture[0] = Texture(width, height, Texture::TextureType::AccumulationData);
		m_accumTexture[1] = Texture(width, height, Texture::TextureType::AccumulationData);

		m_accumFbo[0] = Framebuffer();
		m_accumFbo[0].attachColorTexture(m_accumTexture[0], 0);

		m_accumFbo[1] = Framebuffer();
		m_accumFbo[1].attachColorTexture(m_accumTexture[1], 0);

		glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
		m_accumFbo[0].bind();
		glClear(GL_COLOR_BUFFER_BIT);
		m_accumFbo[1].bind();
		glClear(GL_COLOR_BUFFER_BIT);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);

		// 7. Resolved intermediate sRGB target (before FXAA)
		m_resolvedTexture = Texture(width, height, Texture::TextureType::LinearData);
		m_resolvedFbo = Framebuffer();
		m_resolvedFbo.attachColorTexture(m_resolvedTexture, 0);

		// 8. Output texture
		m_outputTexture = Texture(width, height, Texture::TextureType::LinearData);
		m_outputFbo = Framebuffer();
		m_outputFbo.attachColorTexture(m_outputTexture, 0);

		m_accumIdx = 0;
		m_temporalIdx = 0;
		m_frameCounter = 0;
		m_firstFrame = true;
	}

	void PathTracerPipeline::initSceneTextures(const std::vector<SceneDefinition>& scenes)
	{
		m_sceneVolumes.clear();
		m_sceneVolumes.resize(scenes.size());
		discardReference();
		m_lastSdfStats = SdfStats{};
	}

	void PathTracerPipeline::selectSdfModel(const std::string& modelPath)
	{
		// Keep the previous selection if the new mesh cannot load.
		loadSdfModel(resolveSdfModelPath(modelPath));
		m_config.sdfModelPath = modelPath;
		clearAccumulatedSdfSeeds();
	}

	void PathTracerPipeline::selectSdfMethod(SdfMethod method)
	{
		m_config.sdfMethod = method;
		m_config.realtimeSdfUpdate = method == SdfMethod::JfaCameraGBuffer;
		if (m_config.realtimeSdfUpdate) clearAccumulatedSdfSeeds();
	}

	bool PathTracerPipeline::canRunExactSdf(const Model& model, int resolution) const
	{
		// Limit triangle tests per dispatch. Divide first to avoid integer overflow.
		constexpr std::uint64_t maxTriangleTests = 10'000'000'000ULL;
		const auto side = static_cast<std::uint64_t>(std::max(resolution, 8));
		return m_config.allowLargeExactSdf || model.getTriangleCount() <= maxTriangleTests / side / side / side;
	}

	bool PathTracerPipeline::canRunExactSdf() const
	{
		return canRunExactSdf(m_sdfModel, m_config.sdfTextureResolution);
	}

	void PathTracerPipeline::discardReference()
	{
		m_referenceSdfTexture.dispose();
		m_refResolution = 0;
		m_lastSdfStats.hasReferenceComparison = false;
		m_config.sliceViewMode = 0;
	}

	void PathTracerPipeline::setScene(const SceneDefinition& scene, int sceneIndex)
	{
		restartDynamicExperiment();
		m_currentSceneIndex = sceneIndex;
		m_config.enableSdf3DTexture = scene.enableSdf3DTexture;
		m_config.sdfTextureResolution = scene.sdfTextureResolution;
		m_config.sdfTextureWorldSize = scene.sdfTextureWorldSize;
		m_config.sdfTextureOffset = scene.sdfTextureOffset;
		m_config.sdfTextureMaterialId = scene.sdfTextureMaterialId;
		m_config.sdfMethod = scene.sdfMethod;
		m_config.jfaVariant = scene.jfaVariant;
		m_config.sdfFormat = scene.sdfFormat;
		m_config.sdfModelPath = scene.sdfModelPath;
		m_config.autoFitSdfMesh = scene.autoFitSdfMesh;
		m_config.realtimeSdfUpdate = scene.realtimeSdfUpdate && scene.sdfMethod != SdfMethod::ExactBaseline;
		m_config.accumulateCameraSdfSeeds = scene.accumulateCameraSdfSeeds;
		m_config.unsignedMeshDistance = scene.unsignedMeshDistance;
		m_config.showTexturedMeshes = scene.showTexturedMeshes;
		m_config.dynamicResolution = scene.dynamicResolution;
		m_config.dynamicGridSize = scene.dynamicGridSize;

		Camera sceneCam(scene.cameraPosition);
		sceneCam.yaw = scene.cameraYaw;
		sceneCam.pitch = scene.cameraPitch;
		sceneCam.updateVectors();
		sceneCam.updateMatrix(static_cast<int>(m_config.renderWidth), static_cast<int>(m_config.renderHeight));
		m_lastCameraMatrix = sceneCam.cameraMatrix;
		clearAccumulatedSdfSeeds();

		if (m_currentSceneIndex >= static_cast<int>(m_sceneVolumes.size()))
		{
			m_sceneVolumes.resize(m_currentSceneIndex + 1);
		}

		const bool refMismatch = m_referenceSdfTexture.id != 0
			&& (m_refResolution != m_config.sdfTextureResolution
				|| m_refWorldSize != m_config.sdfTextureWorldSize
				|| m_refWorldOffset != m_config.sdfTextureOffset
				|| m_refModelPath != resolveSdfModelPath(m_config.sdfModelPath)
				|| m_refAutoFit != m_config.autoFitSdfMesh
				|| m_refUnsignedDistance != m_config.unsignedMeshDistance);
		if (refMismatch) discardReference();

		if (m_config.enableSdf3DTexture)
		{
			generateSdf3DTexture(m_currentSceneIndex);
		}
		else
		{
			m_sceneVolumes[m_currentSceneIndex] = MeshVolume{};
			loadSdfModel(resolveSdfModelPath(m_config.sdfModelPath));
		}

		m_sdfShader.setFragmentIncludeCode("shapes", scene.glslShapesCode, true);
		resetAccumulation(true);
	}

	void PathTracerPipeline::resetAccumulation(bool resetTemporal)
	{
		m_frameCounter = 0;
		if (resetTemporal)
		{
			m_historyValid = false;
			m_firstFrame = true;
			m_noiseFrameCounter = m_samplingSeed & 63;
			m_accumIdx = 0;
		}
	}

	void PathTracerPipeline::restartSampling(int seed)
	{
		if (seed < 0) throw std::invalid_argument("The sampling seed must be nonnegative.");
		m_samplingSeed = seed;
		m_noiseFrameCounter = seed & 63;
		resetAccumulation(true);
	}

	std::vector<glm::vec4> PathTracerPipeline::readLighting(LightingStage stage) const
	{
		if (!m_config.enableDenoising || !m_historyValid)
			throw std::logic_error("Render a denoised frame before reading linear lighting.");
		const Texture* texture = &m_primaryIllum;
		if (stage != LightingStage::Raw) texture = &m_temporalIllum[(m_temporalIdx + 1) % 2];
		int iterations = std::clamp(m_config.atrousIterations, 0, 5);
		if (stage == LightingStage::Filtered && iterations > 0)
			texture = (iterations % 2 == 1) ? &m_atrousPingTexture : &m_atrousPongTexture;
		std::vector<glm::vec4> pixels(size_t(m_config.renderWidth) * m_config.renderHeight);
		glGetTextureImage(texture->id, 0, GL_RGBA, GL_FLOAT,
			static_cast<GLsizei>(pixels.size() * sizeof(glm::vec4)), pixels.data());
		if (m_config.demodulateAlbedo)
		{
			std::vector<glm::vec4> albedo(pixels.size());
			glGetTextureImage(m_primaryAlbedo.id, 0, GL_RGBA, GL_FLOAT,
				static_cast<GLsizei>(albedo.size() * sizeof(glm::vec4)), albedo.data());
			// Match the resolve pass, including its treatment of dark albedos.
			for (size_t i = 0; i < pixels.size(); ++i)
				for (int channel = 0; channel < 3; ++channel)
					pixels[i][channel] *= std::max(albedo[i][channel], albedo[i].a);
		}
		return pixels;
	}

	std::vector<unsigned char> PathTracerPipeline::readSurfaceMask() const
	{
		if (!m_historyValid && !(m_geometryPreview && m_frameCounter > 0))
			throw std::logic_error("Render a frame before reading its surface mask.");
		std::vector<glm::vec4> normals(size_t(m_config.renderWidth) * m_config.renderHeight);
		glGetTextureImage(m_primaryNormal.id, 0, GL_RGBA, GL_FLOAT,
			static_cast<GLsizei>(normals.size() * sizeof(glm::vec4)), normals.data());
		std::vector<unsigned char> mask(normals.size());
		for (size_t i = 0; i < mask.size(); ++i) mask[i] = normals[i].w > 0.5f ? 1 : 0;
		return mask;
	}

	std::string PathTracerPipeline::resolveSdfModelPath(const std::string& modelPath) const
	{
		if (modelPath.empty()) return {};
		const std::filesystem::path path(modelPath);
		if (path.is_absolute()) return path.string();

		// Scene definitions include the assets directory. Custom paths can omit it.
		const auto relative = path.lexically_normal();
		const auto local = *relative.begin() == "assets" ? relative.lexically_relative("assets") : relative;
		return (std::filesystem::path(m_assetsRoot) / local).lexically_normal().string();
	}

	void PathTracerPipeline::loadSdfModel(const std::string& resolvedPath)
	{
		if (resolvedPath.empty())
		{
			m_sdfModel = Model();
			m_loadedSdfModelPath.clear();
		}
		else if (resolvedPath != m_loadedSdfModelPath || !m_sdfModel.isValid())
		{
			Model loadedModel;
			if (!loadedModel.loadGLTF(resolvedPath))
				throw std::runtime_error("Cannot load the SDF mesh " + resolvedPath);
			m_sdfModel = std::move(loadedModel);
			m_loadedSdfModelPath = resolvedPath;
		}
	}

	void PathTracerPipeline::generateSdf3DTexture(
		int sceneIndex,
		SdfMethod method,
		JfaVariant jfaVariant,
		SdfFormat format,
		int resolution,
		float worldSize,
		const glm::vec3& worldOffset,
		const std::string& modelPath,
		bool autoFit)
	{
		if (sceneIndex < 0)
		{
			return;
		}
		if (sceneIndex >= static_cast<int>(m_sceneVolumes.size()))
		{
			m_sceneVolumes.resize(sceneIndex + 1);
		}

		const std::string resolvedPath = resolveSdfModelPath(modelPath);
		loadSdfModel(resolvedPath);

		const int res = std::max(resolution, 8);
		// A mesh or grid change can make the current method too expensive.
		if (!canRunExactSdf(m_sdfModel, res))
		{
			discardReference();
			if (method == SdfMethod::ExactBaseline)
			{
				method = SdfMethod::JfaVoxelShell;
				selectSdfMethod(method);
			}
		}
		SdfGenerationParams params{};
		params.method = method;
		params.jfaVariant = jfaVariant;
		params.format = format;
		params.resolution = res;
		params.worldSize = worldSize;
		params.worldOffset = worldOffset;
		params.cameraViewProj = m_lastCameraMatrix;
		params.cameraViewportWidth = static_cast<int>(m_config.renderWidth);
		params.cameraViewportHeight = static_cast<int>(m_config.renderHeight);
		params.accumulateSeeds = m_config.accumulateCameraSdfSeeds;
		params.resetAccumulatedSeeds = m_resetCameraSeedsRequested;
		params.unsignedDistance = m_config.unsignedMeshDistance;
		m_resetCameraSeedsRequested = false;
		if (autoFit && m_sdfModel.isValid())
		{
			params.modelTransform = m_sdfModel.computeFitTransform(worldSize, worldOffset, 0.15f);
		}
		else
		{
			params.modelTransform = glm::translate(glm::mat4(1.0f), worldOffset);
		}

		MeshVolume& volume = m_sceneVolumes[sceneIndex];
		m_lastSdfStats = m_sdfGenerator.generate(m_sdfModel, params, volume.distance);
		if (m_config.collectGpuTimings)
		{
			m_pendingSdfBuildMs += m_lastSdfStats.totalGpuMs;
		}

		if (m_referenceSdfTexture.id != 0)
		{
			const bool matchesRef = (m_refResolution == res
				&& m_refWorldSize == worldSize
				&& m_refWorldOffset == worldOffset
				&& m_refModelPath == resolvedPath
				&& m_refAutoFit == autoFit
				&& m_refUnsignedDistance == params.unsignedDistance);
			if (!matchesRef)
			{
				discardReference();
			}
			else if (!m_config.realtimeSdfUpdate)
			{
				m_sdfGenerator.computeErrorMetrics(m_sceneVolumes[sceneIndex].distance, m_referenceSdfTexture, m_lastSdfStats);
			}
		}
	}

	void PathTracerPipeline::generateSdf3DTexture(int sceneIndex)
	{
		generateSdf3DTexture(
			sceneIndex,
			m_config.sdfMethod,
			m_config.jfaVariant,
			m_config.sdfFormat,
			m_config.sdfTextureResolution,
			m_config.sdfTextureWorldSize,
			m_config.sdfTextureOffset,
			m_config.sdfModelPath,
			m_config.autoFitSdfMesh);
	}

	void PathTracerPipeline::generateSdf3DTexture()
	{
		generateSdf3DTexture(m_currentSceneIndex);
	}

	void PathTracerPipeline::clearAccumulatedSdfSeeds()
	{
		m_sdfGenerator.clearPersistentSeeds();
		m_resetCameraSeedsRequested = true;
	}

	void PathTracerPipeline::runReferenceComparison()
	{
		if (m_currentSceneIndex < 0)
		{
			return;
		}
		const std::string resolvedPath = resolveSdfModelPath(m_config.sdfModelPath);
		loadSdfModel(resolvedPath);
		if (!canRunExactSdf())
		{
			discardReference();
			return;
		}
		if (m_currentSceneIndex >= static_cast<int>(m_sceneVolumes.size()))
		{
			m_sceneVolumes.resize(m_currentSceneIndex + 1);
		}
		if (m_sceneVolumes[m_currentSceneIndex].distance.id == 0)
		{
			generateSdf3DTexture(m_currentSceneIndex);
		}

		const int res = std::max(m_config.sdfTextureResolution, 8);
		SdfGenerationParams refParams{};
		refParams.method = SdfMethod::ExactBaseline;
		refParams.jfaVariant = JfaVariant::Standard;
		refParams.format = SdfFormat::R32F;
		refParams.resolution = res;
		refParams.worldSize = m_config.sdfTextureWorldSize;
		refParams.worldOffset = m_config.sdfTextureOffset;
		refParams.unsignedDistance = m_config.unsignedMeshDistance;
		if (m_config.autoFitSdfMesh && m_sdfModel.isValid())
		{
			refParams.modelTransform = m_sdfModel.computeFitTransform(m_config.sdfTextureWorldSize, m_config.sdfTextureOffset, 0.15f);
		}
		else
		{
			refParams.modelTransform = glm::translate(glm::mat4(1.0f), m_config.sdfTextureOffset);
		}

		m_sdfGenerator.generate(m_sdfModel, refParams, m_referenceSdfTexture);
		m_refResolution = res;
		m_refWorldSize = m_config.sdfTextureWorldSize;
		m_refWorldOffset = m_config.sdfTextureOffset;
		m_refModelPath = resolvedPath;
		m_refAutoFit = m_config.autoFitSdfMesh;
		m_refUnsignedDistance = refParams.unsignedDistance;

		m_sdfGenerator.computeErrorMetrics(m_sceneVolumes[m_currentSceneIndex].distance, m_referenceSdfTexture, m_lastSdfStats);
	}

	PathTracerPipeline::FrameGpuQueries* PathTracerPipeline::beginFrameGpuTiming()
	{
		const float sdfBuildMs = std::exchange(m_pendingSdfBuildMs, 0.0f);

		// Read completed frames in order. Leave pending queries on the GPU.
		while (m_pendingGpuTimings > 0)
		{
			const auto& queries = m_gpuQueries[m_nextGpuTimingResult];
			GLint ready = GL_FALSE;
			glGetQueryObjectiv(queries.timestamps[FrameGpuQueries::RenderEnd], GL_QUERY_RESULT_AVAILABLE, &ready);
			if (!ready)
			{
				break;
			}

			auto elapsedMs = [&](FrameGpuQueries::Timestamp start, FrameGpuQueries::Timestamp end) {
				GLuint64 startNs = 0;
				GLuint64 endNs = 0;
				glGetQueryObjectui64v(queries.timestamps[start], GL_QUERY_RESULT, &startNs);
				glGetQueryObjectui64v(queries.timestamps[end], GL_QUERY_RESULT, &endNs);
				return static_cast<float>(endNs - startNs) / 1000000.0f;
			};

			FrameGpuTimings result;
			result.sdfBuildMs = queries.sdfBuildMs;
			result.renderMs = elapsedMs(FrameGpuQueries::RenderStart, FrameGpuQueries::RenderEnd);
			if (queries.builtDynamicField)
			{
				float dynamicFieldMs = elapsedMs(FrameGpuQueries::DynamicFieldStart, FrameGpuQueries::DynamicFieldEnd);
				result.sdfBuildMs += dynamicFieldMs;
				result.renderMs -= dynamicFieldMs;
			}
			if (queries.capturedDynamicStages)
			{
				result.hasDynamicBreakdown = true;
				result.dynamicClearMs = elapsedMs(FrameGpuQueries::DynamicCaptureStart, FrameGpuQueries::DynamicClearEnd);
				result.dynamicSplatMs = elapsedMs(FrameGpuQueries::DynamicClearEnd, FrameGpuQueries::DynamicSplatEnd);
				result.dynamicResolveMs = elapsedMs(FrameGpuQueries::DynamicSplatEnd, FrameGpuQueries::DynamicSeedEnd);
				result.dynamicSeedMs = elapsedMs(FrameGpuQueries::DynamicCaptureStart, FrameGpuQueries::DynamicSeedEnd);
				result.dynamicFloodMs = elapsedMs(FrameGpuQueries::DynamicSeedEnd, FrameGpuQueries::DynamicFloodEnd);
				result.dynamicFinalizeMs = elapsedMs(FrameGpuQueries::DynamicFloodEnd, FrameGpuQueries::DynamicFinalizeEnd);
				if (m_dynamicStatsBuffer != 0)
				{
					CaptureDispatchStats stats{};
					glGetNamedBufferSubData(
						m_dynamicStatsBuffer,
						static_cast<GLintptr>(queries.statsSlot * sizeof(CaptureDispatchStats)),
						sizeof(CaptureDispatchStats),
						&stats);
					result.dynamicRebuilt = stats.groupsX > 0u;
					result.dynamicModifiedSeeds = stats.modifiedSeeds;
					result.dynamicAddedSeeds = stats.addedSeeds;
					result.dynamicRemovedSeeds = stats.removedSeeds;
					if (queries.dynamicEpoch == m_dynamicStatsEpoch)
					{
						++m_dynamicReuseCounters.totalFrames;
						if (!result.dynamicRebuilt)
						{
							++m_dynamicReuseCounters.skippedFrames;
						}
					}
				}
			}
			if (queries.traced)
			{
				result.pathTraceMs = elapsedMs(FrameGpuQueries::TraceStart, FrameGpuQueries::TraceEnd);
			}
			m_frameGpuTimings = result;
			m_nextGpuTimingResult = (m_nextGpuTimingResult + 1) % m_gpuQueries.size();
			--m_pendingGpuTimings;
		}

		if (m_pendingGpuTimings == m_gpuQueries.size())
		{
			return nullptr;
		}

		if (m_dynamicStatsBuffer == 0)
		{
			glCreateBuffers(1, &m_dynamicStatsBuffer);
			glNamedBufferData(
				m_dynamicStatsBuffer,
				static_cast<GLsizeiptr>(m_gpuQueries.size() * sizeof(CaptureDispatchStats)),
				nullptr,
				GL_DYNAMIC_READ);
		}

		const size_t slot = (m_nextGpuTimingResult + m_pendingGpuTimings) % m_gpuQueries.size();
		auto& queries = m_gpuQueries[slot];
		if (queries.timestamps.front() == 0)
		{
			glGenQueries(FrameGpuQueries::Count, queries.timestamps.data());
		}
		queries.sdfBuildMs = sdfBuildMs;
		queries.statsSlot = slot;
		queries.dynamicEpoch = m_dynamicStatsEpoch;
		queries.traced = false;
		queries.builtDynamicField = false;
		queries.capturedDynamicStages = false;
		glQueryCounter(queries.timestamps[FrameGpuQueries::RenderStart], GL_TIMESTAMP);
		++m_pendingGpuTimings;
		return &queries;
	}

	void PathTracerPipeline::restartDynamicExperiment()
	{
		m_dynamicTime = 0.0;
		m_lastDynamicTime.reset();
		m_boxStretch = 0.0f;
		m_dynamicReuseCounters = {};
		++m_dynamicStatsEpoch;
		clearDynamicCapture();
	}

	void PathTracerPipeline::updateDynamicPose(double time)
	{
		if (m_previousDynamicObject != m_config.dynamicObject)
		{
			restartDynamicExperiment();
			m_previousDynamicObject = m_config.dynamicObject;
		}
		glm::vec3 center(0.0f, 2.0f, 0.0f);
		glm::mat3 rotation(1.0f);
		if (m_config.dynamicObject == DynamicObject::MovingMesh)
		{
			if (m_lastDynamicTime && !m_config.pauseDynamicObject)
				m_dynamicTime += std::max(0.0, time - *m_lastDynamicTime);
			m_lastDynamicTime = time;
			const float phase = 0.5f * static_cast<float>(m_dynamicTime);
			center.x = 1.5f + 4.0f * std::sin(phase);
			// The base mesh faces -X; rotate 180 degrees to face +X while moving right, turning smoothly at reversals.
			const float turnBlend = glm::smoothstep(-0.20f, 0.20f, std::cos(phase));
			const float yaw = glm::radians(180.0f) * turnBlend;
			rotation = glm::mat3(glm::rotate(glm::mat4(1.0f), yaw, glm::vec3(0.0f, 1.0f, 0.0f)));
			m_dynamicPhaseLabel = m_config.pauseDynamicObject ? "Paused" : "Moving";
		}
		else
		{
			if (m_lastDynamicTime && !m_config.pauseDynamicObject && !m_config.fixedBoxPose)
				m_dynamicTime += std::max(0.0, time - *m_lastDynamicTime);
			m_lastDynamicTime = time;
			const auto boxState = evaluateStretchingBox(
				m_dynamicTime,
				m_config.fixedBoxPose,
				m_config.pauseDynamicObject);
			m_boxStretch = boxState.stretch;
			m_dynamicPhaseLabel = boxState.phaseLabel;
		}
		m_dynamicCenter = center;
		m_dynamicRotation = rotation;
	}

	void PathTracerPipeline::buildDynamicReference()
	{
		const int resolution = clampedDynamicResolution(m_config.dynamicResolution);
		const float gridSize = clampedDynamicGridSize(m_config.dynamicGridSize);
		if (m_dynamicReference.id
			&& m_dynamicReferenceResolution == resolution
			&& m_dynamicReferenceGridSize == gridSize)
			return;
		SdfGenerationParams params;
		params.method = SdfMethod::ExactBaseline;
		params.format = SdfFormat::R32F;
		params.unsignedDistance = false;
		params.resolution = resolution;
		params.worldSize = gridSize;
		params.worldOffset = glm::vec3(0.0f);
		params.modelTransform = m_dynamicMeshTransform;
		m_sdfGenerator.generate(m_dynamicModel, params, m_dynamicReference);
		m_dynamicReferenceResolution = resolution;
		m_dynamicReferenceGridSize = gridSize;
	}

	void PathTracerPipeline::drawStaticModel(const Camera& camera, bool writeSurface)
	{
		glColorMask(writeSurface, writeSurface, writeSurface, writeSurface);
		glDisable(GL_CULL_FACE);
		m_gbufferShader.use();
		m_gbufferShader.setUniform("u_camMatrix", camera.cameraMatrix);
		const auto transform = m_config.autoFitSdfMesh
			? m_sdfModel.computeFitTransform(m_config.sdfTextureWorldSize, m_config.sdfTextureOffset, 0.15f)
			: glm::translate(glm::mat4(1.0f), m_config.sdfTextureOffset);
		if (writeSurface) m_sdfModel.drawWithMaterials(m_gbufferShader, transform, m_config.sdfTextureMaterialId);
		else m_sdfModel.draw(m_gbufferShader, transform, m_config.sdfTextureMaterialId);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		glEnable(GL_CULL_FACE);
	}

	void PathTracerPipeline::drawDynamicObject(const Camera& camera, double time)
	{
		glDisable(GL_CULL_FACE);
		if (m_config.dynamicObject == DynamicObject::MovingMesh)
		{
			m_gbufferShader.use();
			m_gbufferShader.setUniform("u_camMatrix", camera.cameraMatrix);
			const glm::mat4 pose = glm::translate(glm::mat4(1.0f), m_dynamicCenter) * glm::mat4(m_dynamicRotation);
			const auto transform = pose * m_dynamicMeshTransform;
			if (m_config.showTexturedMeshes) m_dynamicModel.drawWithMaterials(m_gbufferShader, transform, 15);
			else m_dynamicModel.draw(m_gbufferShader, transform, 15);
		}
		else
		{
			(void)time;
			m_boxShader.use();
			m_boxShader.setUniform("u_camMatrix", camera.cameraMatrix);
			m_boxShader.setUniform("u_stretch", m_boxStretch);
			m_boxShader.setUniform("u_thickness", 0.001f * m_config.boxThicknessMm);
			m_boxShader.setUniform("u_materialIndex", 15);
			glBindVertexArray(m_proceduralVao);
			glDrawArrays(GL_TRIANGLES, 0, 6 * 6);
			glBindVertexArray(0);
		}
		glEnable(GL_CULL_FACE);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
	}

	void PathTracerPipeline::drawVolumeBounds()
	{
		if (!m_config.showVolumeBounds) return;
		m_boundsShader.use();
		m_boundsShader.setUniform("u_viewProjection", m_lastCameraMatrix);
		glBindVertexArray(m_proceduralVao);
		auto draw = [&](const glm::vec3& center, const glm::mat3& rotation, float size, const glm::vec3& color) {
			m_boundsShader.setUniform("u_center", center);
			m_boundsShader.setUniform("u_rotation", rotation);
			m_boundsShader.setUniform("u_size", size);
			m_boundsShader.setUniform("u_color", color);
			glDrawArrays(GL_LINES, 0, 8 * 3 * 2);
		};
		if (m_config.enableSdf3DTexture)
			draw(m_config.sdfTextureOffset, glm::mat3(1.0f),
				m_config.sdfTextureWorldSize, glm::vec3(0, 0.85f, 1));
		if (m_hasDynamicField)
			draw(m_dynamicCenter, m_dynamicRotation, clampedDynamicGridSize(m_config.dynamicGridSize), glm::vec3(1, 0.35f, 0.85f));
		glBindVertexArray(0);
	}

	SdfFormat PathTracerPipeline::readDynamicSdfFormat() const
	{
		if (!m_dynamicDistance.id)
			throw std::logic_error("Build the dynamic SDF before reading its format.");

		GLint format = 0;
		glGetTextureLevelParameteriv(m_dynamicDistance.id, 0, GL_TEXTURE_INTERNAL_FORMAT, &format);
		if (format == GL_R16F) return SdfFormat::R16F;
		if (format == GL_R32F) return SdfFormat::R32F;
		throw std::runtime_error("The dynamic SDF has an unsupported texture format.");
	}

	void PathTracerPipeline::buildDynamicField(const AsyncStageTimestamps* stageTimestamps)
	{
		if (!m_dynamicDistance.id)
			m_dynamicSdfGenerator.init(m_shadersRoot);

		SdfGenerationParams params;
		params.format = SdfFormat::R16F;
		params.resolution = clampedDynamicResolution(m_config.dynamicResolution);
		params.worldSize = clampedDynamicGridSize(m_config.dynamicGridSize);
		params.worldOffset = glm::vec3(0);
		params.unsignedDistance = false;
		params.shellHalfThicknessVoxels = 0.9f;
		params.jfaVariant = JfaVariant::JfaPlus1;
		params.accumulateSeeds = m_config.dynamicObject == DynamicObject::MovingMesh;
		params.resetAccumulatedSeeds = m_clearDynamicSeeds;
		const CameraSurfaceCapture capture{m_gbufferWorldPos, m_gbufferNormal, m_depthTexture,
			m_gbufferMaterial, 15, m_dynamicCenter, glm::transpose(m_dynamicRotation)};
		m_dynamicSdfGenerator.generateFromCapture(capture, params, m_dynamicDistance, stageTimestamps);
		m_clearDynamicSeeds = false;
	}

	void PathTracerPipeline::render(const Camera& camera, double time, const SceneDefinition& scene, int displayWidth, int displayHeight)
	{
		m_noiseFrameCounter = (m_noiseFrameCounter + 1) & 63;

		const bool geometryPreview = m_config.geometryPreview;
		const bool usePrimary = geometryPreview || m_config.enableDenoising;
		const bool demodulateAlbedo = m_config.demodulateAlbedo && !geometryPreview;
		if (geometryPreview != m_geometryPreview)
		{
			if (geometryPreview)
				m_sdfShader.addDefine("GEOMETRY_PREVIEW");
			else
				m_sdfShader.removeDefine("GEOMETRY_PREVIEW");
			m_geometryPreview = geometryPreview;
		}

		// Detect shader changes before the current frame uses history.
		bool shaderChanged = m_sdfShader.hasRecompiled();
		m_sdfShader.use();
		if (shaderChanged || m_sdfShader.hasRecompiled())
		{
			resetAccumulation(true);
		}

		m_lastCameraMatrix = camera.cameraMatrix;
		if ((m_config.enableSdf3DTexture || m_config.enableSliceInspector)
			&& m_currentSceneIndex >= 0
			&& m_currentSceneIndex < static_cast<int>(m_sceneVolumes.size())
			&& (m_sceneVolumes[m_currentSceneIndex].distance.id == 0 || m_config.realtimeSdfUpdate))
		{
			generateSdf3DTexture(m_currentSceneIndex);
		}

		auto* queries = m_config.collectGpuTimings ? beginFrameGpuTiming() : nullptr;

		bool cameraMoved = (m_oldCameraView != camera.view || m_prevCameraMatrix != camera.cameraMatrix);
		if (cameraMoved)
		{
			m_frameCounter = 0;
			m_oldCameraView = camera.view;
		}

		if (m_firstFrame)
		{
			m_prevCameraMatrix = camera.cameraMatrix;
			m_firstFrame = false;
		}
		glm::mat4 prevCamMatrix = m_prevCameraMatrix;

		// -------------------------------------------------------------
		// 1. GBuffer Rasterization Pass (Mesh geometry)
		// -------------------------------------------------------------
		glViewport(0, 0, m_config.renderWidth, m_config.renderHeight);
		m_gbufferFbo.bind();

		const GLenum drawBuffers[4] = {
			GL_COLOR_ATTACHMENT0,
			GL_COLOR_ATTACHMENT1,
			GL_COLOR_ATTACHMENT2,
			GL_COLOR_ATTACHMENT3
		};
		glDrawBuffers(4, drawBuffers);

		glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
		glClearDepth(1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

		glEnable(GL_DEPTH_TEST);
		glDepthFunc(GL_LESS);
		glDepthMask(GL_TRUE);
		glEnable(GL_CULL_FACE);
		glCullFace(GL_BACK);

		// -------------------------------------------------------------
		// 2. Primary Path Tracing Pass
		// -------------------------------------------------------------
		const bool meshView = m_config.showTexturedMeshes;
		if (meshView != m_previousMeshView)
		{
			resetAccumulation(true);
			m_previousMeshView = meshView;
		}
		if (meshView && m_sdfModel.isValid())
			drawStaticModel(camera, true);
		const bool useDynamicMesh = m_config.dynamicObject == DynamicObject::MovingMesh;
		m_hasDynamicField = scene.hasDynamicObject && (!useDynamicMesh || m_dynamicModel.isValid());
		const bool useReference = m_hasDynamicField && useDynamicMesh && m_config.useDynamicReference
			&& canRunExactSdf(m_dynamicModel, m_config.dynamicResolution);
		const glm::vec3 previousCenter = m_dynamicCenter;
		const glm::mat3 previousRotation = m_dynamicRotation;
		const float previousBoxStretch = m_boxStretch;
		if (m_hasDynamicField)
		{
			const int dynamicRes = clampedDynamicResolution(m_config.dynamicResolution);
			const float dynamicSize = clampedDynamicGridSize(m_config.dynamicGridSize);
			if (dynamicRes != m_builtDynamicResolution || dynamicSize != m_builtDynamicGridSize)
			{
				if (m_builtDynamicResolution != 0)
				{
					m_clearDynamicSeeds = true;
					resetAccumulation(true);
				}
				m_builtDynamicResolution = dynamicRes;
				m_builtDynamicGridSize = dynamicSize;
			}
			updateDynamicPose(time);
			const bool inView = gridInView(camera.cameraMatrix, m_dynamicCenter, m_dynamicRotation, dynamicSize);
			if (inView)
			{
				if (!meshView && m_config.enableSdf3DTexture && m_sdfModel.isValid())
					drawStaticModel(camera, false);
				drawDynamicObject(camera, time);
			}
			if (m_clearDynamicSeeds || useReference != m_previousDynamicReference)
				resetAccumulation(true);
			m_previousDynamicReference = useReference;
			const bool referenceStale = useReference
				&& (!m_dynamicReference.id
					|| m_dynamicReferenceResolution != dynamicRes
					|| m_dynamicReferenceGridSize != dynamicSize);
			const bool updateCapture = inView || m_clearDynamicSeeds || !useDynamicMesh;
			if (updateCapture || referenceStale)
			{
				if (queries)
				{
					queries->builtDynamicField = true;
					queries->dynamicEpoch = m_dynamicStatsEpoch;
					glQueryCounter(queries->timestamps[FrameGpuQueries::DynamicFieldStart], GL_TIMESTAMP);
				}
				if (updateCapture)
				{
					if (queries)
					{
						queries->capturedDynamicStages = true;
						const AsyncStageTimestamps stageTimestamps{
							queries->timestamps[FrameGpuQueries::DynamicCaptureStart],
							queries->timestamps[FrameGpuQueries::DynamicClearEnd],
							queries->timestamps[FrameGpuQueries::DynamicSplatEnd],
							queries->timestamps[FrameGpuQueries::DynamicSeedEnd],
							queries->timestamps[FrameGpuQueries::DynamicFloodEnd],
							queries->timestamps[FrameGpuQueries::DynamicFinalizeEnd],
							m_dynamicStatsBuffer,
							static_cast<GLintptr>(queries->statsSlot * sizeof(CaptureDispatchStats))
						};
						buildDynamicField(&stageTimestamps);
					}
					else
					{
						buildDynamicField();
					}
				}
				if (useReference) buildDynamicReference();
				if (queries)
					glQueryCounter(queries->timestamps[FrameGpuQueries::DynamicFieldEnd], GL_TIMESTAMP);
			}
			if (!usePrimary) m_frameCounter = 0;
		}
		bool shouldRaymarch = usePrimary || (m_frameCounter < m_config.maxAccumulationFrames);

		if (shouldRaymarch)
		{
			int prevAccumIdx = m_accumIdx;
			if (!usePrimary)
			{
				m_accumIdx = (m_accumIdx + 1) % 2;
				m_accumFbo[m_accumIdx].bind();
				const GLenum singleBuf[1] = { GL_COLOR_ATTACHMENT0 };
				glDrawBuffers(1, singleBuf);
				glReadBuffer(GL_COLOR_ATTACHMENT0);
			}
			else
			{
				m_primaryFbo.bind();
				const GLenum primaryBuffers[4] = {
					GL_COLOR_ATTACHMENT0,
					GL_COLOR_ATTACHMENT1,
					GL_COLOR_ATTACHMENT2,
					GL_COLOR_ATTACHMENT3
				};
				glDrawBuffers(4, primaryBuffers);
				glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
				glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			}

			m_sdfShader.use();

			float shaderFov = 1.0f / std::tan(glm::radians(camera.fov) * 0.5f);
			m_sdfShader.setUniform("u_camMatrix", camera.view);
			m_sdfShader.setUniform("u_fov", shaderFov);
			m_sdfShader.setUniform("u_time", static_cast<float>(time));
			m_sdfShader.setUniform("u_resolution", glm::vec2(m_config.renderWidth, m_config.renderHeight));
			m_sdfShader.setUniform("u_near", camera.nearPlane);
			m_sdfShader.setUniform("u_far", camera.farPlane);
			m_sdfShader.setUniform("u_meshView", meshView ? 1 : 0);
			m_sdfShader.setUniform("u_hasDynamicField", m_hasDynamicField ? 1 : 0);
			if (m_hasDynamicField)
			{
				setDynamicBounds(m_sdfShader, m_dynamicCenter, m_dynamicRotation, clampedDynamicGridSize(m_config.dynamicGridSize));
				const Texture3D& field = useReference ? m_dynamicReference : m_dynamicDistance;
				field.bind(10);
				m_dynamicDistance.bind(11);
			}
			m_sdfShader.setUniform("u_frameCounter", m_frameCounter);
			m_sdfShader.setUniform("u_rayBounces", m_config.rayBounces);
			m_sdfShader.setUniform("u_contrast", m_config.contrast);
			m_sdfShader.setUniform("u_enableDenoising", usePrimary ? 1 : 0);
			m_sdfShader.setUniform("u_demodulateAlbedo", demodulateAlbedo ? 1 : 0);

			// 3D SDF Texture Parameters
			m_sdfShader.setUniform("u_enableSdf3DTexture", m_config.enableSdf3DTexture ? 1 : 0);
			m_sdfShader.setUniform("u_sdfTextureWorldSize", m_config.sdfTextureWorldSize);
			m_sdfShader.setUniform("u_sdfTextureOffset", m_config.sdfTextureOffset);
			m_sdfShader.setUniform("u_sdfTextureMaterialId", m_config.sdfTextureMaterialId);
			m_sdfShader.setUniform("u_unsignedMeshDistance", m_config.unsignedMeshDistance ? 1 : 0);
			const bool reduceStep = m_config.reduceExactSdfStep || m_config.unsignedMeshDistance
				|| m_config.sdfMethod != SdfMethod::ExactBaseline;
			m_sdfShader.setUniform("u_sdfStepScale", reduceStep ? Config::reducedSdfStepScale : 1.0f);

			// Materials
			for (int i = 0; i < 16; ++i)
			{
				std::string prefix = "u_materials[" + std::to_string(i) + "].";
				if (i < static_cast<int>(scene.materials.size()))
				{
					const auto& mat = scene.materials[i];
					m_sdfShader.setUniform(prefix + "color", mat.color);
					m_sdfShader.setUniform(prefix + "metallic", mat.metallic);
					m_sdfShader.setUniform(prefix + "roughness", mat.roughness);
					m_sdfShader.setUniform(prefix + "pattern", static_cast<int>(mat.pattern));
					m_sdfShader.setUniform(prefix + "patternScale", mat.patternScale);
					m_sdfShader.setUniform(prefix + "secondaryColor", mat.secondaryColor);
					m_sdfShader.setUniform(prefix + "emission", mat.emission);
				}
				else
				{
					m_sdfShader.setUniform(prefix + "color", glm::vec4(1.0f));
					m_sdfShader.setUniform(prefix + "metallic", 0.0f);
					m_sdfShader.setUniform(prefix + "roughness", 1.0f);
					m_sdfShader.setUniform(prefix + "pattern", 0);
					m_sdfShader.setUniform(prefix + "patternScale", 1.0f);
					m_sdfShader.setUniform(prefix + "secondaryColor", glm::vec4(0.0f));
					m_sdfShader.setUniform(prefix + "emission", 0.0f);
				}
			}

			// Lights
			int numLights = std::min(static_cast<int>(scene.lights.size()), 8);
			m_sdfShader.setUniform("u_numLights", numLights);
			for (int i = 0; i < numLights; ++i)
			{
				std::string prefix = "u_lights[" + std::to_string(i) + "].";
				m_sdfShader.setUniform(prefix + "position", scene.lights[i].position);
				m_sdfShader.setUniform(prefix + "direction", scene.lights[i].direction);
				m_sdfShader.setUniform(prefix + "color", scene.lights[i].color);
				m_sdfShader.setUniform(prefix + "type", static_cast<int>(scene.lights[i].type));
			}

			// Bind G-buffer and accumulation textures
			m_sdfShader.setUniform("t_previousColor", 0);
			m_accumTexture[prevAccumIdx].bind(0);

			m_sdfShader.setUniform("t_depthTexture", 1);
			m_depthTexture.bind(1);

			m_sdfShader.setUniform("t_sdfTexture3D", 2);
			if (m_currentSceneIndex >= 0 && m_currentSceneIndex < static_cast<int>(m_sceneVolumes.size()))
			{
				const MeshVolume& volume = m_sceneVolumes[m_currentSceneIndex];
				volume.distance.bind(2);
			}

			m_sdfShader.setUniform("t_gbufferAlbedo", 3);
			m_gbufferAlbedo.bind(3);

			m_sdfShader.setUniform("t_gbufferWorldPos", 4);
			m_gbufferWorldPos.bind(4);

			m_sdfShader.setUniform("t_gbufferNormal", 5);
			m_gbufferNormal.bind(5);

			m_sdfShader.setUniform("t_gbufferMaterial", 6);
			m_gbufferMaterial.bind(6);

			m_sdfShader.setUniform("u_enableBlueNoise", (m_config.enableBlueNoise && m_blueNoiseAvailable) ? 1 : 0);
			m_sdfShader.setUniform("u_noiseFrameIndex", m_noiseFrameCounter);
			m_sdfShader.setUniform("u_samplingSeed", m_samplingSeed);

			m_sdfShader.setUniform("t_stbn0", 8);
			m_stbnTexture0.bind(8);

			m_sdfShader.setUniform("t_stbn1", 9);
			m_stbnTexture1.bind(9);

			glDisable(GL_DEPTH_TEST);
			if (queries)
			{
				glQueryCounter(queries->timestamps[FrameGpuQueries::TraceStart], GL_TIMESTAMP);
			}
			m_quad.draw();
			if (queries)
			{
				glQueryCounter(queries->timestamps[FrameGpuQueries::TraceEnd], GL_TIMESTAMP);
				queries->traced = true;
			}
			glEnable(GL_DEPTH_TEST);
		}

		// -------------------------------------------------------------
		// 3. SVGF Denoising Pipeline
		// -------------------------------------------------------------
		const Texture* finalFilteredTexture = geometryPreview ? &m_primaryIllum : nullptr;

		if (m_config.enableDenoising && !geometryPreview)
		{
			int prevTempIdx = (m_temporalIdx + 1) % 2;

			// --- Pass 3.1: Temporal Reprojection & Moments Pass ---
			m_temporalFbo[m_temporalIdx].bind();
			const GLenum tempBuffers[4] = {
				GL_COLOR_ATTACHMENT0,
				GL_COLOR_ATTACHMENT1,
				GL_COLOR_ATTACHMENT2,
				GL_COLOR_ATTACHMENT3
			};
			glDrawBuffers(4, tempBuffers);

			m_temporalShader.use();
			if (m_temporalShader.hasRecompiled()) m_historyValid = false;
			m_temporalShader.setUniform("u_resetHistory", m_historyValid ? 0 : 1);
			m_temporalShader.setUniform("u_prevViewProj", prevCamMatrix);
			m_temporalShader.setUniform("u_resolution", glm::vec2(m_config.renderWidth, m_config.renderHeight));
			m_temporalShader.setUniform("u_alpha", m_config.temporalAlpha);
			// The history cap must allow alpha to reach u_alpha.
			float maxHistory = std::max(float(std::max(m_config.maxHistoryFrames, 1)),
				std::ceil(1.0f / std::max(m_config.temporalAlpha, 1e-3f)));
			m_temporalShader.setUniform("u_maxHistory", maxHistory);
			const bool dynamicMoved = m_hasDynamicField
				&& (m_dynamicCenter != previousCenter || m_dynamicRotation != previousRotation);
			glm::mat4 dynamicPrevFromCurr(1.0f);
			if (dynamicMoved)
			{
				const glm::mat4 prevPose = glm::translate(glm::mat4(1.0f), previousCenter) * glm::mat4(previousRotation);
				const glm::mat4 invCurrPose = glm::mat4(glm::transpose(m_dynamicRotation))
					* glm::translate(glm::mat4(1.0f), -m_dynamicCenter);
				dynamicPrevFromCurr = prevPose * invCurrPose;
			}
			m_temporalShader.setUniform("u_dynamicPrevFromCurr", dynamicPrevFromCurr);
			m_temporalShader.setUniform("u_dynamicMoved", dynamicMoved ? 1 : 0);
			const bool boxDeformed = m_hasDynamicField && !useDynamicMesh
				&& (m_boxStretch != previousBoxStretch || m_config.boxThicknessMm != m_previousBoxThicknessMm);
			m_previousBoxThicknessMm = m_config.boxThicknessMm;
			m_temporalShader.setUniform("u_rejectDynamic", boxDeformed ? 1 : 0);
			m_temporalShader.setUniform("u_cameraMoved", cameraMoved ? 1 : 0);
			m_temporalShader.setUniform("u_historyFixFrames", m_config.atrousIterations > 0 ? float(std::max(m_config.historyFixFrames, 0)) : 0.0f);

			// Current frame inputs
			m_temporalShader.setUniform("t_currIllum", 0);
			m_primaryIllum.bind(0);

			m_temporalShader.setUniform("t_currNormal", 1);
			m_primaryNormal.bind(1);

			m_temporalShader.setUniform("t_currWorldPos", 2);
			m_primaryWorldPos.bind(2);

			// Previous history inputs
			m_temporalShader.setUniform("t_prevIllum", 4);
			m_temporalIllum[prevTempIdx].bind(4);

			m_temporalShader.setUniform("t_prevMoments", 5);
			m_temporalMoments[prevTempIdx].bind(5);

			m_temporalShader.setUniform("t_prevNormal", 6);
			m_temporalNormal[prevTempIdx].bind(6);

			m_temporalShader.setUniform("t_prevWorldPos", 7);
			m_temporalWorldPos[prevTempIdx].bind(7);

			glDisable(GL_DEPTH_TEST);
			m_quad.draw();
			glEnable(GL_DEPTH_TEST);

			// --- Pass 3.2: Multi-Scale A-Trous Wavelet Filter Passes ---
			finalFilteredTexture = &m_temporalIllum[m_temporalIdx];

			int iterations = std::clamp(m_config.atrousIterations, 0, 5);
			for (int i = 0; i < iterations; ++i)
			{
				Framebuffer& targetFbo = (i % 2 == 0) ? m_atrousPingFbo : m_atrousPongFbo;
				targetFbo.bind();
				const GLenum singleBuf[1] = { GL_COLOR_ATTACHMENT0 };
				glDrawBuffers(1, singleBuf);

				m_atrousShader.use();
				int stepSize = 1 << i; // 1, 2, 4, 8, 16
				m_atrousShader.setUniform("u_stepSize", stepSize);
				m_atrousShader.setUniform("u_resolution", glm::vec2(m_config.renderWidth, m_config.renderHeight));
				m_atrousShader.setUniform("u_phiNormal", m_config.phiNormal);
				m_atrousShader.setUniform("u_phiDepth", m_config.phiDepth);
				m_atrousShader.setUniform("u_phiLuminance", m_config.phiLuminance);

				const Texture* inputTex = nullptr;
				if (i == 0)
				{
					inputTex = &m_temporalIllum[m_temporalIdx];
				}
				else if (i % 2 == 1)
				{
					inputTex = &m_atrousPingTexture;
				}
				else
				{
					inputTex = &m_atrousPongTexture;
				}

				m_atrousShader.setUniform("t_illumination", 0);
				inputTex->bind(0);

				m_atrousShader.setUniform("t_normal", 1);
				m_primaryNormal.bind(1);

				m_atrousShader.setUniform("t_worldPos", 2);
				m_primaryWorldPos.bind(2);

				m_atrousShader.setUniform("t_moments", 3);
				m_temporalMoments[m_temporalIdx].bind(3);
				m_atrousShader.setUniform("t_albedo", 4);
				m_primaryAlbedo.bind(4);
				m_atrousShader.setUniform("u_demodulateAlbedo", demodulateAlbedo ? 1 : 0);
				m_atrousShader.setUniform("u_alpha", m_config.temporalAlpha);
				m_atrousShader.setUniform("u_maxRadiusScale", m_config.maxFilterRadiusScale);

				glDisable(GL_DEPTH_TEST);
				m_quad.draw();
				glEnable(GL_DEPTH_TEST);

				if (i % 2 == 0)
				{
					finalFilteredTexture = &m_atrousPingTexture;
				}
				else
				{
					finalFilteredTexture = &m_atrousPongTexture;
				}
			}
			m_historyValid = true;
		}
		else
		{
			m_historyValid = false;
		}

		// -------------------------------------------------------------
		// 4. Resolve Pass (Modulation, Debug Views, sRGB Conversion)
		// -------------------------------------------------------------
		m_resolvedFbo.bind();
		glViewport(0, 0, m_config.renderWidth, m_config.renderHeight);
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);

		m_resolveShader.use();
		m_resolveShader.setUniform("u_debugView", geometryPreview && m_config.debugView < 4 ? 0 : m_config.debugView);
		m_resolveShader.setUniform("u_demodulateAlbedo", demodulateAlbedo ? 1 : 0);
		m_resolveShader.setUniform("u_contrast", m_config.contrast);
		m_resolveShader.setUniform("u_enableDenoising", usePrimary ? 1 : 0);
		m_resolveShader.setUniform("u_enableSliceInspector", m_config.enableSliceInspector ? 1 : 0);
		m_resolveShader.setUniform("u_sliceAxis", m_config.sliceAxis);
		m_resolveShader.setUniform("u_slicePosition", m_config.slicePosition);
		m_resolveShader.setUniform("u_sliceViewMode", m_config.sliceViewMode);
		m_resolveShader.setUniform("u_sdfWorldSize", m_config.sdfTextureWorldSize);
		m_resolveShader.setUniform("u_resolution", std::max(m_config.sdfTextureResolution, 8));

		m_resolveShader.setUniform("t_sdfTexture3D", 4);
		m_resolveShader.setUniform("t_refSdfTexture3D", 5);
		if (m_currentSceneIndex >= 0 && m_currentSceneIndex < static_cast<int>(m_sceneVolumes.size())
			&& m_sceneVolumes[m_currentSceneIndex].distance.id != 0)
		{
			m_sceneVolumes[m_currentSceneIndex].distance.bind(4);
			if (m_referenceSdfTexture.id != 0)
			{
				m_referenceSdfTexture.bind(5);
			}
			else
			{
				m_sceneVolumes[m_currentSceneIndex].distance.bind(5);
			}
		}

		if (finalFilteredTexture)
		{
			m_resolveShader.setUniform("t_filteredIllum", 0);
			finalFilteredTexture->bind(0);

			m_resolveShader.setUniform("t_albedo", 1);
			m_primaryAlbedo.bind(1);

			m_resolveShader.setUniform("t_rawIllum", 2);
			m_primaryIllum.bind(2);

			m_resolveShader.setUniform("t_normal", 3);
			m_primaryNormal.bind(3);
		}
		else
		{
			m_resolveShader.setUniform("t_filteredIllum", 0);
			m_accumTexture[m_accumIdx].bind(0);

			m_resolveShader.setUniform("t_albedo", 1);
			m_primaryAlbedo.bind(1);

			m_resolveShader.setUniform("t_rawIllum", 2);
			m_accumTexture[m_accumIdx].bind(2);

			m_resolveShader.setUniform("t_normal", 3);
			m_primaryNormal.bind(3);
		}

		glDisable(GL_DEPTH_TEST);
		m_quad.draw();
		glEnable(GL_DEPTH_TEST);

		// -------------------------------------------------------------
		// 5. Post-Processing Anti-Aliasing (FXAA)
		// -------------------------------------------------------------
		m_outputFbo.bind();
		glViewport(0, 0, m_config.renderWidth, m_config.renderHeight);
		const GLenum singleBuf[1] = { GL_COLOR_ATTACHMENT0 };
		glDrawBuffers(1, singleBuf);

		m_fxaaShader.use();
		m_fxaaShader.setUniform("t_screen", 0);
		m_resolvedTexture.bind(0);
		m_fxaaShader.setUniform("u_enableFxaa", m_config.enableFxaa ? 1 : 0);
		m_fxaaShader.setUniform("u_fxaaMode", m_config.fxaaMode);
		m_fxaaShader.setUniform("u_edgeThreshold", m_config.fxaaThreshold);
		m_fxaaShader.setUniform("u_texelSize", glm::vec2(1.0f / m_config.renderWidth, 1.0f / m_config.renderHeight));

		glDisable(GL_DEPTH_TEST);
		m_quad.draw();
		drawVolumeBounds();
		glEnable(GL_DEPTH_TEST);

		// -------------------------------------------------------------
		// 6. Final Upscale & Screen Presentation Pass
		// -------------------------------------------------------------
		int targetWidth = (displayWidth > 0) ? displayWidth : static_cast<int>(m_config.renderWidth);
		int targetHeight = (displayHeight > 0) ? displayHeight : static_cast<int>(m_config.renderHeight);

		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glViewport(0, 0, targetWidth, targetHeight);
		glDrawBuffer(GL_BACK);

		m_outputTexture.bind(0);
		GLint upscaleFilterMode = (m_config.upscaleFilter == 1) ? GL_LINEAR : GL_NEAREST;
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, upscaleFilterMode);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, upscaleFilterMode);

		m_blitShader.use();
		m_blitShader.setUniform("t_texture", 0);

		glDisable(GL_DEPTH_TEST);
		m_quad.draw();
		glEnable(GL_DEPTH_TEST);
		if (queries)
		{
			glQueryCounter(queries->timestamps[FrameGpuQueries::RenderEnd], GL_TIMESTAMP);
		}

		// Advance temporal state
		m_temporalIdx = (m_temporalIdx + 1) % 2;
		m_prevCameraMatrix = camera.cameraMatrix;
		if (shouldRaymarch)
		{
			m_frameCounter++;
		}
	}

	void PathTracerPipeline::saveScreenshot(const std::string& filename)
	{
		if (m_geometryPreview)
		{
			m_outputTexture.saveToDisk(filename);
			return;
		}

		m_resolvedFbo.bind();
		glViewport(0, 0, m_config.renderWidth, m_config.renderHeight);
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);

		m_resolveShader.use();
		m_resolveShader.setUniform("u_debugView", m_config.debugView);
		m_resolveShader.setUniform("u_demodulateAlbedo", m_config.demodulateAlbedo ? 1 : 0);
		m_resolveShader.setUniform("u_contrast", m_config.contrast);
		m_resolveShader.setUniform("u_enableDenoising", m_config.enableDenoising ? 1 : 0);
		m_resolveShader.setUniform("u_enableSliceInspector", m_config.enableSliceInspector ? 1 : 0);
		m_resolveShader.setUniform("u_sliceAxis", m_config.sliceAxis);
		m_resolveShader.setUniform("u_slicePosition", m_config.slicePosition);
		m_resolveShader.setUniform("u_sliceViewMode", m_config.sliceViewMode);
		m_resolveShader.setUniform("u_sdfWorldSize", m_config.sdfTextureWorldSize);
		m_resolveShader.setUniform("u_resolution", std::max(m_config.sdfTextureResolution, 8));

		m_resolveShader.setUniform("t_sdfTexture3D", 4);
		m_resolveShader.setUniform("t_refSdfTexture3D", 5);
		if (m_currentSceneIndex >= 0 && m_currentSceneIndex < static_cast<int>(m_sceneVolumes.size())
			&& m_sceneVolumes[m_currentSceneIndex].distance.id != 0)
		{
			m_sceneVolumes[m_currentSceneIndex].distance.bind(4);
			if (m_referenceSdfTexture.id != 0)
			{
				m_referenceSdfTexture.bind(5);
			}
			else
			{
				m_sceneVolumes[m_currentSceneIndex].distance.bind(5);
			}
		}

		if (m_config.enableDenoising)
		{
			const Texture* finalTex = nullptr;
			int iterations = std::clamp(m_config.atrousIterations, 0, 5);
			if (iterations <= 0)
			{
				int prevTempIdx = (m_temporalIdx + 1) % 2;
				finalTex = &m_temporalIllum[prevTempIdx];
			}
			else if ((iterations - 1) % 2 == 0)
			{
				finalTex = &m_atrousPingTexture;
			}
			else
			{
				finalTex = &m_atrousPongTexture;
			}

			m_resolveShader.setUniform("t_filteredIllum", 0);
			finalTex->bind(0);

			m_resolveShader.setUniform("t_albedo", 1);
			m_primaryAlbedo.bind(1);

			m_resolveShader.setUniform("t_rawIllum", 2);
			m_primaryIllum.bind(2);

			m_resolveShader.setUniform("t_normal", 3);
			m_primaryNormal.bind(3);
		}
		else
		{
			m_resolveShader.setUniform("t_filteredIllum", 0);
			m_accumTexture[m_accumIdx].bind(0);

			m_resolveShader.setUniform("t_albedo", 1);
			m_primaryAlbedo.bind(1);

			m_resolveShader.setUniform("t_rawIllum", 2);
			m_accumTexture[m_accumIdx].bind(2);

			m_resolveShader.setUniform("t_normal", 3);
			m_primaryNormal.bind(3);
		}

		glDisable(GL_DEPTH_TEST);
		m_quad.draw();
		glEnable(GL_DEPTH_TEST);

		// Post-process FXAA into m_outputFbo for file export
		m_outputFbo.bind();
		glViewport(0, 0, m_config.renderWidth, m_config.renderHeight);
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);

		m_fxaaShader.use();
		m_fxaaShader.setUniform("t_screen", 0);
		m_resolvedTexture.bind(0);
		m_fxaaShader.setUniform("u_enableFxaa", m_config.enableFxaa ? 1 : 0);
		m_fxaaShader.setUniform("u_fxaaMode", m_config.fxaaMode);
		m_fxaaShader.setUniform("u_edgeThreshold", m_config.fxaaThreshold);
		m_fxaaShader.setUniform("u_texelSize", glm::vec2(1.0f / m_config.renderWidth, 1.0f / m_config.renderHeight));

		glDisable(GL_DEPTH_TEST);
		m_quad.draw();
		drawVolumeBounds();
		glEnable(GL_DEPTH_TEST);

		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		m_outputTexture.saveToDisk(filename);
	}

	void PathTracerPipeline::debugPixel(int x, int y)
	{
		float pix[4] = { 0 };

		// Read GBuffer
		m_gbufferFbo.bind();
		glReadBuffer(GL_COLOR_ATTACHMENT0); // albedo
		glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, pix);
		std::cout << "[DEBUG " << x << "," << y << "] GBuffer Albedo: " << pix[0] << ", " << pix[1] << ", " << pix[2] << ", " << pix[3] << "\n";

		float depth = 0;
		glReadPixels(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
		std::cout << "[DEBUG " << x << "," << y << "] GBuffer Depth: " << depth << "\n";

		// Read Primary
		m_primaryFbo.bind();
		glReadBuffer(GL_COLOR_ATTACHMENT0); // illum
		glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, pix);
		std::cout << "[DEBUG " << x << "," << y << "] Primary Illum: " << pix[0] << ", " << pix[1] << ", " << pix[2] << ", " << pix[3] << "\n";

		glReadBuffer(GL_COLOR_ATTACHMENT1); // normal
		glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, pix);
		std::cout << "[DEBUG " << x << "," << y << "] Primary Normal: " << pix[0] << ", " << pix[1] << ", " << pix[2] << ", Hit=" << pix[3] << "\n";

		glReadBuffer(GL_COLOR_ATTACHMENT3); // albedo
		glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, pix);
		std::cout << "[DEBUG " << x << "," << y << "] Primary Albedo: " << pix[0] << ", " << pix[1] << ", " << pix[2] << ", " << pix[3] << "\n";

		// Read Temporal
		m_temporalFbo[0].bind();
		glReadBuffer(GL_COLOR_ATTACHMENT0);
		glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, pix);
		std::cout << "[DEBUG " << x << "," << y << "] Temporal Illum: " << pix[0] << ", " << pix[1] << ", " << pix[2] << ", Var=" << pix[3] << "\n";

		// Read Atrous Pong
		m_atrousPongFbo.bind();
		glReadBuffer(GL_COLOR_ATTACHMENT0);
		glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, pix);
		std::cout << "[DEBUG " << x << "," << y << "] Atrous Pong: " << pix[0] << ", " << pix[1] << ", " << pix[2] << ", Var=" << pix[3] << "\n";

		// Read Screen Back Buffer
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glReadBuffer(GL_BACK);
		unsigned char screenPix[4] = { 0 };
		glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, screenPix);
		std::cout << "[DEBUG " << x << "," << y << "] Screen Back Buffer: " << (int)screenPix[0] << ", " << (int)screenPix[1] << ", " << (int)screenPix[2] << "\n";

	}
} // namespace renderer

