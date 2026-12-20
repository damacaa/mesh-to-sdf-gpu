#pragma once

#include <glm/glm.hpp>
#include <imgui.h>
#include <string>

namespace trailer
{
	enum class Language
	{
		En,
		Es
	};

	float clamp01(float x);
	float easeOutCubic(float x);
	float easeInOutCubic(float x);
	float easeOutQuint(float x);

	class TrailerOverlay
	{
	public:
		TrailerOverlay(int width, int height, Language lang = Language::En);
		~TrailerOverlay();

		TrailerOverlay(const TrailerOverlay&) = delete;
		TrailerOverlay& operator=(const TrailerOverlay&) = delete;

		void beginFrame();
		void endFrame();

		void drawLowerThird(
			const char* kicker,
			const char* title,
			const char* subtitle,
			float alpha,
			float slideOffsetPx = 0.0f);

		void drawTopSplitBadges(
			const char* leftLabel,
			const char* rightLabel,
			float splitXNorm,
			float alpha);

		void drawPanelHeader(
			float xMinNorm,
			float xMaxNorm,
			float yTopPxRef,
			const char* label,
			const char* rightBadge,
			float alpha,
			bool accentCyan = true);

		void drawTopBar(
			const char* leftText,
			const char* rightText,
			float alpha);

		void drawTitleCard(
			float localTime,
			float duration,
			const std::string& musicCredit);

		void drawPipelineWalkthrough(
			float localTime,
			float duration,
			float jfaPhase,
			float alpha,
			float gridX0PxRef,
			float gridX1PxRef,
			float gridY0PxRef,
			float gridY1PxRef);

		void drawSlicePlaneOverlay(
			const glm::mat4& viewProj,
			const glm::vec3& volumeOffset,
			float worldSize,
			float slicePosition,
			const glm::vec4& panelRectGl,
			const glm::vec4& uvCrop,
			float alpha);

		void drawSliceLegendBar(
			float yPxRef,
			bool isUnsigned,
			float alpha);

		void drawErrorColorbar(
			float x0PxRef,
			float x1PxRef,
			float yPxRef,
			float alpha);

		void drawCenteredCaption(
			const char* text,
			float yPxRef,
			float alpha);

		void drawSponzaTimingRace(
			float localTime,
			float x0PxRef,
			float x1PxRef,
			float y0PxRef,
			float y1PxRef,
			float alpha);

		void drawTripleTimeBars(
			const float x0PxRef[3],
			const float x1PxRef[3],
			float yPxRef,
			float animProgress,
			float alpha);

		void drawLiveCameraOnlyCard(
			float x0PxRef,
			float x1PxRef,
			float y0PxRef,
			float alpha);

		void drawBenchmarkSlide(
			float localTime,
			float duration,
			float alpha);

		void drawEndCard(
			float localTime,
			float duration,
			const std::string& musicCredit);

		void drawCornerFade(float fadeOutAlpha);

	private:
		ImFont* loadFont(const char* const* candidates, int count, float sizePx, const ImWchar* ranges);
		float s(float pxRef) const { return pxRef * m_scale; }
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
		void drawTextTracked(
			ImDrawList* dl,
			ImFont* font,
			float fontSize,
			ImVec2 pos,
			ImU32 color,
			const char* text,
			float trackingPx);
		float measureTracked(ImFont* font, float fontSize, const char* text, float trackingPx) const;

		int m_width = 1920;
		int m_height = 1080;
		float m_scale = 1.0f;
		Language m_lang = Language::En;

		ImFont* m_sansReg = nullptr;
		ImFont* m_sansBold = nullptr;
		ImFont* m_sansTitle = nullptr;
		ImFont* m_sansBig = nullptr;
		ImFont* m_sansSmall = nullptr;
		ImFont* m_monoReg = nullptr;
		ImFont* m_monoBold = nullptr;
		ImFont* m_monoSmall = nullptr;

		ImVector<ImWchar> m_glyphRanges;
	};
} // namespace trailer
