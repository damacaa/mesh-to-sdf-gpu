#pragma once

#include <glm/glm.hpp>
#include <string>
#include <vector>

#include "renderer/Camera.h"
#include "renderer/PathTracerPipeline.h"
#include "renderer/Scenes.h"
#include "TrailerCompositor.h"
#include "TrailerOverlay.h"

namespace trailer
{
	struct ShotDescriptor
	{
		int index = 0;
		const char* id = "";
		const char* title = "";
		double startSec = 0.0;
		double endSec = 0.0;
		const char* cueNote = "";
	};

	struct KeyframeSpec
	{
		double timeSec = 0.0;
		const char* filename = "";
	};

	class TrailerTimeline
	{
	public:
		static constexpr double kDurationSec = 96.0;
		static constexpr double kBpm = 120.0;
		static constexpr double kBarSec = 2.0;

		TrailerTimeline(
			int outWidth,
			int outHeight,
			int renderWidth,
			int renderHeight,
			int fps,
			const std::string& shadersRoot,
			const std::string& assetsRoot,
			const std::string& musicCredit,
			int subframes = 1,
			int atrousIterations = 2,
			int boxSubframes = 0,
			Language lang = Language::En);

		const std::vector<ShotDescriptor>& getShots() const { return m_shots; }
		const std::vector<KeyframeSpec>& getDefaultKeyframes() const { return m_keyframes; }

		int findShotIndex(double timeSec) const;
		void prepareShot(int shotIdx, double shotTimeSec);
		void renderFrame(double globalTimeSec, TrailerCompositor& compositor, TrailerOverlay& overlay);

		void writeCueSheet(const std::string& path) const;

	private:
		void resetPipelineForScene(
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
			bool useDynamicRef = false);

		void warmUp(
			renderer::PathTracerPipeline& pipeline,
			const renderer::Camera& cam,
			const renderer::SceneDefinition& scene,
			int frames,
			double timeSec);

		void renderSubframes(
			renderer::PathTracerPipeline& pipeline,
			const renderer::Camera& cam,
			const renderer::SceneDefinition& scene,
			double timeSec,
			int overridePasses = 0);

		void applyCameraLookAt(
			renderer::Camera& cam,
			const glm::vec3& pos,
			const glm::vec3& target,
			float fovDeg) const;

		const char* tr(const char* en, const char* es) const
		{
			return (m_lang == Language::Es) ? es : en;
		}
		void localizeDecimal(char* buf) const
		{
			if (m_lang != Language::Es || !buf) return;
			for (char* p = buf; *p; ++p)
			{
				if (*p == '.') *p = ',';
			}
		}

		int m_outWidth = 1920;
		int m_outHeight = 1080;
		int m_renderWidth = 1920;
		int m_renderHeight = 1080;
		int m_fps = 60;
		int m_subframes = 1;
		int m_atrousIterations = 2;
		int m_boxSubframes = 1;
		Language m_lang = Language::En;
		std::string m_musicCredit;

		std::vector<renderer::SceneDefinition> m_baseScenes;
		renderer::SceneDefinition m_activeSceneA;
		renderer::SceneDefinition m_activeSceneB;
		renderer::SceneDefinition m_activeSceneC;

		renderer::PathTracerPipeline m_pipelineA;
		renderer::PathTracerPipeline m_pipelineB;
		renderer::PathTracerPipeline m_pipelineC;

		renderer::Camera m_camA;
		renderer::Camera m_camB;
		renderer::Camera m_camC;

		std::vector<ShotDescriptor> m_shots;
		std::vector<KeyframeSpec> m_keyframes;

		int m_currentShot = -1;
		int m_currentSubShot = -1;
		double m_dynClock = 0.0;
	};
} // namespace trailer
