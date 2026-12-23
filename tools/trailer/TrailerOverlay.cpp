#include "TrailerOverlay.h"

#include <backends/imgui_impl_opengl3.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <stdexcept>

#ifndef PROJECT_SOURCE_DIR
#define PROJECT_SOURCE_DIR "."
#endif

namespace trailer
{
	namespace
	{
		// Minimalist dark academic palette.
		ImU32 rgba(int r, int g, int b, float a)
		{
			const int ai = static_cast<int>(std::clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f);
			return IM_COL32(r, g, b, ai);
		}

		ImU32 colTextPrimary(float a) { return rgba(235, 240, 246, a); }
		ImU32 colTextMuted(float a) { return rgba(154, 168, 188, a); }
		ImU32 colTextDim(float a) { return rgba(112, 126, 146, a); }
		ImU32 colAccentCyan(float a) { return rgba(56, 189, 248, a); }
		ImU32 colAccentAmber(float a) { return rgba(245, 158, 11, a); }
		ImU32 colAccentEmerald(float a) { return rgba(52, 211, 153, a); }
		ImU32 colAccentRed(float a) { return rgba(248, 113, 113, a); }
		ImU32 colSurface(float a) { return rgba(10, 14, 21, a); }
		ImU32 colSurfaceCard(float a) { return rgba(15, 20, 30, a); }
		ImU32 colBorder(float a) { return rgba(226, 232, 240, a); }
		ImU32 colBarBaseline(float a) { return rgba(148, 163, 184, a); }

		const char* const kSansRegFonts[] = {
			"/usr/share/fonts/liberation-sans-fonts/LiberationSans-Regular.ttf",
			PROJECT_SOURCE_DIR "/docs/fonts/Arial.ttf",
		};
		const char* const kSansBoldFonts[] = {
			"/usr/share/fonts/liberation-sans-fonts/LiberationSans-Bold.ttf",
			PROJECT_SOURCE_DIR "/docs/fonts/Arialbd.ttf",
		};
		const char* const kMonoRegFonts[] = {
			"/usr/share/fonts/source-foundry-hack-fonts/Hack-Regular.ttf",
			"/usr/share/fonts/adwaita-mono-fonts/AdwaitaMono-Regular.ttf",
			PROJECT_SOURCE_DIR "/docs/fonts/Arial.ttf",
		};
		const char* const kMonoBoldFonts[] = {
			"/usr/share/fonts/source-foundry-hack-fonts/Hack-Bold.ttf",
			"/usr/share/fonts/adwaita-mono-fonts/AdwaitaMono-Bold.ttf",
			PROJECT_SOURCE_DIR "/docs/fonts/Arialbd.ttf",
		};
	} // namespace

	float clamp01(float x)
	{
		return std::clamp(x, 0.0f, 1.0f);
	}

	float easeOutCubic(float x)
	{
		const float t = clamp01(x);
		const float u = 1.0f - t;
		return 1.0f - u * u * u;
	}

	float easeInOutCubic(float x)
	{
		const float t = clamp01(x);
		if (t < 0.5f) return 4.0f * t * t * t;
		const float u = -2.0f * t + 2.0f;
		return 1.0f - (u * u * u) * 0.5f;
	}

	float easeOutQuint(float x)
	{
		const float t = clamp01(x);
		const float u = 1.0f - t;
		return 1.0f - u * u * u * u * u;
	}

	TrailerOverlay::TrailerOverlay(int width, int height)
		: m_width(width)
		, m_height(height)
		, m_scale(static_cast<float>(height) / 1080.0f)
	{
		IMGUI_CHECKVERSION();
		ImGui::CreateContext();
		ImGuiIO& io = ImGui::GetIO();
		io.IniFilename = nullptr;
		io.LogFilename = nullptr;
		io.DisplaySize = ImVec2(static_cast<float>(m_width), static_cast<float>(m_height));
		io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);

		static const ImWchar extraRanges[] = {
			0x0020, 0x00FF, // Basic Latin + Latin-1 (×, ³, °, ·, á, í, ó)
			0x0100, 0x017F, // Latin Extended-A (ć)
			0x0370, 0x03FF, // Greek (Δ)
			0x2010, 0x209F, // Punctuation, superscripts, and subscripts (–, —, ², ³, ₂)
			0x2200, 0x22FF, // Math operators (−, ≤, ≥, ≈)
			0
		};
		ImFontGlyphRangesBuilder builder;
		builder.AddRanges(extraRanges);
		builder.BuildRanges(&m_glyphRanges);

		const ImWchar* ranges = m_glyphRanges.Data;
		m_sansReg = loadFont(kSansRegFonts, 2, s(26.0f), ranges);
		m_sansBold = loadFont(kSansBoldFonts, 2, s(32.0f), ranges);
		m_sansTitle = loadFont(kSansBoldFonts, 2, s(64.0f), ranges);
		m_sansBig = loadFont(kSansBoldFonts, 2, s(48.0f), ranges);
		m_sansSmall = loadFont(kSansRegFonts, 2, s(20.0f), ranges);
		m_monoReg = loadFont(kMonoRegFonts, 3, s(21.0f), ranges);
		m_monoBold = loadFont(kMonoBoldFonts, 3, s(22.0f), ranges);
		m_monoSmall = loadFont(kMonoRegFonts, 3, s(17.0f), ranges);

		if (!ImGui_ImplOpenGL3_Init("#version 460"))
		{
			ImGui::DestroyContext();
			throw std::runtime_error("Cannot initialize Dear ImGui OpenGL 3 backend.");
		}
	}

	TrailerOverlay::~TrailerOverlay()
	{
		ImGui_ImplOpenGL3_Shutdown();
		if (ImGui::GetCurrentContext())
		{
			ImGui::DestroyContext();
		}
	}

	ImFont* TrailerOverlay::loadFont(const char* const* candidates, int count, float sizePx, const ImWchar* ranges)
	{
		ImGuiIO& io = ImGui::GetIO();
		ImFontConfig cfg;
		cfg.OversampleH = 3;
		cfg.OversampleV = 2;
		cfg.PixelSnapH = true;

		for (int i = 0; i < count; ++i)
		{
			if (std::filesystem::exists(candidates[i]))
			{
				ImFont* font = io.Fonts->AddFontFromFileTTF(candidates[i], sizePx, &cfg, ranges);
				if (font) return font;
			}
		}
		return io.Fonts->AddFontDefault();
	}

	void TrailerOverlay::beginFrame()
	{
		ImGuiIO& io = ImGui::GetIO();
		io.DisplaySize = ImVec2(static_cast<float>(m_width), static_cast<float>(m_height));
		io.DeltaTime = 1.0f / 60.0f;
		ImGui_ImplOpenGL3_NewFrame();
		ImGui::NewFrame();
	}

	void TrailerOverlay::endFrame()
	{
		ImGui::Render();
		ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
	}

	float TrailerOverlay::measureTracked(ImFont* font, float fontSize, const char* text, float trackingPx) const
	{
		if (!text || !text[0]) return 0.0f;
		float total = 0.0f;
		const char* p = text;
		int count = 0;
		while (*p)
		{
			const unsigned char c = static_cast<unsigned char>(*p);
			int len = 1;
			if ((c & 0xE0) == 0xC0) len = 2;
			else if ((c & 0xF0) == 0xE0) len = 3;
			else if ((c & 0xF8) == 0xF0) len = 4;
			total += font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, p, p + len).x;
			p += len;
			++count;
		}
		if (count > 1) total += trackingPx * static_cast<float>(count - 1);
		return total;
	}

	void TrailerOverlay::drawTextTracked(
		ImDrawList* dl,
		ImFont* font,
		float fontSize,
		ImVec2 pos,
		ImU32 color,
		const char* text,
		float trackingPx)
	{
		if (!text || !text[0]) return;
		float x = pos.x;
		const char* p = text;
		while (*p)
		{
			const unsigned char c = static_cast<unsigned char>(*p);
			int len = 1;
			if ((c & 0xE0) == 0xC0) len = 2;
			else if ((c & 0xF0) == 0xE0) len = 3;
			else if ((c & 0xF8) == 0xF0) len = 4;
			dl->AddText(font, fontSize, ImVec2(x, pos.y), color, p, p + len);
			x += font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, p, p + len).x + trackingPx;
			p += len;
		}
	}

	void TrailerOverlay::drawLowerThird(
		const char* kicker,
		const char* title,
		const char* subtitle,
		float alpha,
		float slideOffsetPx)
	{
		const float a = clamp01(alpha);
		if (a <= 0.001f) return;

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		const float padX = s(26.0f);
		const float padY = s(18.0f);
		const float barW = s(4.0f);

		const float kickerSize = m_monoSmall->LegacySize;
		const float titleSize = m_sansBold->LegacySize;
		const float subSize = m_monoReg->LegacySize;

		const float wKicker = measureTracked(m_monoSmall, kickerSize, kicker, s(2.0f));
		const float wTitle = m_sansBold->CalcTextSizeA(titleSize, FLT_MAX, 0.0f, title).x;
		const float wSub = subtitle && subtitle[0]
			? m_monoReg->CalcTextSizeA(subSize, FLT_MAX, 0.0f, subtitle).x
			: 0.0f;

		const float contentW = std::max({ wKicker, wTitle, wSub });
		const float boxW = contentW + padX * 2.0f + barW;
		const float gap1 = s(6.0f);
		const float gap2 = (subtitle && subtitle[0]) ? s(7.0f) : 0.0f;
		const float contentH = kickerSize + gap1 + titleSize + gap2 + ((subtitle && subtitle[0]) ? subSize : 0.0f);
		const float boxH = contentH + padY * 2.0f;

		const float x0 = s(64.0f) - s(slideOffsetPx);
		const float y1 = static_cast<float>(m_height) - s(56.0f);
		const float y0 = y1 - boxH;
		const float x1 = x0 + boxW;

		dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), colSurface(0.84f * a), s(2.0f));
		dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), colBorder(0.14f * a), s(2.0f), 0, std::max(1.0f, s(1.0f)));
		dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + barW, y1), colAccentCyan(a), s(1.0f));

		float ty = y0 + padY;
		const float tx = x0 + barW + padX;
		drawTextTracked(dl, m_monoSmall, kickerSize, ImVec2(tx, ty), colAccentCyan(a), kicker, s(2.0f));
		ty += kickerSize + gap1;
		dl->AddText(m_sansBold, titleSize, ImVec2(tx, ty), colTextPrimary(a), title);
		if (subtitle && subtitle[0])
		{
			ty += titleSize + gap2;
			dl->AddText(m_monoReg, subSize, ImVec2(tx, ty), colTextMuted(a), subtitle);
		}
	}

	void TrailerOverlay::drawTopSplitBadges(
		const char* leftLabel,
		const char* rightLabel,
		float splitXNorm,
		float alpha)
	{
		const float a = clamp01(alpha);
		if (a <= 0.001f) return;

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		const float fontSize = m_monoSmall->LegacySize;
		const float padX = s(16.0f);
		const float padY = s(9.0f);
		const float y0 = s(44.0f);
		const float pillH = fontSize + padY * 2.0f;

		auto drawPill = [&](float cx, const char* text, ImU32 dotCol) {
			const float tw = measureTracked(m_monoSmall, fontSize, text, s(1.4f));
			const float dotR = s(4.0f);
			const float pw = padX * 2.0f + dotR * 2.0f + s(10.0f) + tw;
			const float x0 = std::clamp(cx - pw * 0.5f, s(48.0f), static_cast<float>(m_width) - pw - s(48.0f));
			dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + pw, y0 + pillH), colSurface(0.84f * a), s(3.0f));
			dl->AddRect(ImVec2(x0, y0), ImVec2(x0 + pw, y0 + pillH), colBorder(0.18f * a), s(3.0f), 0, std::max(1.0f, s(1.0f)));
			dl->AddCircleFilled(ImVec2(x0 + padX + dotR, y0 + pillH * 0.5f), dotR, dotCol, 12);
			drawTextTracked(dl, m_monoSmall, fontSize, ImVec2(x0 + padX + dotR * 2.0f + s(10.0f), y0 + padY), colTextPrimary(a), text, s(1.4f));
		};

		const float splitPx = splitXNorm * static_cast<float>(m_width);
		if (leftLabel && leftLabel[0] && splitXNorm > 0.14f)
		{
			drawPill(std::min(splitPx * 0.5f, static_cast<float>(m_width) * 0.30f), leftLabel, colAccentCyan(a));
		}
		if (rightLabel && rightLabel[0] && splitXNorm < 0.86f)
		{
			drawPill(std::max(splitPx + (static_cast<float>(m_width) - splitPx) * 0.5f, static_cast<float>(m_width) * 0.70f), rightLabel, colAccentAmber(a));
		}
	}

	void TrailerOverlay::drawPanelHeader(
		float xMinNorm,
		float xMaxNorm,
		float yTopPxRef,
		const char* label,
		const char* rightBadge,
		float alpha,
		bool accentCyan)
	{
		const float a = clamp01(alpha);
		if (a <= 0.001f) return;

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		const float x0 = xMinNorm * static_cast<float>(m_width);
		const float x1 = xMaxNorm * static_cast<float>(m_width);
		const float y = s(yTopPxRef);
		const float fontSize = m_monoSmall->LegacySize;

		const ImU32 dotCol = accentCyan ? colAccentCyan(a) : colAccentAmber(a);
		dl->AddRectFilled(ImVec2(x0, y + s(2.0f)), ImVec2(x0 + s(4.0f), y + fontSize - s(1.0f)), dotCol);
		drawTextTracked(dl, m_monoSmall, fontSize, ImVec2(x0 + s(14.0f), y), colTextPrimary(a), label, s(1.4f));

		if (rightBadge && rightBadge[0])
		{
			const float rw = m_monoSmall->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, rightBadge).x;
			dl->AddText(m_monoSmall, fontSize, ImVec2(x1 - rw, y), colTextMuted(a), rightBadge);
		}
	}

	void TrailerOverlay::drawTopBar(const char* leftText, const char* rightText, float alpha)
	{
		const float a = clamp01(alpha);
		if (a <= 0.001f) return;

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		const float fontSize = m_monoSmall->LegacySize;
		const float y = s(38.0f);
		const float x0 = s(64.0f);
		const float x1 = static_cast<float>(m_width) - s(64.0f);

		if (leftText && leftText[0])
		{
			drawTextTracked(dl, m_monoSmall, fontSize, ImVec2(x0, y), colTextMuted(a), leftText, s(1.8f));
		}
		if (rightText && rightText[0])
		{
			const float rw = measureTracked(m_monoSmall, fontSize, rightText, s(1.4f));
			drawTextTracked(dl, m_monoSmall, fontSize, ImVec2(x1 - rw, y), colTextDim(a), rightText, s(1.4f));
		}
		dl->AddLine(ImVec2(x0, y + fontSize + s(12.0f)), ImVec2(x1, y + fontSize + s(12.0f)), colBorder(0.10f * a), std::max(1.0f, s(1.0f)));
	}

	void TrailerOverlay::drawTitleCard(float localTime, float duration, const std::string& musicCredit)
	{
		const float fadeIn = easeOutCubic(localTime / 1.0f);
		const float fadeOut = 1.0f - easeInOutCubic((localTime - (duration - 0.85f)) / 0.85f);
		const float a = clamp01(fadeIn * fadeOut);
		if (a <= 0.001f) return;

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		const float cx = static_cast<float>(m_width) * 0.5f;
		const float cy = static_cast<float>(m_height) * 0.5f;

		const char* tags = "OpenGL 4.6 Core  ·  GLSL Compute  ·  1-SPP Path Tracing + SVGF";

		const float rise = s(18.0f) * (1.0f - easeOutQuint(localTime / 1.1f));
		const float kSize = m_monoSmall->LegacySize;
		const float lineHalf = s(220.0f) * easeOutQuint(localTime / 1.0f);
		const float subA = clamp01(easeOutCubic((localTime - 0.25f) / 0.75f) * fadeOut);
		const float tagA = clamp01(easeOutCubic((localTime - 0.55f) / 0.75f) * fadeOut);
		const float tagSize = m_monoReg->LegacySize;
		const float tagW = measureTracked(m_monoReg, tagSize, tags, s(1.6f));

		const char* kicker = "MASTER'S THESIS  ·  REAL-TIME GRAPHICS & GAME ENGINES";
		const char* title = "GPU-Accelerated Signed Distance Fields";
		const char* subtitle = "Polygonal Meshes to 3D Volumes for Interactive Global Illumination";

		const float kw = measureTracked(m_monoSmall, kSize, kicker, s(3.6f));
		drawTextTracked(dl, m_monoSmall, kSize, ImVec2(cx - kw * 0.5f, cy - s(118.0f) + rise), colAccentCyan(a), kicker, s(3.6f));

		// Expanding horizontal rule.
		dl->AddLine(
			ImVec2(cx - lineHalf, cy - s(80.0f) + rise),
			ImVec2(cx + lineHalf, cy - s(80.0f) + rise),
			colBorder(0.32f * a),
			std::max(1.0f, s(1.5f)));

		const float tSize = m_sansTitle->LegacySize;
		const float tw = m_sansTitle->CalcTextSizeA(tSize, FLT_MAX, 0.0f, title).x;
		dl->AddText(m_sansTitle, tSize, ImVec2(cx - tw * 0.5f, cy - s(52.0f) + rise * 0.8f), colTextPrimary(a), title);

		const float subSize = m_sansReg->LegacySize * 1.12f;
		const float sw = m_sansReg->CalcTextSizeA(subSize, FLT_MAX, 0.0f, subtitle).x;
		dl->AddText(m_sansReg, subSize, ImVec2(cx - sw * 0.5f, cy + s(32.0f) + rise * 0.5f), colTextMuted(subA), subtitle);

		drawTextTracked(dl, m_monoReg, tagSize, ImVec2(cx - tagW * 0.5f, cy + s(116.0f)), colTextDim(tagA), tags, s(1.6f));

		if (!musicCredit.empty())
		{
			const float mcSize = m_monoSmall->LegacySize * 0.9f;
			dl->AddText(m_monoSmall, mcSize, ImVec2(s(64.0f), static_cast<float>(m_height) - s(48.0f)), colTextDim(tagA), musicCredit.c_str());
		}
	}

	void TrailerOverlay::drawPipelineWalkthrough(
		float localTime,
		float duration,
		float jfaPhase,
		float alpha,
		float gridX0PxRef,
		float gridX1PxRef,
		float gridY0PxRef,
		float gridY1PxRef)
	{
		const float a = clamp01(alpha);
		if (a <= 0.001f) return;

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		drawTopBar(
			"02 · HOW IT WORKS",
			"FROM POLYGONAL MESH TO 3D SIGNED DISTANCE FIELD",
			a);

		// Determine active stage [0..3] from jfaPhase.
		int activeStage = 0;
		if (jfaPhase >= 0.84f) activeStage = 3;
		else if (jfaPhase >= 0.40f) activeStage = 2;
		else if (jfaPhase >= 0.20f) activeStage = 1;

		// Left column: 4 connected vertical step cards.
		const float colX0 = s(84.0f);
		const float colX1 = s(920.0f);
		const float cardTop0 = s(198.0f);
		const float cardH = s(142.0f);
		const float cardGap = s(44.0f);

		struct StepInfo
		{
			const char* kicker;
			const char* title;
			const char* line1;
		};
		const StepInfo steps[4] = {
			{
				"STEP 1",
				"Polygonal Mesh",
				"Input triangle soup (SSBO) or live G-Buffer surface"
			},
			{
				"STEP 2",
				"Seed Voxel Shell",
				"Store nearest surface points in boundary voxels"
			},
			{
				"STEP 3",
				"Jump Flooding (JFA+1)",
				"Propagate nearest seeds in log₂(V)+1 parallel passes"
			},
			{
				"STEP 4",
				"Signed Distance Field",
				"Compute Euclidean distance + sign (or unsigned mode)"
			},
		};

		for (int i = 0; i < 4; ++i)
		{
			const float y0 = cardTop0 + (cardH + cardGap) * static_cast<float>(i);
			const float y1 = y0 + cardH;

			const bool isActive = (i == activeStage);
			const bool isDone = (i < activeStage);

			const float cardBgA = isActive ? 0.94f : (isDone ? 0.72f : 0.46f);
			const float textA = isActive ? 1.0f : (isDone ? 0.76f : 0.42f);
			const ImU32 barCol = isActive
				? colAccentCyan(a)
				: (isDone ? rgba(56, 189, 248, 0.48f * a) : colBorder(0.18f * a));
			const ImU32 borderCol = isActive
				? colAccentCyan(0.75f * a)
				: colBorder((isDone ? 0.22f : 0.10f) * a);

			dl->AddRectFilled(ImVec2(colX0, y0), ImVec2(colX1, y1), colSurfaceCard(cardBgA * a), s(4.0f));
			dl->AddRect(ImVec2(colX0, y0), ImVec2(colX1, y1), borderCol, s(4.0f), 0, std::max(1.0f, s(isActive ? 2.0f : 1.0f)));
			dl->AddRectFilled(ImVec2(colX0, y0), ImVec2(colX0 + s(5.0f), y1), barCol, s(2.0f));

			const float tx = colX0 + s(28.0f);
			drawTextTracked(dl, m_monoSmall, m_monoSmall->LegacySize * 0.95f, ImVec2(tx, y0 + s(20.0f)),
				isActive ? colAccentCyan(a) : (isDone ? colAccentCyan(0.75f * a) : colTextDim(a)),
				steps[i].kicker, s(2.2f));

			// Status tag on right edge of card.
			const char* statusTag = isActive ? "ACTIVE" : (isDone ? "DONE" : "");
			if (statusTag[0])
			{
				const float sw = measureTracked(m_monoSmall, m_monoSmall->LegacySize * 0.82f, statusTag, s(1.6f));
				drawTextTracked(dl, m_monoSmall, m_monoSmall->LegacySize * 0.82f,
					ImVec2(colX1 - sw - s(24.0f), y0 + s(21.0f)),
					isActive ? colAccentCyan(a) : colTextDim(0.9f * a), statusTag, s(1.6f));
			}

			dl->AddText(m_sansBold, m_sansBold->LegacySize * 0.96f, ImVec2(tx, y0 + s(48.0f)), colTextPrimary(textA * a), steps[i].title);
			dl->AddText(m_sansSmall, m_sansSmall->LegacySize * 1.02f, ImVec2(tx, y0 + s(92.0f)), colTextMuted(textA * a), steps[i].line1);

			// Vertical arrow connector to the next step.
			if (i < 3)
			{
				const float ax = colX0 + s(52.0f);
				const float ay0 = y1 + s(4.0f);
				const float ay1 = y1 + cardGap - s(6.0f);
				const ImU32 arrowCol = (i < activeStage) ? colAccentCyan(0.75f * a) : colBorder(0.28f * a);
				dl->AddLine(ImVec2(ax, ay0), ImVec2(ax, ay1), arrowCol, std::max(1.5f, s(2.0f)));
				dl->AddTriangleFilled(
					ImVec2(ax - s(6.0f), ay1 - s(8.0f)),
					ImVec2(ax + s(6.0f), ay1 - s(8.0f)),
					ImVec2(ax, ay1 + s(2.0f)),
					arrowCol);
			}
		}

		// Right column: dynamic stage/pass header above the GLSL 64x64 grid (log2(64)+1 = 7 passes).
		static const int kSteps[7] = { 32, 16, 8, 4, 2, 1, 1 };
		const char* stageLabel = "STAGE 1: INPUT MESH CONTOUR";
		char rightBadge[64] = "";
		if (jfaPhase < 0.20f)
		{
			stageLabel = "STAGE 1: INPUT MESH CONTOUR";
			std::snprintf(rightBadge, sizeof(rightBadge), "TRIANGLES");
		}
		else if (jfaPhase < 0.40f)
		{
			stageLabel = "STAGE 2: SEED BOUNDARY VOXELS";
			std::snprintf(rightBadge, sizeof(rightBadge), "64 × 64 GRID");
		}
		else if (jfaPhase < 0.84f)
		{
			const float passT = std::clamp((jfaPhase - 0.40f) / 0.44f, 0.0f, 1.0f);
			const int passIdx = std::min(static_cast<int>(std::floor(passT * 7.0f)), 6);
			stageLabel = "STAGE 3: JFA+1 FLOOD PROPAGATION";
			if (passIdx == 6)
				std::snprintf(rightBadge, sizeof(rightBadge), "PASS 7/7 · k = +1");
			else
				std::snprintf(rightBadge, sizeof(rightBadge), "PASS %d/7 · k = %d", passIdx + 1, kSteps[passIdx]);
		}
		else
		{
			stageLabel = "STAGE 4: RESOLVED DISTANCE FIELD";
			std::snprintf(rightBadge, sizeof(rightBadge), "O(V³ log V)");
		}

		drawPanelHeader(
			gridX0PxRef / 1920.0f,
			gridX1PxRef / 1920.0f,
			gridY0PxRef - 38.0f,
			stageLabel,
			rightBadge,
			a,
			activeStage != 2);

		// Compact horizontal legend below the square grid.
		const float legY = s(gridY1PxRef + 26.0f);
		const float fSize = m_monoSmall->LegacySize * 0.90f;
		struct LegChip { const char* text; ImU32 color; };
		const LegChip chips[4] = {
			{ "Seed", rgba(56, 189, 248, a) },
			{ "d = 0", rgba(245, 248, 252, a) },
			{ "d < 0 In", rgba(24, 120, 235, a) },
			{ "d > 0 Out", rgba(235, 122, 40, a) },
		};
		float totalW = 0.0f;
		const float gapChip = s(28.0f);
		for (int i = 0; i < 4; ++i)
		{
			totalW += s(22.0f) + m_monoSmall->CalcTextSizeA(fSize, FLT_MAX, 0.0f, chips[i].text).x;
			if (i < 3) totalW += gapChip;
		}
		float cx = (s(gridX0PxRef) + s(gridX1PxRef)) * 0.5f - totalW * 0.5f;
		for (int i = 0; i < 4; ++i)
		{
			dl->AddRectFilled(ImVec2(cx, legY + s(2.0f)), ImVec2(cx + s(14.0f), legY + s(16.0f)), chips[i].color, s(2.0f));
			cx += s(22.0f);
			dl->AddText(m_monoSmall, fSize, ImVec2(cx, legY), colTextMuted(a), chips[i].text);
			cx += m_monoSmall->CalcTextSizeA(fSize, FLT_MAX, 0.0f, chips[i].text).x + gapChip;
		}

		// Footer note.
		const float footY = static_cast<float>(m_height) - s(52.0f);
		dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.90f, ImVec2(colX0, footY), colTextDim(a),
			"Propagation cost depends only on grid resolution V³, not on triangle count.");

		(void)localTime;
		(void)duration;
	}

	void TrailerOverlay::drawSlicePlaneOverlay(
		const glm::mat4& viewProj,
		const glm::vec3& volumeOffset,
		float worldSize,
		float slicePosition,
		const glm::vec4& panelRectGl,
		const glm::vec4& uvCrop,
		float alpha)
	{
		const float a = clamp01(alpha);
		if (a <= 0.001f) return;

		const float half = worldSize * 0.5f;
		const float y = volumeOffset.y + (slicePosition - 0.5f) * worldSize;
		const glm::vec3 corners[4] = {
			glm::vec3(volumeOffset.x - half, y, volumeOffset.z - half),
			glm::vec3(volumeOffset.x + half, y, volumeOffset.z - half),
			glm::vec3(volumeOffset.x + half, y, volumeOffset.z + half),
			glm::vec3(volumeOffset.x - half, y, volumeOffset.z + half),
		};

		const float pX0 = panelRectGl.x * static_cast<float>(m_width);
		const float pX1 = panelRectGl.z * static_cast<float>(m_width);
		const float pY0 = (1.0f - panelRectGl.w) * static_cast<float>(m_height);
		const float pY1 = (1.0f - panelRectGl.y) * static_cast<float>(m_height);

		ImVec2 screenPts[4];
		for (int i = 0; i < 4; ++i)
		{
			const glm::vec4 clip = viewProj * glm::vec4(corners[i], 1.0f);
			if (clip.w <= 1e-4f) return;
			const glm::vec2 srcUv = (glm::vec2(clip.x, clip.y) / clip.w) * 0.5f + 0.5f;
			const glm::vec2 local = (srcUv - glm::vec2(uvCrop.x, uvCrop.y))
				/ glm::max(glm::vec2(uvCrop.z - uvCrop.x, uvCrop.w - uvCrop.y), glm::vec2(1e-5f));
			screenPts[i].x = pX0 + local.x * (pX1 - pX0);
			screenPts[i].y = pY1 - local.y * (pY1 - pY0);
		}

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		dl->PushClipRect(ImVec2(pX0, pY0), ImVec2(pX1, pY1), true);
		dl->AddQuadFilled(screenPts[0], screenPts[1], screenPts[2], screenPts[3], rgba(56, 189, 248, 0.16f * a));
		dl->AddQuad(screenPts[0], screenPts[1], screenPts[2], screenPts[3], colAccentCyan(0.92f * a), std::max(1.5f, s(2.0f)));

		// Small coordinate tag pinned to the outer right corner of the cutting plane so Suzanne stays unobstructed.
		char tag[32];
		std::snprintf(tag, sizeof(tag), "SLICE Y = %.2f", slicePosition);
		const float fSize = m_monoSmall->LegacySize * 0.85f;
		const float tw = m_monoSmall->CalcTextSizeA(fSize, FLT_MAX, 0.0f, tag).x;
		const float tx = std::clamp(screenPts[2].x - tw - s(16.0f), pX0 + s(16.0f), pX1 - tw - s(24.0f));
		const float ty = std::clamp(screenPts[2].y + s(10.0f), pY0 + s(16.0f), pY1 - s(36.0f));
		dl->AddRectFilled(ImVec2(tx - s(8.0f), ty - s(4.0f)), ImVec2(tx + tw + s(8.0f), ty + fSize + s(4.0f)), colSurface(0.86f * a), s(2.0f));
		dl->AddRect(ImVec2(tx - s(8.0f), ty - s(4.0f)), ImVec2(tx + tw + s(8.0f), ty + fSize + s(4.0f)), colAccentCyan(0.60f * a), s(2.0f), 0, 1.0f);
		dl->AddText(m_monoSmall, fSize, ImVec2(tx, ty), colTextPrimary(a), tag);
		dl->PopClipRect();
	}

	void TrailerOverlay::drawSliceLegendBar(float yPxRef, bool isUnsigned, float alpha)
	{
		const float a = clamp01(alpha);
		if (a <= 0.001f) return;

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		const float fSize = m_monoSmall->LegacySize * 0.90f;
		const float y = s(yPxRef);
		const float gap = s(30.0f);

		struct Item { const char* label; ImU32 color; bool ring; };
		const Item signedItems[4] = {
			{ "White d = 0: Surface", rgba(248, 250, 252, a), false },
			{ "Blue d < 0: Inside", rgba(24, 120, 235, a), false },
			{ "Orange d > 0: Outside", rgba(235, 122, 40, a), false },
			{ "Rings: Equal-Distance Isolines", rgba(90, 108, 134, a), true },
		};
		const Item unsignedItems[3] = {
			{ "White d = 0: Surface", rgba(248, 250, 252, a), false },
			{ "Orange: Distance to Nearest Triangle", rgba(235, 122, 40, a), false },
			{ "Rings: Equal-Distance Isolines", rgba(90, 108, 134, a), true },
		};

		const Item* items = isUnsigned ? unsignedItems : signedItems;
		const int count = isUnsigned ? 3 : 4;

		float totalW = 0.0f;
		for (int i = 0; i < count; ++i)
		{
			totalW += s(22.0f) + m_monoSmall->CalcTextSizeA(fSize, FLT_MAX, 0.0f, items[i].label).x;
			if (i < count - 1) totalW += gap;
		}

		const float padX = s(24.0f);
		const float padY = s(10.0f);
		const float boxX0 = static_cast<float>(m_width) * 0.5f - totalW * 0.5f - padX;
		const float boxX1 = static_cast<float>(m_width) * 0.5f + totalW * 0.5f + padX;
		dl->AddRectFilled(ImVec2(boxX0, y - padY), ImVec2(boxX1, y + fSize + padY), colSurface(0.84f * a), s(3.0f));
		dl->AddRect(ImVec2(boxX0, y - padY), ImVec2(boxX1, y + fSize + padY), colBorder(0.16f * a), s(3.0f), 0, 1.0f);

		float cx = boxX0 + padX;
		for (int i = 0; i < count; ++i)
		{
			if (items[i].ring)
			{
				dl->AddCircle(ImVec2(cx + s(7.0f), y + fSize * 0.5f), s(6.5f), items[i].color, 16, std::max(1.5f, s(1.8f)));
			}
			else
			{
				dl->AddRectFilled(ImVec2(cx, y + s(2.0f)), ImVec2(cx + s(14.0f), y + s(16.0f)), items[i].color, s(2.0f));
			}
			cx += s(22.0f);
			dl->AddText(m_monoSmall, fSize, ImVec2(cx, y), colTextPrimary(0.92f * a), items[i].label);
			cx += m_monoSmall->CalcTextSizeA(fSize, FLT_MAX, 0.0f, items[i].label).x + gap;
		}
	}

	void TrailerOverlay::drawErrorColorbar(float x0PxRef, float x1PxRef, float yPxRef, float alpha)
	{
		const float a = clamp01(alpha);
		if (a <= 0.001f) return;

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		const float x0 = s(x0PxRef);
		const float x1 = s(x1PxRef);
		const float y0 = s(yPxRef);
		const float barH = s(18.0f);

		// Multi-stop gradient matching heatmapRamp() in shaders/postprocess/linear_to_srgb.frag.
		const ImU32 stops[5] = {
			rgba(13, 8, 41, a),
			rgba(92, 18, 110, a),
			rgba(201, 61, 64, a),
			rgba(250, 156, 13, a),
			rgba(252, 252, 163, a),
		};
		const float segW = (x1 - x0) / 4.0f;
		for (int i = 0; i < 4; ++i)
		{
			const float sx0 = x0 + segW * static_cast<float>(i);
			const float sx1 = sx0 + segW;
			dl->AddRectFilledMultiColor(ImVec2(sx0, y0), ImVec2(sx1, y0 + barH), stops[i], stops[i + 1], stops[i + 1], stops[i]);
		}
		dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y0 + barH), colBorder(0.30f * a), 0.0f, 0, 1.0f);

		const float fSize = m_monoSmall->LegacySize * 0.88f;
		const float ty = y0 + barH + s(7.0f);
		dl->AddText(m_monoSmall, fSize, ImVec2(x0, ty), colTextPrimary(0.9f * a), "0 Δx (Exact)");
		const char* midTxt = "1 Δx";
		const float mw = m_monoSmall->CalcTextSizeA(fSize, FLT_MAX, 0.0f, midTxt).x;
		dl->AddText(m_monoSmall, fSize, ImVec2((x0 + x1) * 0.5f - mw * 0.5f, ty), colTextMuted(a), midTxt);
		const char* maxTxt = "2+ Δx (High Error)";
		const float xw = m_monoSmall->CalcTextSizeA(fSize, FLT_MAX, 0.0f, maxTxt).x;
		dl->AddText(m_monoSmall, fSize, ImVec2(x1 - xw, ty), colTextPrimary(0.9f * a), maxTxt);

		// Reference contour swatch to the right of the colorbar.
		const float sx = x1 + s(40.0f);
		dl->AddRectFilled(ImVec2(sx, y0 + s(3.0f)), ImVec2(sx + s(18.0f), y0 + s(15.0f)), rgba(51, 242, 255, a), s(2.0f));
		dl->AddText(m_monoSmall, fSize, ImVec2(sx + s(26.0f), y0 + s(1.0f)), colTextMuted(a),
			"Exact d = 0 Surface");
	}

	void TrailerOverlay::drawCenteredCaption(const char* text, float yPxRef, float alpha)
	{
		const float a = clamp01(alpha);
		if (a <= 0.001f || !text || !text[0]) return;
		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		const float fSize = m_monoReg->LegacySize * 0.94f;
		const float tw = m_monoReg->CalcTextSizeA(fSize, FLT_MAX, 0.0f, text).x;
		dl->AddText(m_monoReg, fSize, ImVec2((static_cast<float>(m_width) - tw) * 0.5f, s(yPxRef)), colTextMuted(a), text);
	}

	void TrailerOverlay::drawSponzaTimingRace(
		float localTime,
		float x0PxRef,
		float x1PxRef,
		float y0PxRef,
		float y1PxRef,
		float alpha)
	{
		const float a = clamp01(alpha);
		if (a <= 0.001f) return;

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		const float x0 = s(x0PxRef);
		const float x1 = s(x1PxRef);
		const float y0 = s(y0PxRef);
		const float y1 = s(y1PxRef);
		const float gap = s(28.0f);
		const float cardH = (y1 - y0 - gap) * 0.5f;

		// Top Card: JfaVoxelShell (instant completion in 21.19 ms signed / 17.74 ms unsigned).
		{
			const float cy0 = y0;
			const float cy1 = cy0 + cardH;
			dl->AddRectFilled(ImVec2(x0, cy0), ImVec2(x1, cy1), colSurfaceCard(0.92f * a), s(4.0f));
			dl->AddRect(ImVec2(x0, cy0), ImVec2(x1, cy1), colAccentCyan(0.55f * a), s(4.0f), 0, std::max(1.0f, s(1.5f)));
			dl->AddRectFilled(ImVec2(x0, cy0), ImVec2(x0 + s(5.0f), cy1), colAccentCyan(a), s(2.0f));

			const float tx = x0 + s(28.0f);
			drawTextTracked(dl, m_monoSmall, m_monoSmall->LegacySize * 0.88f, ImVec2(tx, cy0 + s(24.0f)),
				colAccentCyan(a), "TRIANGLE SHELL VOXELIZATION", s(1.6f));

			const char* pill = "473.4× FASTER";
			const float pw = m_monoBold->CalcTextSizeA(m_monoBold->LegacySize * 0.80f, FLT_MAX, 0.0f, pill).x;
			const float px0 = x1 - pw - s(40.0f);
			dl->AddRectFilled(ImVec2(px0, cy0 + s(18.0f)), ImVec2(x1 - s(22.0f), cy0 + s(46.0f)), rgba(56, 189, 248, 0.16f * a), s(3.0f));
			dl->AddRect(ImVec2(px0, cy0 + s(18.0f)), ImVec2(x1 - s(22.0f), cy0 + s(46.0f)), colAccentCyan(0.65f * a), s(3.0f), 0, 1.0f);
			dl->AddText(m_monoBold, m_monoBold->LegacySize * 0.80f, ImVec2(px0 + s(9.0f), cy0 + s(23.0f)), colAccentCyan(a), pill);

			dl->AddText(m_sansBig, m_sansBig->LegacySize * 1.05f, ImVec2(tx, cy0 + s(62.0f)), colTextPrimary(a),
				"21.19 ms");
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.90f,
				ImVec2(tx + s(228.0f), cy0 + s(82.0f)), colTextMuted(a),
				"signed (17.74 ms uns.)");

			const float barX0 = tx;
			const float barX1 = x1 - s(28.0f);
			const float barY0 = cy0 + s(134.0f);
			const float barH = s(22.0f);
			const float fill = easeOutCubic(localTime / 0.18f);
			dl->AddRectFilled(ImVec2(barX0, barY0), ImVec2(barX1, barY0 + barH), colSurface(0.95f * a), s(2.0f));
			dl->AddRectFilled(ImVec2(barX0, barY0), ImVec2(barX0 + (barX1 - barX0) * fill, barY0 + barH), colAccentCyan(a), s(2.0f));
			dl->AddText(m_monoBold, m_monoSmall->LegacySize * 0.86f, ImVec2(barX0, barY0 + barH + s(10.0f)),
				colAccentCyan(a), "DONE IN 0.02 s  ·  STATIC BUILD");
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.84f, ImVec2(barX0, barY0 + barH + s(40.0f)),
				colTextMuted(a), "MAE 0.0008 Δx (unsigned)  ·  0.0225 Δx (signed)");
		}

		// Bottom Card: ExactBaseline (live real-time wall-clock counter ticking to 10,030 ms).
		{
			const float cy0 = y0 + cardH + gap;
			const float cy1 = cy0 + cardH;
			const float exactTotalMs = 10029.861f;
			const float elapsedMs = std::clamp(localTime * 1000.0f, 0.0f, exactTotalMs);
			const float frac = elapsedMs / exactTotalMs;
			const bool finished = (elapsedMs >= exactTotalMs - 1.0f);

			dl->AddRectFilled(ImVec2(x0, cy0), ImVec2(x1, cy1), colSurfaceCard(0.90f * a), s(4.0f));
			dl->AddRect(ImVec2(x0, cy0), ImVec2(x1, cy1), colAccentAmber((finished ? 0.65f : 0.35f) * a), s(4.0f), 0, std::max(1.0f, s(1.5f)));
			dl->AddRectFilled(ImVec2(x0, cy0), ImVec2(x0 + s(5.0f), cy1), colAccentAmber(a), s(2.0f));

			const float tx = x0 + s(28.0f);
			drawTextTracked(dl, m_monoSmall, m_monoSmall->LegacySize * 0.88f, ImVec2(tx, cy0 + s(24.0f)),
				colAccentAmber(a), "EXHAUSTIVE POINT-TO-TRIANGLE", s(1.6f));

			const char* pill = finished ? "FINISHED (10.03 s)" : "OFFLINE ONLY";
			const float pw = m_monoBold->CalcTextSizeA(m_monoBold->LegacySize * 0.78f, FLT_MAX, 0.0f, pill).x;
			const float px0 = x1 - pw - s(40.0f);
			dl->AddRectFilled(ImVec2(px0, cy0 + s(18.0f)), ImVec2(x1 - s(22.0f), cy0 + s(46.0f)), rgba(245, 158, 11, 0.14f * a), s(3.0f));
			dl->AddRect(ImVec2(px0, cy0 + s(18.0f)), ImVec2(x1 - s(22.0f), cy0 + s(46.0f)), colAccentAmber(0.55f * a), s(3.0f), 0, 1.0f);
			dl->AddText(m_monoBold, m_monoBold->LegacySize * 0.78f, ImVec2(px0 + s(9.0f), cy0 + s(23.0f)), colAccentAmber(a), pill);

			char clockBuf[64];
			const int roundedMs = static_cast<int>(std::round(elapsedMs));
			if (roundedMs >= 1000)
				std::snprintf(clockBuf, sizeof(clockBuf), "%d,%03d ms", roundedMs / 1000, roundedMs % 1000);
			else
				std::snprintf(clockBuf, sizeof(clockBuf), "%d ms", roundedMs);
			dl->AddText(m_sansBig, m_sansBig->LegacySize * 1.05f, ImVec2(tx, cy0 + s(62.0f)), colTextPrimary(a), clockBuf);
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.90f, ImVec2(tx + s(262.0f), cy0 + s(82.0f)), colTextMuted(a),
				"/ 10,030 ms (10.03 s)");

			const float barX0 = tx;
			const float barX1 = x1 - s(28.0f);
			const float barY0 = cy0 + s(134.0f);
			const float barH = s(22.0f);
			dl->AddRectFilled(ImVec2(barX0, barY0), ImVec2(barX1, barY0 + barH), colSurface(0.95f * a), s(2.0f));
			dl->AddRectFilled(ImVec2(barX0, barY0), ImVec2(barX0 + (barX1 - barX0) * frac, barY0 + barH), colAccentAmber(0.90f * a), s(2.0f));

			char statusBuf[96];
			if (finished)
				std::snprintf(statusBuf, sizeof(statusBuf), "COMPLETED  ·  473.4× SLOWER THAN JfaVoxelShell");
			else
				std::snprintf(statusBuf, sizeof(statusBuf),
					"STILL COMPUTING (%.0f%%)  ·  1:1 REAL-TIME CLOCK",
					frac * 100.0f);
			dl->AddText(m_monoBold, m_monoSmall->LegacySize * 0.86f, ImVec2(barX0, barY0 + barH + s(10.0f)),
				colAccentAmber(a), statusBuf);
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.84f, ImVec2(barX0, barY0 + barH + s(40.0f)),
				colTextMuted(a), "Unsigned Exact: 4,304 ms (242.6×)  ·  Offline only");
		}
	}

	void TrailerOverlay::drawTripleTimeBars(
		const float x0PxRef[3],
		const float x1PxRef[3],
		float yPxRef,
		float animProgress,
		float alpha)
	{
		const float a = clamp01(alpha);
		if (a <= 0.001f) return;

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		const float prog = easeOutQuint(animProgress);
		const float barH = s(20.0f);
		const float y0 = s(yPxRef);

		struct MethodBar { float ms; const char* timeLabel; const char* badge; ImU32 color; };
		const MethodBar bars[3] = {
			{ 141.129f, "141.13 ms", "1.0× Ground Truth", colBarBaseline(a) },
			{ 7.790f,   "7.79 ms",   "18.1× faster",      colAccentCyan(a) },
			{ 7.959f,   "7.96 ms",   "17.7× faster",      colAccentAmber(a) },
		};
		const float maxMs = 141.129f;

		for (int i = 0; i < 3; ++i)
		{
			const float bx0 = s(x0PxRef[i]);
			const float bx1 = s(x1PxRef[i]);
			const float trackW = bx1 - bx0;
			const float fillFrac = std::max(0.035f, bars[i].ms / maxMs);
			const float fillW = trackW * fillFrac * prog;

			// Track background.
			dl->AddRectFilled(ImVec2(bx0, y0), ImVec2(bx1, y0 + barH), colSurfaceCard(0.85f * a), s(2.0f));
			dl->AddRect(ImVec2(bx0, y0), ImVec2(bx1, y0 + barH), colBorder(0.14f * a), s(2.0f), 0, 1.0f);
			// Proportional fill.
			dl->AddRectFilled(ImVec2(bx0, y0), ImVec2(bx0 + fillW, y0 + barH), bars[i].color, s(2.0f));

			// Left: build time, Right: speedup tag.
			const float ty = y0 + barH + s(9.0f);
			const float fSize = m_monoBold->LegacySize * 0.88f;
			dl->AddText(m_monoBold, fSize, ImVec2(bx0, ty), colTextPrimary(a), bars[i].timeLabel);

			const float bw = m_monoSmall->CalcTextSizeA(m_monoSmall->LegacySize * 0.90f, FLT_MAX, 0.0f, bars[i].badge).x;
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.90f, ImVec2(bx1 - bw, ty + s(1.0f)),
				i == 0 ? colTextMuted(a) : (i == 1 ? colAccentCyan(a) : colAccentAmber(a)),
				bars[i].badge);
		}
	}

	void TrailerOverlay::drawLiveCameraOnlyCard(
		float x0PxRef,
		float x1PxRef,
		float y0PxRef,
		float alpha)
	{
		const float a = clamp01(alpha);
		if (a <= 0.001f) return;

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		const float x0 = s(x0PxRef);
		const float x1 = s(x1PxRef);
		const float y0 = s(y0PxRef);
		const float y1 = y0 + s(172.0f);

		dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), colSurface(0.88f * a), s(3.0f));
		dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), colBorder(0.20f * a), s(3.0f), 0, 1.0f);
		dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + s(4.0f), y1), colAccentCyan(a), s(1.0f));

		const float tx = x0 + s(20.0f);
		const float bx1 = x1 - s(20.0f);
		drawTextTracked(dl, m_monoSmall, m_monoSmall->LegacySize * 0.84f, ImVec2(tx, y0 + s(16.0f)),
			colAccentCyan(a), "LIVE CAMERA G-BUFFER", s(1.4f));

		dl->AddText(m_sansBold, m_sansBold->LegacySize * 0.86f, ImVec2(tx, y0 + s(42.0f)), colTextPrimary(a),
			"0.194 ms");
		dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.82f, ImVec2(tx + s(134.0f), y0 + s(49.0f)), colTextMuted(a),
			"1.16% of 16.67 ms (60 FPS)");

		// Proportional 60 FPS frame budget bar.
		const float barY0 = y0 + s(82.0f);
		const float barH = s(14.0f);
		dl->AddRectFilled(ImVec2(tx, barY0), ImVec2(bx1, barY0 + barH), colSurfaceCard(0.95f * a), s(2.0f));
		const float tinyW = std::max(s(6.0f), (bx1 - tx) * (0.194f / 16.67f));
		dl->AddRectFilled(ImVec2(tx, barY0), ImVec2(tx + tinyW, barY0 + barH), colAccentCyan(a), s(2.0f));

		dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.78f, ImVec2(tx, y0 + s(110.0f)),
			colAccentAmber(a), "Static SSBO methods require mesh repack");
		dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.76f, ImVec2(tx, y0 + s(136.0f)),
			colTextMuted(a), "Tracks vertex-shader motion & thin slabs (down to 0.1 mm)");
	}

	void TrailerOverlay::drawBenchmarkSlide(float localTime, float duration, float alpha)
	{
		const float a = clamp01(alpha);
		if (a <= 0.001f) return;

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		const float marginX = s(88.0f);
		const float contentW = static_cast<float>(m_width) - marginX * 2.0f;

		// Header block.
		drawTopBar(
			"05 · SUMMARY & METHOD SELECTION",
			"AMD RADEON RX 9060 XT  ·  CHAPTER 5 EVALUATION",
			a);

		const float titleY = s(98.0f);
		dl->AddText(m_sansBig, m_sansBig->LegacySize, ImVec2(marginX, titleY), colTextPrimary(a),
			"When to Use Each SDF Generation Method");

		dl->AddText(m_monoReg, m_monoReg->LegacySize * 0.90f, ImVec2(marginX, titleY + s(58.0f)), colTextMuted(a),
			"Static offline bake at 128³ (build once, reuse every frame — log scale)");

		// Two-column layout: Left = 3-method log-scale chart, Right = 4 verdict cards.
		const float colTop = s(212.0f);
		const float leftW = contentW * 0.54f;
		const float gapCol = s(48.0f);
		const float rightX = marginX + leftW + gapCol;
		const float rightW = contentW - leftW - gapCol;

		// Left chart 4-item legend matching right-hand card colors.
		const float legY = colTop;
		dl->AddRectFilled(ImVec2(marginX, legY + s(4.0f)), ImVec2(marginX + s(18.0f), legY + s(18.0f)), colBarBaseline(a), s(2.0f));
		dl->AddText(m_monoSmall, m_monoSmall->LegacySize, ImVec2(marginX + s(26.0f), legY), colTextMuted(a), "ExactBaseline");

		dl->AddRectFilled(ImVec2(marginX + s(192.0f), legY + s(4.0f)), ImVec2(marginX + s(210.0f), legY + s(18.0f)), colAccentCyan(a), s(2.0f));
		dl->AddText(m_monoSmall, m_monoSmall->LegacySize, ImVec2(marginX + s(218.0f), legY), colTextPrimary(a), "JfaVoxelShell");

		dl->AddRectFilled(ImVec2(marginX + s(384.0f), legY + s(4.0f)), ImVec2(marginX + s(402.0f), legY + s(18.0f)), colAccentAmber(a), s(2.0f));
		dl->AddText(m_monoSmall, m_monoSmall->LegacySize, ImVec2(marginX + s(410.0f), legY), colTextPrimary(a), "JfaGBufferSplat (6-view)");

		const ImVec2 hatchMin(marginX + s(696.0f), legY + s(4.0f));
		const ImVec2 hatchMax(marginX + s(714.0f), legY + s(18.0f));
		dl->AddRectFilled(hatchMin, hatchMax, rgba(248, 113, 113, 0.22f * a), s(2.0f));
		dl->AddLine(ImVec2(hatchMin.x + s(2.0f), hatchMax.y - s(2.0f)), ImVec2(hatchMax.x - s(2.0f), hatchMin.y + s(2.0f)), colAccentRed(0.90f * a), std::max(1.0f, s(1.4f)));
		dl->AddRect(hatchMin, hatchMax, colAccentRed(a), s(2.0f), 0, std::max(1.0f, s(1.0f)));
		dl->AddText(m_monoSmall, m_monoSmall->LegacySize, ImVec2(marginX + s(722.0f), legY), colAccentRed(0.95f * a), "Not viable");

		// Verified figures from docs/capitulos/05_resultados.tex (Table tab:res_matrix_time, 128^3, GL_R32F, JFA+1).
		struct BenchRow
		{
			const char* name;
			const char* subtitle;
			const char* winnerPill;
			bool winnerCyan;
			float exactMs;
			bool exactChunked;
			float shellMs;
			const char* shellNote;
			float gbufMs;
			bool gbufBroken;
		};
		const BenchRow rows[3] = {
			{ "Sponza (Signed)*", "262,266 tris · complex interior", "Best: Shell",   true,  10029.861f, true,  21.189f, nullptr,               8.211f, true  },
			{ "Suzanne",          "3,936 tris · convex exterior",    "Both JFA fast", true,  141.129f,   false, 7.790f,  nullptr,               7.959f, false },
			{ "Control Cube",     "12 tris · large triangles",       "Best: Exact",   false, 0.538f,     false, 33.971f, "· large-tri seeding", 7.223f, false },
		};

		auto formatMs = [](char* buf, size_t bufSize, float valueMs, bool chunked)
		{
			if (valueMs >= 1000.0f)
				std::snprintf(buf, bufSize, chunked ? "%.1f s*" : "%.1f s", valueMs * 0.001f);
			else if (valueMs >= 100.0f)
				std::snprintf(buf, bufSize, "%.0f ms", valueMs);
			else if (valueMs >= 1.0f)
				std::snprintf(buf, bufSize, "%.1f ms", valueMs);
			else
				std::snprintf(buf, bufSize, "%.2f ms", valueMs);
		};

		// Log scale domain: 0.3 ms to 25,000 ms.
		const float logMin = std::log10(0.3f);
		const float logMax = std::log10(25000.0f);
		const float barX0 = marginX;
		const float barMaxW = leftW - s(108.0f);
		const float chartStartY = s(266.0f);
		const float rowStride = s(206.0f);
		const float barH = s(24.0f);
		const float barGap = s(9.0f);

		// Vertical log grid lines.
		const float ticks[5] = { 1.0f, 10.0f, 100.0f, 1000.0f, 10000.0f };
		const char* tickLabels[5] = { "1 ms", "10 ms", "100 ms", "1 s", "10 s" };
		const float chartBottomY = s(828.0f);
		for (int i = 0; i < 5; ++i)
		{
			const float frac = (std::log10(ticks[i]) - logMin) / (logMax - logMin);
			const float tx = barX0 + frac * barMaxW;
			dl->AddLine(ImVec2(tx, chartStartY - s(10.0f)), ImVec2(tx, chartBottomY), colBorder(0.08f * a), std::max(1.0f, s(1.0f)));
			const float lw = m_monoSmall->CalcTextSizeA(m_monoSmall->LegacySize * 0.88f, FLT_MAX, 0.0f, tickLabels[i]).x;
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.88f, ImVec2(tx - lw * 0.5f, chartBottomY + s(10.0f)), colTextDim(a), tickLabels[i]);
		}
		dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.84f, ImVec2(barX0, s(866.0f)), colTextDim(a),
			"*Single chunked Z-slab run  ·  Lower is faster");

		for (int r = 0; r < 3; ++r)
		{
			const float rowDelay = 0.25f + 0.35f * static_cast<float>(r);
			const float prog = easeOutQuint((localTime - rowDelay) / 1.3f);
			const float ry = chartStartY + rowStride * static_cast<float>(r);

			const float nameSize = m_sansBold->LegacySize * 0.84f;
			dl->AddText(m_sansBold, nameSize, ImVec2(barX0, ry), colTextPrimary(a), rows[r].name);
			const float nameW = m_sansBold->CalcTextSizeA(nameSize, FLT_MAX, 0.0f, rows[r].name).x;
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.88f, ImVec2(barX0 + nameW + s(14.0f), ry + s(5.0f)), colTextDim(a), rows[r].subtitle);

			// Right-aligned row verdict pill on the row title line.
			const float pillSize = m_monoBold->LegacySize * 0.74f;
			const float pw = m_monoBold->CalcTextSizeA(pillSize, FLT_MAX, 0.0f, rows[r].winnerPill).x;
			const float px1 = marginX + leftW;
			const float px0 = px1 - pw - s(18.0f);
			const float py0 = ry + s(1.0f);
			const float py1 = py0 + s(24.0f);
			const ImU32 pillCol = rows[r].winnerCyan ? colAccentCyan(a) : colTextPrimary(a);
			const ImU32 pillFill = rows[r].winnerCyan ? rgba(56, 189, 248, 0.14f * a) : rgba(148, 163, 184, 0.18f * a);
			const ImU32 pillBorder = rows[r].winnerCyan ? colAccentCyan(0.85f * a) : colBarBaseline(0.85f * a);
			dl->AddRectFilled(ImVec2(px0, py0), ImVec2(px1, py1), pillFill, s(3.0f));
			dl->AddRect(ImVec2(px0, py0), ImVec2(px1, py1), pillBorder, s(3.0f), 0, std::max(1.0f, s(1.0f)));
			dl->AddText(m_monoBold, pillSize, ImVec2(px0 + s(9.0f), py0 + s(4.0f)), pillCol, rows[r].winnerPill);

			const float textAlpha = a * clamp01(prog * 2.0f);
			char valTxt[48];

			// Bar 1: ExactBaseline.
			const float b1y = ry + s(38.0f);
			const float exactFrac = (std::log10(rows[r].exactMs) - logMin) / (logMax - logMin);
			const float exactW = std::max(s(4.0f), exactFrac * barMaxW * prog);
			dl->AddRectFilled(ImVec2(barX0, b1y), ImVec2(barX0 + barMaxW, b1y + barH), colSurfaceCard(0.70f * a), s(2.0f));
			dl->AddRectFilled(ImVec2(barX0, b1y), ImVec2(barX0 + exactW, b1y + barH), colBarBaseline(0.82f * a), s(2.0f));
			formatMs(valTxt, sizeof(valTxt), rows[r].exactMs * prog, rows[r].exactChunked && prog > 0.90f);
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.92f, ImVec2(barX0 + exactW + s(10.0f), b1y + s(3.0f)), colTextMuted(textAlpha), valTxt);

			// Bar 2: JfaVoxelShell.
			const float b2y = b1y + barH + barGap;
			const float shellFrac = (std::log10(rows[r].shellMs) - logMin) / (logMax - logMin);
			const float shellW = std::max(s(4.0f), shellFrac * barMaxW * prog);
			dl->AddRectFilled(ImVec2(barX0, b2y), ImVec2(barX0 + barMaxW, b2y + barH), colSurfaceCard(0.70f * a), s(2.0f));
			dl->AddRectFilled(ImVec2(barX0, b2y), ImVec2(barX0 + shellW, b2y + barH), colAccentCyan(a), s(2.0f));
			formatMs(valTxt, sizeof(valTxt), rows[r].shellMs * prog, false);
			const float shellValSize = m_monoBold->LegacySize * 0.82f;
			dl->AddText(m_monoBold, shellValSize, ImVec2(barX0 + shellW + s(10.0f), b2y + s(3.0f)), colTextPrimary(textAlpha), valTxt);
			if (rows[r].shellNote && prog > 0.45f)
			{
				const float vw = m_monoBold->CalcTextSizeA(shellValSize, FLT_MAX, 0.0f, valTxt).x;
				dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.86f, ImVec2(barX0 + shellW + s(10.0f) + vw + s(10.0f), b2y + s(4.0f)),
					colTextMuted(a * clamp01((prog - 0.45f) * 2.5f)), rows[r].shellNote);
			}

			// Bar 3: JfaGBufferSplat.
			const float b3y = b2y + barH + barGap;
			const float gbufFrac = (std::log10(rows[r].gbufMs) - logMin) / (logMax - logMin);
			const float gbufW = std::max(s(4.0f), gbufFrac * barMaxW * prog);
			dl->AddRectFilled(ImVec2(barX0, b3y), ImVec2(barX0 + barMaxW, b3y + barH), colSurfaceCard(0.70f * a), s(2.0f));
			if (rows[r].gbufBroken)
			{
				const ImVec2 bMin(barX0, b3y);
				const ImVec2 bMax(barX0 + gbufW, b3y + barH);
				dl->AddRectFilled(bMin, bMax, rgba(248, 113, 113, 0.20f * a), s(2.0f));
				dl->PushClipRect(bMin, bMax, true);
				const float step = s(10.0f);
				for (float x = bMin.x - barH; x < bMax.x + barH; x += step)
				{
					dl->AddLine(ImVec2(x, bMax.y), ImVec2(x + barH, bMin.y), colAccentRed(0.55f * a), std::max(1.0f, s(1.4f)));
				}
				dl->PopClipRect();
				dl->AddRect(bMin, bMax, colAccentRed(0.92f * a), s(2.0f), 0, std::max(1.0f, s(1.2f)));
			}
			else
			{
				dl->AddRectFilled(ImVec2(barX0, b3y), ImVec2(barX0 + gbufW, b3y + barH), colAccentAmber(a), s(2.0f));
			}

			formatMs(valTxt, sizeof(valTxt), rows[r].gbufMs * prog, false);
			const float gbufValSize = m_monoBold->LegacySize * 0.82f;
			const ImU32 gbufValCol = rows[r].gbufBroken ? colAccentRed(textAlpha) : colTextPrimary(textAlpha);
			dl->AddText(m_monoBold, gbufValSize, ImVec2(barX0 + gbufW + s(10.0f), b3y + s(3.0f)), gbufValCol, valTxt);

			if (rows[r].gbufBroken)
			{
				const float badgeA = a * easeOutCubic((localTime - rowDelay - 0.55f) / 0.45f);
				if (badgeA > 0.01f)
				{
					const char* brokenTxt = "BROKEN INTERIOR";
					const float vw = m_monoBold->CalcTextSizeA(gbufValSize, FLT_MAX, 0.0f, valTxt).x;
					const float bSize = m_monoBold->LegacySize * 0.72f;
					const float bw = m_monoBold->CalcTextSizeA(bSize, FLT_MAX, 0.0f, brokenTxt).x;
					const float bx0 = barX0 + gbufW + s(10.0f) + vw + s(12.0f);
					const float by0 = b3y + s(1.0f);
					dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + bw + s(16.0f), by0 + s(22.0f)), rgba(248, 113, 113, 0.16f * badgeA), s(3.0f));
					dl->AddRect(ImVec2(bx0, by0), ImVec2(bx0 + bw + s(16.0f), by0 + s(22.0f)), colAccentRed(0.92f * badgeA), s(3.0f), 0, std::max(1.0f, s(1.0f)));
					dl->AddText(m_monoBold, bSize, ImVec2(bx0 + s(8.0f), by0 + s(3.0f)), colAccentRed(badgeA), brokenTxt);
				}
			}
		}

		// Right panel: 4 compact method verdict cards matching the exact chart colors.
		struct VerdictCard
		{
			const char* method;
			const char* pill;
			const char* useText;
			const char* caveatLabel;
			const char* caveatText;
			ImU32 (*colorFn)(float);
			bool limitAmber;
		};
		const VerdictCard cards[4] = {
			{
				"ExactBaseline",
				"STATIC · SIMPLE / REF",
				"Low-poly closed meshes (≤ 80 tris) & ground truth",
				"Avoid:",
				"Dense meshes (~10 s on Sponza) & GPU deformations",
				colBarBaseline,
				false
			},
			{
				"JfaVoxelShell",
				"STATIC · COMPLEX",
				"Complex static meshes & interiors (full coverage)",
				"Avoid:",
				"Huge triangles (34 ms on Cube) & GPU deformations",
				colAccentCyan,
				false
			},
			{
				"JfaGBufferSplat",
				"STATIC · 6-VIEW ATLAS",
				"Fast one-time bake of convex exteriors (~7–8 ms)",
				"Avoid:",
				"Occluded interiors (broken) & live frames (7 draws/frame)",
				colAccentAmber,
				false
			},
			{
				"JfaCameraGBuffer",
				"PER-FRAME · LIVE CAMERA",
				"Animated & GPU-deforming meshes (0 extra draws, ~0.2–0.3 ms)",
				"Limit:",
				"Camera-visible surfaces only (misses hidden faces)",
				colAccentEmerald,
				true
			},
		};

		const float cardH = s(152.0f);
		const float cardGap = s(21.0f);
		for (int k = 0; k < 4; ++k)
		{
			const float enterT = (localTime - (0.35f + 0.45f * static_cast<float>(k))) / 0.55f;
			const float ka = a * easeOutCubic(enterT);
			if (ka <= 0.001f) continue;

			const float shiftY = s(14.0f) * (1.0f - easeOutQuint(enterT));
			const float cy0 = colTop + (cardH + cardGap) * static_cast<float>(k) + shiftY;
			const float cy1 = cy0 + cardH;
			const ImU32 accent = cards[k].colorFn(ka);
			const ImU32 accentFill = cards[k].colorFn(0.14f * ka);

			dl->AddRectFilled(ImVec2(rightX, cy0), ImVec2(rightX + rightW, cy1), colSurfaceCard(0.88f * ka), s(3.0f));
			dl->AddRect(ImVec2(rightX, cy0), ImVec2(rightX + rightW, cy1), colBorder(0.14f * ka), s(3.0f), 0, std::max(1.0f, s(1.0f)));
			dl->AddRectFilled(ImVec2(rightX, cy0), ImVec2(rightX + s(4.0f), cy1), accent, s(1.0f));

			// Card header: method name on left, use-case pill on right.
			const float mSize = m_sansBold->LegacySize * 0.84f;
			dl->AddText(m_sansBold, mSize, ImVec2(rightX + s(24.0f), cy0 + s(20.0f)), colTextPrimary(ka), cards[k].method);

			const float pSize = m_monoBold->LegacySize * 0.74f;
			const float pw = m_monoBold->CalcTextSizeA(pSize, FLT_MAX, 0.0f, cards[k].pill).x;
			const float px1 = rightX + rightW - s(20.0f);
			const float px0 = px1 - pw - s(18.0f);
			const float py0 = cy0 + s(21.0f);
			dl->AddRectFilled(ImVec2(px0, py0), ImVec2(px1, py0 + s(24.0f)), accentFill, s(3.0f));
			dl->AddRect(ImVec2(px0, py0), ImVec2(px1, py0 + s(24.0f)), cards[k].colorFn(0.85f * ka), s(3.0f), 0, std::max(1.0f, s(1.0f)));
			dl->AddText(m_monoBold, pSize, ImVec2(px0 + s(9.0f), py0 + s(4.0f)), accent, cards[k].pill);

			// Divider.
			dl->AddLine(ImVec2(rightX + s(24.0f), cy0 + s(62.0f)), ImVec2(rightX + rightW - s(20.0f), cy0 + s(62.0f)),
				colBorder(0.10f * ka), std::max(1.0f, s(1.0f)));

			// Use and Avoid/Limit rows.
			const float lblSize = m_monoBold->LegacySize * 0.82f;
			const float txtSize = m_monoSmall->LegacySize * 0.90f;
			dl->AddText(m_monoBold, lblSize, ImVec2(rightX + s(24.0f), cy0 + s(78.0f)), accent, "Use:");
			dl->AddText(m_monoSmall, txtSize, ImVec2(rightX + s(102.0f), cy0 + s(79.0f)), colTextPrimary(0.92f * ka), cards[k].useText);

			const ImU32 cavCol = cards[k].limitAmber ? colAccentAmber(ka) : colAccentRed(ka);
			dl->AddText(m_monoBold, lblSize, ImVec2(rightX + s(24.0f), cy0 + s(110.0f)), cavCol, cards[k].caveatLabel);
			dl->AddText(m_monoSmall, txtSize, ImVec2(rightX + s(102.0f), cy0 + s(111.0f)), colTextMuted(ka), cards[k].caveatText);
		}

		// Bottom VRAM trade-off bar spanning full content width.
		const float vramA = a * easeOutCubic((localTime - 1.4f) / 0.65f);
		if (vramA > 0.01f)
		{
			const float vy0 = s(924.0f);
			const float vy1 = s(978.0f);
			const char* vramText = "Memory trade-off: JFA needs temporary VRAM (~232 MiB at 128³ vs. 24 MiB Exact)  ·  GL_R16F halves output texture";
			dl->AddRectFilled(ImVec2(marginX, vy0), ImVec2(marginX + contentW, vy1), colSurfaceCard(0.90f * vramA), s(3.0f));
			dl->AddRect(ImVec2(marginX, vy0), ImVec2(marginX + contentW, vy1), colBorder(0.16f * vramA), s(3.0f), 0, 1.0f);
			dl->AddRectFilled(ImVec2(marginX, vy0), ImVec2(marginX + s(4.0f), vy1), colAccentCyan(vramA), s(1.0f));
			const float fSize = m_monoSmall->LegacySize * 0.90f;
			const float vw = m_monoSmall->CalcTextSizeA(fSize, FLT_MAX, 0.0f, vramText).x;
			dl->AddText(m_monoSmall, fSize, ImVec2(marginX + (contentW - vw) * 0.5f, vy0 + (vy1 - vy0 - fSize) * 0.5f), colTextPrimary(0.92f * vramA), vramText);
		}

		// Suppress unused parameter warning.
		(void)duration;
	}

	void TrailerOverlay::drawEndCard(float localTime, float duration, const std::string& musicCredit)
	{
		const float fadeIn = easeOutCubic(localTime / 1.0f);
		const float fadeOut = 1.0f - easeInOutCubic((localTime - (duration - 1.2f)) / 1.2f);
		const float a = clamp01(fadeIn * fadeOut);
		if (a <= 0.001f) return;

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		const float cx = static_cast<float>(m_width) * 0.5f;
		const float cy = static_cast<float>(m_height) * 0.5f;

		const char* t1 = "GPU-Accelerated Signed Distance Field Generation";
		const char* t2 = "from Polygonal Meshes";
		const float tSize = m_sansBig->LegacySize * 0.96f;
		const float t1w = m_sansBig->CalcTextSizeA(tSize, FLT_MAX, 0.0f, t1).x;
		const float t2w = m_sansBig->CalcTextSizeA(tSize, FLT_MAX, 0.0f, t2).x;
		dl->AddText(m_sansBig, tSize, ImVec2(cx - t1w * 0.5f, cy - s(170.0f)), colTextPrimary(a), t1);
		dl->AddText(m_sansBig, tSize, ImVec2(cx - t2w * 0.5f, cy - s(112.0f)), colTextPrimary(a), t2);

		const float lineHalf = s(210.0f) * easeOutQuint(localTime / 0.9f);
		dl->AddLine(ImVec2(cx - lineHalf, cy - s(40.0f)), ImVec2(cx + lineHalf, cy - s(40.0f)), colAccentCyan(0.65f * a), std::max(1.0f, s(1.5f)));

		const char* author = "Daniel Martí Casanova  ·  Master's Thesis (TFM)  ·  Universitat Oberta de Catalunya (UOC)";
		const float aSize = m_sansReg->LegacySize * 0.98f;
		const float aw = m_sansReg->CalcTextSizeA(aSize, FLT_MAX, 0.0f, author).x;
		dl->AddText(m_sansReg, aSize, ImVec2(cx - aw * 0.5f, cy - s(12.0f)), colTextPrimary(a), author);

		const char* stack = "C++20  ·  OpenGL 4.6  ·  GLSL Compute  ·  SDL3  ·  Dear ImGui";
		const float stSize = m_monoReg->LegacySize;
		const float stw = measureTracked(m_monoReg, stSize, stack, s(1.4f));
		drawTextTracked(dl, m_monoReg, stSize, ImVec2(cx - stw * 0.5f, cy + s(40.0f)), colTextMuted(a), stack, s(1.4f));

		const char* repo = "github.com/damacaa/mesh-to-sdf-gpu";
		const float rw = measureTracked(m_monoBold, m_monoBold->LegacySize, repo, s(1.2f));
		drawTextTracked(dl, m_monoBold, m_monoBold->LegacySize, ImVec2(cx - rw * 0.5f, cy + s(96.0f)), colAccentCyan(a), repo, s(1.2f));

		const char* credits1 = "3D Assets: Crytek Sponza (M. Dabrović, F. Meinl, A. Pestana, H.-K. Arntzen)  ·  Suzanne (W.-P. van Overbruggen / Blender)";
		const char* credits2 = "Noise Masks: Spatiotemporal Blue Noise (NVIDIA Research)";
		const float cSize = m_monoSmall->LegacySize * 0.86f;
		const float c1w = m_monoSmall->CalcTextSizeA(cSize, FLT_MAX, 0.0f, credits1).x;
		const float c2w = m_monoSmall->CalcTextSizeA(cSize, FLT_MAX, 0.0f, credits2).x;
		dl->AddText(m_monoSmall, cSize, ImVec2(cx - c1w * 0.5f, static_cast<float>(m_height) - s(92.0f)), colTextDim(a), credits1);
		dl->AddText(m_monoSmall, cSize, ImVec2(cx - c2w * 0.5f, static_cast<float>(m_height) - s(64.0f)), colTextDim(a), credits2);

		if (!musicCredit.empty())
		{
			const float mw = m_monoSmall->CalcTextSizeA(cSize, FLT_MAX, 0.0f, musicCredit.c_str()).x;
			dl->AddText(m_monoSmall, cSize, ImVec2(cx - mw * 0.5f, static_cast<float>(m_height) - s(36.0f)), colTextDim(a), musicCredit.c_str());
		}
	}

	void TrailerOverlay::drawCornerFade(float fadeOutAlpha)
	{
		const float a = clamp01(fadeOutAlpha);
		if (a <= 0.001f) return;
		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		dl->AddRectFilled(ImVec2(0, 0), ImVec2(static_cast<float>(m_width), static_cast<float>(m_height)), rgba(0, 0, 0, a));
	}
} // namespace trailer
