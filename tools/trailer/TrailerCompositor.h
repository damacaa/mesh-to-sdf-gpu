#pragma once

#include <glad/glad.h>
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

#include "renderer/FullscreenQuad.h"
#include "renderer/Shader.h"
#include "renderer/Texture.h"

namespace trailer
{
	struct CompositeParams
	{
		int mode = 0;
		float time = 0.0f;
		float fade = 1.0f;
		float vignette = 0.14f;
		float zoom = 1.0f;
		float splitPos = 0.5f;
		float jfaPhase = 0.0f;
		float panelABlend = 0.0f;
		glm::vec4 rectA{ 0.0f, 0.0f, 0.5f, 1.0f };
		glm::vec4 rectB{ 0.5f, 0.0f, 1.0f, 1.0f };
		glm::vec4 rectC{ 0.0f, 0.0f, 0.0f, 0.0f };
		glm::vec4 uvCropA{ 0.0f, 0.0f, 1.0f, 1.0f };
		glm::vec4 uvCropB{ 0.0f, 0.0f, 1.0f, 1.0f };
		glm::vec4 uvCropC{ 0.0f, 0.0f, 1.0f, 1.0f };
	};

	class TrailerCompositor
	{
	public:
		TrailerCompositor(int width, int height, const std::string& shadersRoot);
		~TrailerCompositor();

		TrailerCompositor(const TrailerCompositor&) = delete;
		TrailerCompositor& operator=(const TrailerCompositor&) = delete;

		void renderComposite(
			const CompositeParams& params,
			const renderer::Texture* texA,
			const renderer::Texture* texB,
			const renderer::Texture* texC = nullptr);

		void bindTarget() const;
		void readFrameRgb24(std::vector<uint8_t>& outRgb) const;
		void savePng(const std::string& path) const;

		int width() const { return m_width; }
		int height() const { return m_height; }

	private:
		int m_width = 0;
		int m_height = 0;
		GLuint m_fbo = 0;
		GLuint m_colorTex = 0;
		GLuint m_dummyTex = 0;
		renderer::Shader m_shader;
		renderer::FullscreenQuad m_quad;
	};
} // namespace trailer
