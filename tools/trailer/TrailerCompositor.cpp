#include "TrailerCompositor.h"

#include <stdexcept>
#include <vector>

#include "stb_image_write.h"

namespace trailer
{
	TrailerCompositor::TrailerCompositor(int width, int height, const std::string& shadersRoot)
		: m_width(width)
		, m_height(height)
	{
		if (m_width <= 0 || m_height <= 0)
		{
			throw std::invalid_argument("Compositor dimensions must be positive.");
		}

		m_shader = renderer::Shader(
			shadersRoot + "/common/screen_plane.vert",
			shadersRoot + "/trailer/composite.frag");

		glGenFramebuffers(1, &m_fbo);
		glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);

		glGenTextures(1, &m_colorTex);
		glBindTexture(GL_TEXTURE_2D, m_colorTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_width, m_height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_colorTex, 0);

		const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		if (status != GL_FRAMEBUFFER_COMPLETE)
		{
			throw std::runtime_error("Trailer compositor framebuffer is incomplete.");
		}

		// Create a 1x1 black fallback texture for unused sampler slots.
		const uint8_t black[4] = { 0, 0, 0, 255 };
		glGenTextures(1, &m_dummyTex);
		glBindTexture(GL_TEXTURE_2D, m_dummyTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, black);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	}

	TrailerCompositor::~TrailerCompositor()
	{
		if (m_dummyTex != 0) glDeleteTextures(1, &m_dummyTex);
		if (m_colorTex != 0) glDeleteTextures(1, &m_colorTex);
		if (m_fbo != 0) glDeleteFramebuffers(1, &m_fbo);
	}

	void TrailerCompositor::bindTarget() const
	{
		glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
		glViewport(0, 0, m_width, m_height);
		glDrawBuffer(GL_COLOR_ATTACHMENT0);
	}

	void TrailerCompositor::renderComposite(
		const CompositeParams& params,
		const renderer::Texture* texA,
		const renderer::Texture* texB,
		const renderer::Texture* texC)
	{
		bindTarget();
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_BLEND);

		m_shader.use();
		m_shader.setUniform("u_mode", params.mode);
		m_shader.setUniform("u_resolution", glm::vec2(static_cast<float>(m_width), static_cast<float>(m_height)));
		m_shader.setUniform("u_time", params.time);
		m_shader.setUniform("u_fade", params.fade);
		m_shader.setUniform("u_vignette", params.vignette);
		m_shader.setUniform("u_zoom", params.zoom);
		m_shader.setUniform("u_splitPos", params.splitPos);
		m_shader.setUniform("u_jfaPhase", params.jfaPhase);
		m_shader.setUniform("u_panelABlend", params.panelABlend);
		m_shader.setUniform("u_rectA", params.rectA);
		m_shader.setUniform("u_rectB", params.rectB);
		m_shader.setUniform("u_rectC", params.rectC);
		m_shader.setUniform("u_uvCropA", params.uvCropA);
		m_shader.setUniform("u_uvCropB", params.uvCropB);
		m_shader.setUniform("u_uvCropC", params.uvCropC);

		auto bindInput = [&](int unit, const renderer::Texture* tex) {
			glActiveTexture(GL_TEXTURE0 + unit);
			const GLuint id = (tex && tex->id != 0) ? tex->id : m_dummyTex;
			glBindTexture(GL_TEXTURE_2D, id);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		};

		m_shader.setUniform("t_texA", 0);
		m_shader.setUniform("t_texB", 1);
		m_shader.setUniform("t_texC", 2);
		bindInput(0, texA);
		bindInput(1, texB);
		bindInput(2, texC);

		m_quad.draw();
	}

	void TrailerCompositor::readFrameRgb24(std::vector<uint8_t>& outRgb) const
	{
		const size_t required = static_cast<size_t>(m_width) * static_cast<size_t>(m_height) * 3u;
		outRgb.resize(required);
		glBindFramebuffer(GL_READ_FRAMEBUFFER, m_fbo);
		glReadBuffer(GL_COLOR_ATTACHMENT0);
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		glReadPixels(0, 0, m_width, m_height, GL_RGB, GL_UNSIGNED_BYTE, outRgb.data());
		glPixelStorei(GL_PACK_ALIGNMENT, 4);
	}

	void TrailerCompositor::savePng(const std::string& path) const
	{
		std::vector<uint8_t> rgb;
		readFrameRgb24(rgb);
		stbi_flip_vertically_on_write(1);
		if (!stbi_write_png(path.c_str(), m_width, m_height, 3, rgb.data(), m_width * 3))
		{
			throw std::runtime_error("Cannot write PNG snapshot: " + path);
		}
	}
} // namespace trailer
