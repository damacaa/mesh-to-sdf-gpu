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

	TrailerOverlay::TrailerOverlay(int width, int height, Language lang)
		: m_width(width)
		, m_height(height)
		, m_scale(static_cast<float>(height) / 1080.0f)
		, m_lang(lang)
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

		const char* tags = tr(
			"OpenGL 4.6 Core  ·  GLSL Compute  ·  1-SPP Path Tracing + SVGF",
			"OpenGL 4.6 Core  ·  Compute Shaders GLSL  ·  Path Tracing 1 SPP + SVGF");

		const float rise = s(18.0f) * (1.0f - easeOutQuint(localTime / 1.1f));
		const float kSize = m_monoSmall->LegacySize;
		const float lineHalf = s(220.0f) * easeOutQuint(localTime / 1.0f);
		const float subA = clamp01(easeOutCubic((localTime - 0.25f) / 0.75f) * fadeOut);
		const float tagA = clamp01(easeOutCubic((localTime - 0.55f) / 0.75f) * fadeOut);
		const float tagSize = m_monoReg->LegacySize;
		const float tagW = measureTracked(m_monoReg, tagSize, tags, s(1.6f));

		if (m_lang == Language::Es)
		{
			const char* kickerEs = "TRABAJO FINAL DE MÁSTER  ·  PROGRAMACIÓN GRÁFICA Y MOTORES DE VIDEOJUEGOS";
			const char* title1Es = "Generación acelerada en GPU de campos de distancia";
			const char* title2Es = "con signo (SDF) a partir de mallas poligonales";
			const char* subtitleEs = "Evaluación de técnicas de propagación y aplicación a iluminación global interactiva";

			const float kw = measureTracked(m_monoSmall, kSize, kickerEs, s(3.2f));
			drawTextTracked(dl, m_monoSmall, kSize, ImVec2(cx - kw * 0.5f, cy - s(166.0f) + rise), colAccentCyan(a), kickerEs, s(3.2f));

			dl->AddLine(
				ImVec2(cx - lineHalf, cy - s(126.0f) + rise),
				ImVec2(cx + lineHalf, cy - s(126.0f) + rise),
				colBorder(0.32f * a),
				std::max(1.0f, s(1.5f)));

			const float tSize = m_sansBig->LegacySize * 0.96f;
			const float t1w = m_sansBig->CalcTextSizeA(tSize, FLT_MAX, 0.0f, title1Es).x;
			const float t2w = m_sansBig->CalcTextSizeA(tSize, FLT_MAX, 0.0f, title2Es).x;
			dl->AddText(m_sansBig, tSize, ImVec2(cx - t1w * 0.5f, cy - s(98.0f) + rise * 0.8f), colTextPrimary(a), title1Es);
			dl->AddText(m_sansBig, tSize, ImVec2(cx - t2w * 0.5f, cy - s(38.0f) + rise * 0.8f), colTextPrimary(a), title2Es);

			const float subSize = m_sansReg->LegacySize * 1.05f;
			const float sw = m_sansReg->CalcTextSizeA(subSize, FLT_MAX, 0.0f, subtitleEs).x;
			dl->AddText(m_sansReg, subSize, ImVec2(cx - sw * 0.5f, cy + s(44.0f) + rise * 0.5f), colTextMuted(subA), subtitleEs);

			drawTextTracked(dl, m_monoReg, tagSize, ImVec2(cx - tagW * 0.5f, cy + s(122.0f)), colTextDim(tagA), tags, s(1.6f));
		}
		else
		{
			const char* kicker = "MASTER'S THESIS  ·  REAL-TIME GRAPHICS";
			const char* title = "GPU-Accelerated Signed Distance Fields";
			const char* subtitle = "Converting Polygonal Meshes into Real-Time 3D Volumes";

			const float kw = measureTracked(m_monoSmall, kSize, kicker, s(4.0f));
			drawTextTracked(dl, m_monoSmall, kSize, ImVec2(cx - kw * 0.5f, cy - s(118.0f) + rise), colAccentCyan(a), kicker, s(4.0f));

			// Expanding horizontal rule.
			dl->AddLine(
				ImVec2(cx - lineHalf, cy - s(80.0f) + rise),
				ImVec2(cx + lineHalf, cy - s(80.0f) + rise),
				colBorder(0.32f * a),
				std::max(1.0f, s(1.5f)));

			const float tSize = m_sansTitle->LegacySize;
			const float tw = m_sansTitle->CalcTextSizeA(tSize, FLT_MAX, 0.0f, title).x;
			dl->AddText(m_sansTitle, tSize, ImVec2(cx - tw * 0.5f, cy - s(52.0f) + rise * 0.8f), colTextPrimary(a), title);

			const float subSize = m_sansReg->LegacySize * 1.15f;
			const float sw = m_sansReg->CalcTextSizeA(subSize, FLT_MAX, 0.0f, subtitle).x;
			dl->AddText(m_sansReg, subSize, ImVec2(cx - sw * 0.5f, cy + s(32.0f) + rise * 0.5f), colTextMuted(subA), subtitle);

			drawTextTracked(dl, m_monoReg, tagSize, ImVec2(cx - tagW * 0.5f, cy + s(116.0f)), colTextDim(tagA), tags, s(1.6f));
		}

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
			tr("02 · HOW IT WORKS", "02 · CÓMO FUNCIONA"),
			tr("FROM POLYGONAL MESH TO 3D SIGNED DISTANCE FIELD", "DE MALLA POLIGONAL A CAMPO DE DISTANCIA 3D"),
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
				tr("STEP 1", "PASO 1"),
				tr("Polygonal Mesh", "Malla poligonal"),
				tr("Input triangle soup (SSBO) or live G-Buffer surface", "Triángulos de entrada (SSBO) o muestras del G-Buffer")
			},
			{
				tr("STEP 2", "PASO 2"),
				tr("Seed Voxel Shell", "Voxelización de capa superficial"),
				tr("Store nearest surface points in boundary voxels", "Inicialización atómica de la semilla más cercana por vóxel")
			},
			{
				tr("STEP 3", "PASO 3"),
				tr("Jump Flooding (JFA+1)", "Propagación por saltos (JFA+1)"),
				tr("Propagate nearest seeds in log₂(V)+1 parallel passes", "Propaga las semillas más cercanas en log₂(V)+1 pasadas")
			},
			{
				tr("STEP 4", "PASO 4"),
				tr("Signed Distance Field", "Campo de distancia con signo (SDF)"),
				tr("Compute Euclidean distance + inside/outside sign", "Calcula la distancia euclídea y el signo por votación axial")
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
			const char* statusTag = isActive ? tr("ACTIVE", "ACTIVO") : (isDone ? tr("DONE", "LISTO") : "");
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

		// Right column: dynamic stage/pass header above the GLSL grid.
		static const int kSteps[8] = { 64, 32, 16, 8, 4, 2, 1, 1 };
		const char* stageLabel = tr("STAGE 1: INPUT MESH CONTOUR", "ETAPA 1: CONTORNO DE LA MALLA");
		char rightBadge[64] = "";
		if (jfaPhase < 0.20f)
		{
			stageLabel = tr("STAGE 1: INPUT MESH CONTOUR", "ETAPA 1: CONTORNO DE LA MALLA");
			std::snprintf(rightBadge, sizeof(rightBadge), "%s", tr("TRIANGLES", "TRIÁNGULOS"));
		}
		else if (jfaPhase < 0.40f)
		{
			stageLabel = tr("STAGE 2: SEED BOUNDARY VOXELS", "ETAPA 2: SIEMBRA DE VÓXELES DE FRONTERA");
			std::snprintf(rightBadge, sizeof(rightBadge), "%s", tr("64 × 64 GRID", "REJILLA 64 × 64"));
		}
		else if (jfaPhase < 0.84f)
		{
			const float passT = std::clamp((jfaPhase - 0.40f) / 0.44f, 0.0f, 1.0f);
			const int passIdx = std::min(static_cast<int>(std::floor(passT * 8.0f)), 7);
			stageLabel = tr("STAGE 3: JFA+1 FLOOD PROPAGATION", "ETAPA 3: PROPAGACIÓN JFA+1");
			if (passIdx == 7)
				std::snprintf(rightBadge, sizeof(rightBadge), "%s", tr("PASS 8/8 · k = +1", "PASADA 8/8 · k = +1"));
			else
				std::snprintf(rightBadge, sizeof(rightBadge), tr("PASS %d/8 · k = %d", "PASADA %d/8 · k = %d"), passIdx + 1, kSteps[passIdx]);
		}
		else
		{
			stageLabel = tr("STAGE 4: RESOLVED DISTANCE FIELD", "ETAPA 4: CAMPO DE DISTANCIA RESULTANTE");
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
			{ tr("Seed", "Semilla"), rgba(56, 189, 248, a) },
			{ "d = 0", rgba(245, 248, 252, a) },
			{ tr("d < 0 In", "d < 0 Int."), rgba(24, 120, 235, a) },
			{ tr("d > 0 Out", "d > 0 Ext."), rgba(235, 122, 40, a) },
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
			tr("Propagation cost depends only on grid resolution V³, not on the triangle count.",
			   "El coste de propagación depende solo de la resolución de la rejilla V³, no del número de triángulos."));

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
		std::snprintf(tag, sizeof(tag), tr("SLICE Y = %.2f", "CORTE Y = %.2f"), slicePosition);
		localizeDecimal(tag);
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
			{ tr("White d = 0: Surface", "Blanco d = 0: Superficie"), rgba(248, 250, 252, a), false },
			{ tr("Blue d < 0: Inside", "Azul d < 0: Interior"), rgba(24, 120, 235, a), false },
			{ tr("Orange d > 0: Outside", "Naranja d > 0: Exterior"), rgba(235, 122, 40, a), false },
			{ tr("Rings: Equal-Distance Isolines", "Anillos: Isolíneas de igual distancia"), rgba(90, 108, 134, a), true },
		};
		const Item unsignedItems[3] = {
			{ tr("White d = 0: Surface", "Blanco d = 0: Superficie"), rgba(248, 250, 252, a), false },
			{ tr("Orange: Distance to Nearest Triangle", "Naranja: Distancia al triángulo más cercano"), rgba(235, 122, 40, a), false },
			{ tr("Rings: Equal-Distance Isolines", "Anillos: Isolíneas de igual distancia"), rgba(90, 108, 134, a), true },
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
		dl->AddText(m_monoSmall, fSize, ImVec2(x0, ty), colTextPrimary(0.9f * a), tr("0 Δx (Exact)", "0 Δx (Exacto)"));
		const char* midTxt = "1 Δx";
		const float mw = m_monoSmall->CalcTextSizeA(fSize, FLT_MAX, 0.0f, midTxt).x;
		dl->AddText(m_monoSmall, fSize, ImVec2((x0 + x1) * 0.5f - mw * 0.5f, ty), colTextMuted(a), midTxt);
		const char* maxTxt = tr("2+ Δx (High Error)", "2+ Δx (Error alto)");
		const float xw = m_monoSmall->CalcTextSizeA(fSize, FLT_MAX, 0.0f, maxTxt).x;
		dl->AddText(m_monoSmall, fSize, ImVec2(x1 - xw, ty), colTextPrimary(0.9f * a), maxTxt);

		// Reference contour swatch to the right of the colorbar.
		const float sx = x1 + s(40.0f);
		dl->AddRectFilled(ImVec2(sx, y0 + s(3.0f)), ImVec2(sx + s(18.0f), y0 + s(15.0f)), rgba(51, 242, 255, a), s(2.0f));
		dl->AddText(m_monoSmall, fSize, ImVec2(sx + s(26.0f), y0 + s(1.0f)), colTextMuted(a),
			tr("Exact d = 0 Surface", "Isosuperficie cero de referencia"));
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
				colAccentCyan(a), tr("TRIANGLE SHELL VOXELIZATION", "VOXELIZACIÓN DE TRIÁNGULOS"), s(1.6f));

			const char* pill = tr("473.4× FASTER", "473,4× MÁS RÁPIDO");
			const float pw = m_monoBold->CalcTextSizeA(m_monoBold->LegacySize * 0.80f, FLT_MAX, 0.0f, pill).x;
			const float px0 = x1 - pw - s(40.0f);
			dl->AddRectFilled(ImVec2(px0, cy0 + s(18.0f)), ImVec2(x1 - s(22.0f), cy0 + s(46.0f)), rgba(56, 189, 248, 0.16f * a), s(3.0f));
			dl->AddRect(ImVec2(px0, cy0 + s(18.0f)), ImVec2(x1 - s(22.0f), cy0 + s(46.0f)), colAccentCyan(0.65f * a), s(3.0f), 0, 1.0f);
			dl->AddText(m_monoBold, m_monoBold->LegacySize * 0.80f, ImVec2(px0 + s(9.0f), cy0 + s(23.0f)), colAccentCyan(a), pill);

			dl->AddText(m_sansBig, m_sansBig->LegacySize * 1.05f, ImVec2(tx, cy0 + s(62.0f)), colTextPrimary(a),
				tr("21.19 ms", "21,19 ms"));
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.90f,
				ImVec2(tx + s(m_lang == Language::Es ? 218.0f : 228.0f), cy0 + s(82.0f)), colTextMuted(a),
				tr("signed (17.74 ms uns.)", "con signo (17,74 ms sin signo)"));

			const float barX0 = tx;
			const float barX1 = x1 - s(28.0f);
			const float barY0 = cy0 + s(134.0f);
			const float barH = s(22.0f);
			const float fill = easeOutCubic(localTime / 0.18f);
			dl->AddRectFilled(ImVec2(barX0, barY0), ImVec2(barX1, barY0 + barH), colSurface(0.95f * a), s(2.0f));
			dl->AddRectFilled(ImVec2(barX0, barY0), ImVec2(barX0 + (barX1 - barX0) * fill, barY0 + barH), colAccentCyan(a), s(2.0f));
			dl->AddText(m_monoBold, m_monoSmall->LegacySize * 0.86f, ImVec2(barX0, barY0 + barH + s(10.0f)),
				colAccentCyan(a), tr("DONE IN 0.02 s  ·  REAL-TIME READY", "LISTO EN 0,02 s  ·  TIEMPO REAL"));
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.84f, ImVec2(barX0, barY0 + barH + s(40.0f)),
				colTextMuted(a), tr("MAE 0.0008 Δx (unsigned)  ·  0.0225 Δx (signed)",
				                    "MAE 0,0008 Δx (sin signo)  ·  0,0225 Δx (con signo)"));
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
				colAccentAmber(a), tr("EXHAUSTIVE POINT-TO-TRIANGLE", "CÁLCULO EXHAUSTIVO PUNTO-TRIÁNGULO"), s(1.6f));

			const char* pill = finished
				? tr("FINISHED (10.03 s)", "TERMINADO (10,03 s)")
				: tr("OFFLINE ONLY", "SOLO OFFLINE");
			const float pw = m_monoBold->CalcTextSizeA(m_monoBold->LegacySize * 0.78f, FLT_MAX, 0.0f, pill).x;
			const float px0 = x1 - pw - s(40.0f);
			dl->AddRectFilled(ImVec2(px0, cy0 + s(18.0f)), ImVec2(x1 - s(22.0f), cy0 + s(46.0f)), rgba(245, 158, 11, 0.14f * a), s(3.0f));
			dl->AddRect(ImVec2(px0, cy0 + s(18.0f)), ImVec2(x1 - s(22.0f), cy0 + s(46.0f)), colAccentAmber(0.55f * a), s(3.0f), 0, 1.0f);
			dl->AddText(m_monoBold, m_monoBold->LegacySize * 0.78f, ImVec2(px0 + s(9.0f), cy0 + s(23.0f)), colAccentAmber(a), pill);

			char clockBuf[64];
			std::snprintf(clockBuf, sizeof(clockBuf), "%.0f ms", elapsedMs);
			dl->AddText(m_sansBig, m_sansBig->LegacySize * 1.05f, ImVec2(tx, cy0 + s(62.0f)), colTextPrimary(a), clockBuf);
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.90f, ImVec2(tx + s(242.0f), cy0 + s(82.0f)), colTextMuted(a),
				tr("/ 10,030 ms (10.03 s)", "/ 10 030 ms (10,03 s)"));

			const float barX0 = tx;
			const float barX1 = x1 - s(28.0f);
			const float barY0 = cy0 + s(134.0f);
			const float barH = s(22.0f);
			dl->AddRectFilled(ImVec2(barX0, barY0), ImVec2(barX1, barY0 + barH), colSurface(0.95f * a), s(2.0f));
			dl->AddRectFilled(ImVec2(barX0, barY0), ImVec2(barX0 + (barX1 - barX0) * frac, barY0 + barH), colAccentAmber(0.90f * a), s(2.0f));

			char statusBuf[96];
			if (finished)
				std::snprintf(statusBuf, sizeof(statusBuf), "%s",
					tr("COMPLETED  ·  473.4× SLOWER THAN JfaVoxelShell",
					   "COMPLETADO  ·  473,4× MÁS LENTO QUE JfaVoxelShell"));
			else
				std::snprintf(statusBuf, sizeof(statusBuf),
					tr("STILL COMPUTING (%.0f%%)  ·  1:1 REAL-TIME CLOCK",
					   "CALCULANDO (%.0f %%)  ·  RELOJ EN TIEMPO REAL 1:1"),
					frac * 100.0f);
			dl->AddText(m_monoBold, m_monoSmall->LegacySize * 0.86f, ImVec2(barX0, barY0 + barH + s(10.0f)),
				colAccentAmber(a), statusBuf);
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.84f, ImVec2(barX0, barY0 + barH + s(40.0f)),
				colTextMuted(a), tr("Unsigned Exact: 4,304 ms (4.30 s)  ·  Not viable in real time",
				                    "Referencia sin signo: 4 304 ms (4,30 s)  ·  Inviable en tiempo real"));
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
			{ 141.129f, tr("141.13 ms", "141,13 ms"), tr("1.0× Ground Truth", "1,0× Referencia"), colBarBaseline(a) },
			{ 7.790f,   tr("7.79 ms", "7,79 ms"),     tr("18.1× faster", "18,1× más rápido"),    colAccentCyan(a) },
			{ 7.959f,   tr("7.96 ms", "7,96 ms"),     tr("17.7× faster", "17,7× más rápido"),    colAccentAmber(a) },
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
		const float y1 = y0 + s(166.0f);

		dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), colSurface(0.88f * a), s(3.0f));
		dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), colBorder(0.20f * a), s(3.0f), 0, 1.0f);
		dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + s(4.0f), y1), colAccentCyan(a), s(1.0f));

		const float tx = x0 + s(20.0f);
		const float bx1 = x1 - s(20.0f);
		drawTextTracked(dl, m_monoSmall, m_monoSmall->LegacySize * 0.84f, ImVec2(tx, y0 + s(16.0f)),
			colAccentCyan(a), tr("LIVE CAMERA G-BUFFER", "G-BUFFER DE CÁMARA"), s(1.4f));

		dl->AddText(m_sansBold, m_sansBold->LegacySize * 0.86f, ImVec2(tx, y0 + s(42.0f)), colTextPrimary(a),
			tr("0.194 ms", "0,194 ms"));
		dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.82f, ImVec2(tx + s(134.0f), y0 + s(49.0f)), colTextMuted(a),
			tr("1.16% of 16.67 ms (60 FPS)", "1,16 % de 16,67 ms (60 FPS)"));

		// Proportional 60 FPS frame budget bar.
		const float barY0 = y0 + s(82.0f);
		const float barH = s(14.0f);
		dl->AddRectFilled(ImVec2(tx, barY0), ImVec2(bx1, barY0 + barH), colSurfaceCard(0.95f * a), s(2.0f));
		const float tinyW = std::max(s(6.0f), (bx1 - tx) * (0.194f / 16.67f));
		dl->AddRectFilled(ImVec2(tx, barY0), ImVec2(tx + tinyW, barY0 + barH), colAccentCyan(a), s(2.0f));

		dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.78f, ImVec2(tx, y0 + s(108.0f)),
			colAccentAmber(a), tr("Exact / Shell: static triangle buffers", "Exact / Shell: buffers estáticos"));
		dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.76f, ImVec2(tx, y0 + s(132.0f)),
			colTextMuted(a), tr("Cannot track vertex-shader deformation", "No capturan la deformación en vertex shader"));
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
			tr("04 · SUMMARY & METHOD SELECTION", "04 · RESUMEN Y GUÍA DE SELECCIÓN"),
			"AMD RADEON RX 9060 XT  ·  128³  ·  GL_R32F  ·  JFA+1",
			a);

		const float titleY = s(106.0f);
		dl->AddText(m_sansBig, m_sansBig->LegacySize, ImVec2(marginX, titleY), colTextPrimary(a),
			tr("When to Use Each SDF Generation Method", "Guía de selección: qué método elegir"));

		dl->AddText(m_monoReg, m_monoReg->LegacySize * 0.92f, ImVec2(marginX, titleY + s(60.0f)), colTextMuted(a),
			tr("Median GPU build time (log scale, ms) — verified Chapter 5 benchmarks",
			   "Tiempo mediano de generación en GPU (escala logarítmica, ms) — evaluación del capítulo 5"));

		// Two-column layout: Left = log-scale paired horizontal bar chart, Right = 3 selection cards.
		const float colTop = s(226.0f);
		const float leftW = contentW * 0.56f;
		const float gapCol = s(56.0f);
		const float rightX = marginX + leftW + gapCol;
		const float rightW = contentW - leftW - gapCol;

		// Left chart legend.
		const float legY = colTop;
		dl->AddRectFilled(ImVec2(marginX, legY + s(4.0f)), ImVec2(marginX + s(18.0f), legY + s(18.0f)), colBarBaseline(a), s(2.0f));
		dl->AddText(m_monoSmall, m_monoSmall->LegacySize, ImVec2(marginX + s(26.0f), legY), colTextMuted(a), "ExactBaseline");
		dl->AddRectFilled(ImVec2(marginX + s(210.0f), legY + s(4.0f)), ImVec2(marginX + s(228.0f), legY + s(18.0f)), colAccentCyan(a), s(2.0f));
		dl->AddText(m_monoSmall, m_monoSmall->LegacySize, ImVec2(marginX + s(236.0f), legY), colTextPrimary(a),
			tr("JfaVoxelShell (or GBuffer*)", "JfaVoxelShell (o GBuffer*)"));

		// Verified figures from docs/capitulos/05_resultados.tex (128^3, GL_R32F, JFA+1).
		struct BenchRow
		{
			const char* name;
			const char* tris;
			float exactMs;
			float jfaMs;
			const char* badge;
			bool exactWins;
		};
		const BenchRow rows[4] = {
			{ tr("Sponza (Signed)", "Sponza (con signo)"), tr("262,266 tris", "262 266 tris"), 10029.861f, 21.189f, tr("473.4×", "473,4×"), false },
			{ tr("Sponza (Unsigned)", "Sponza (sin signo)"), tr("262,266 tris", "262 266 tris"), 4304.301f, 17.743f, tr("242.6×", "242,6×"), false },
			{ "Suzanne", tr("3,936 tris", "3 936 tris"), 141.129f, 7.790f, tr("18.1×", "18,1×"), false },
			{ tr("Control Cube*", "Cubo de control*"), "12 tris (GBuffer)", 0.538f, 7.223f, tr("Exact wins", "Gana Exact"), true },
		};

		// Log scale domain: 0.5 ms to 20,000 ms.
		const float logMin = std::log10(0.5f);
		const float logMax = std::log10(20000.0f);
		const float barX0 = marginX;
		const float barMaxW = leftW - s(138.0f);
		const float chartStartY = colTop + s(56.0f);
		const float rowStride = s(156.0f);

		// Vertical log grid lines.
		const float ticks[5] = { 1.0f, 10.0f, 100.0f, 1000.0f, 10000.0f };
		const char* tickLabels[5] = { "1 ms", "10 ms", "100 ms", "1 s", "10 s" };
		const float chartBottomY = chartStartY + rowStride * 3.0f + s(118.0f);
		for (int i = 0; i < 5; ++i)
		{
			const float frac = (std::log10(ticks[i]) - logMin) / (logMax - logMin);
			const float tx = barX0 + frac * barMaxW;
			dl->AddLine(ImVec2(tx, chartStartY - s(10.0f)), ImVec2(tx, chartBottomY), colBorder(0.08f * a), std::max(1.0f, s(1.0f)));
			const float lw = m_monoSmall->CalcTextSizeA(m_monoSmall->LegacySize * 0.88f, FLT_MAX, 0.0f, tickLabels[i]).x;
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.88f, ImVec2(tx - lw * 0.5f, chartBottomY + s(10.0f)), colTextDim(a), tickLabels[i]);
		}

		for (int r = 0; r < 4; ++r)
		{
			const float rowDelay = 0.25f + 0.35f * static_cast<float>(r);
			const float prog = easeOutQuint((localTime - rowDelay) / 1.4f);
			const float ry = chartStartY + rowStride * static_cast<float>(r);

			dl->AddText(m_sansBold, m_sansBold->LegacySize * 0.86f, ImVec2(barX0, ry), colTextPrimary(a), rows[r].name);
			const float nameW = m_sansBold->CalcTextSizeA(m_sansBold->LegacySize * 0.86f, FLT_MAX, 0.0f, rows[r].name).x;
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.92f, ImVec2(barX0 + nameW + s(14.0f), ry + s(5.0f)), colTextDim(a), rows[r].tris);

			// ExactBaseline bar.
			const float exactFrac = (std::log10(rows[r].exactMs) - logMin) / (logMax - logMin);
			const float exactW = std::max(s(4.0f), exactFrac * barMaxW * prog);
			const float b1y = ry + s(38.0f);
			const float barH = s(24.0f);
			dl->AddRectFilled(ImVec2(barX0, b1y), ImVec2(barX0 + barMaxW, b1y + barH), colSurfaceCard(0.70f * a), s(2.0f));
			dl->AddRectFilled(ImVec2(barX0, b1y), ImVec2(barX0 + exactW, b1y + barH), colBarBaseline(0.78f * a), s(2.0f));

			char exactTxt[48];
			const float exactShown = rows[r].exactMs * prog;
			if (rows[r].exactMs >= 1000.0f)
			{
				const int rounded = static_cast<int>(std::round(exactShown));
				if (m_lang == Language::Es && rounded >= 1000)
					std::snprintf(exactTxt, sizeof(exactTxt), "%d %03d ms", rounded / 1000, rounded % 1000);
				else
					std::snprintf(exactTxt, sizeof(exactTxt), "%d ms", rounded);
			}
			else if (rows[r].exactMs < 10.0f)
				std::snprintf(exactTxt, sizeof(exactTxt), "%.2f ms", exactShown);
			else
				std::snprintf(exactTxt, sizeof(exactTxt), "%.1f ms", exactShown);
			localizeDecimal(exactTxt);
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.95f, ImVec2(barX0 + exactW + s(10.0f), b1y + s(3.0f)), colTextMuted(a * clamp01(prog * 2.0f)), exactTxt);

			// JFA bar.
			const float jfaFrac = (std::log10(rows[r].jfaMs) - logMin) / (logMax - logMin);
			const float jfaW = std::max(s(4.0f), jfaFrac * barMaxW * prog);
			const float b2y = b1y + barH + s(8.0f);
			dl->AddRectFilled(ImVec2(barX0, b2y), ImVec2(barX0 + barMaxW, b2y + barH), colSurfaceCard(0.70f * a), s(2.0f));
			dl->AddRectFilled(ImVec2(barX0, b2y), ImVec2(barX0 + jfaW, b2y + barH), rows[r].exactWins ? colAccentAmber(a) : colAccentCyan(a), s(2.0f));

			char jfaTxt[48];
			std::snprintf(jfaTxt, sizeof(jfaTxt), "%.2f ms", rows[r].jfaMs * prog);
			localizeDecimal(jfaTxt);
			dl->AddText(m_monoBold, m_monoBold->LegacySize * 0.86f, ImVec2(barX0 + jfaW + s(10.0f), b2y + s(2.0f)), colTextPrimary(a * clamp01(prog * 2.0f)), jfaTxt);

			// Speedup / verdict badge on far right of row.
			const float badgeA = a * easeOutCubic((localTime - rowDelay - 0.7f) / 0.5f);
			if (badgeA > 0.01f)
			{
				const float sw = m_monoBold->CalcTextSizeA(m_monoBold->LegacySize * 0.86f, FLT_MAX, 0.0f, rows[r].badge).x;
				const float bx1 = marginX + leftW;
				const float bx0 = bx1 - sw - s(18.0f);
				const float by0 = b1y + s(12.0f);
				const ImU32 bCol = rows[r].exactWins ? colAccentAmber(badgeA) : colAccentCyan(badgeA);
				const ImU32 bFill = rows[r].exactWins ? rgba(245, 158, 11, 0.14f * badgeA) : rgba(56, 189, 248, 0.14f * badgeA);
				dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, by0 + s(32.0f)), bFill, s(3.0f));
				dl->AddRect(ImVec2(bx0, by0), ImVec2(bx1, by0 + s(32.0f)), bCol, s(3.0f), 0, std::max(1.0f, s(1.0f)));
				dl->AddText(m_monoBold, m_monoBold->LegacySize * 0.86f, ImVec2(bx0 + s(9.0f), by0 + s(7.0f)), bCol, rows[r].badge);
			}
		}

		// Right panel: 3 staggered method selection & key result cards.
		struct KpiCard
		{
			const char* value;
			const char* title;
			const char* detail;
			bool cyan;
		};
		const KpiCard kpis[3] = {
			{
				tr("473.4×", "473,4×"),
				tr("JfaVoxelShell  ·  COMPLEX STATIC MESHES", "JfaVoxelShell  ·  MALLAS ESTÁTICAS COMPLEJAS"),
				tr("Full interior coverage · MAE < 0.023 Δx · SSIM > 0.9998", "Cobertura interior total · MAE < 0,023 Δx · SSIM > 0,9998"),
				true
			},
			{
				tr("7.1–7.4 ms", "7,1–7,4 ms"),
				tr("JfaGBufferSplat  ·  EXTERIOR ATLAS", "JfaGBufferSplat  ·  ATLAS ORTOGRÁFICO"),
				tr("Constant-time seeding · misses occluded interiors", "Siembra en tiempo constante · omite interiores ocluidos"),
				true
			},
			{
				tr("0.19–0.28 ms", "0,19–0,28 ms"),
				tr("JfaCameraGBuffer  ·  DYNAMIC 48³ VOLUMES", "JfaCameraGBuffer  ·  VOLÚMENES DINÁMICOS 48³"),
				tr("Moving & deforming meshes · 89.9% skipped (cycle 2)", "Objetos móviles y deformables · 89,9 % omitido (ciclo 2)"),
				false
			},
		};

		const float cardH = s(188.0f);
		const float cardGap = s(36.0f);
		for (int k = 0; k < 3; ++k)
		{
			const float enterT = (localTime - (0.4f + 0.75f * static_cast<float>(k))) / 0.65f;
			const float ka = a * easeOutCubic(enterT);
			if (ka <= 0.001f) continue;

			const float shiftY = s(16.0f) * (1.0f - easeOutQuint(enterT));
			const float cy0 = colTop + (cardH + cardGap) * static_cast<float>(k) + shiftY;
			const float cy1 = cy0 + cardH;

			dl->AddRectFilled(ImVec2(rightX, cy0), ImVec2(rightX + rightW, cy1), colSurfaceCard(0.88f * ka), s(3.0f));
			dl->AddRect(ImVec2(rightX, cy0), ImVec2(rightX + rightW, cy1), colBorder(0.14f * ka), s(3.0f), 0, std::max(1.0f, s(1.0f)));
			const ImU32 accent = kpis[k].cyan ? colAccentCyan(ka) : colAccentAmber(ka);
			dl->AddRectFilled(ImVec2(rightX, cy0), ImVec2(rightX + s(4.0f), cy1), accent, s(1.0f));

			dl->AddText(m_sansBig, m_sansBig->LegacySize * 0.94f, ImVec2(rightX + s(26.0f), cy0 + s(34.0f)), colTextPrimary(ka), kpis[k].value);
			drawTextTracked(dl, m_monoSmall, m_monoSmall->LegacySize * 0.88f, ImVec2(rightX + s(26.0f), cy0 + s(100.0f)), accent, kpis[k].title, s(1.2f));
			dl->AddText(m_monoSmall, m_monoSmall->LegacySize * 0.86f, ImVec2(rightX + s(26.0f), cy0 + s(130.0f)), colTextMuted(ka), kpis[k].detail);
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

		const char* t1 = tr(
			"GPU-Accelerated Signed Distance Field Generation",
			"Generación acelerada en GPU de campos de distancia");
		const char* t2 = tr(
			"from Polygonal Meshes",
			"con signo (SDF) a partir de mallas poligonales");
		const float tSize = m_sansBig->LegacySize * (m_lang == Language::Es ? 0.86f : 0.96f);
		const float t1w = m_sansBig->CalcTextSizeA(tSize, FLT_MAX, 0.0f, t1).x;
		const float t2w = m_sansBig->CalcTextSizeA(tSize, FLT_MAX, 0.0f, t2).x;
		dl->AddText(m_sansBig, tSize, ImVec2(cx - t1w * 0.5f, cy - s(170.0f)), colTextPrimary(a), t1);
		dl->AddText(m_sansBig, tSize, ImVec2(cx - t2w * 0.5f, cy - s(112.0f)), colTextPrimary(a), t2);

		const float lineHalf = s(210.0f) * easeOutQuint(localTime / 0.9f);
		dl->AddLine(ImVec2(cx - lineHalf, cy - s(40.0f)), ImVec2(cx + lineHalf, cy - s(40.0f)), colAccentCyan(0.65f * a), std::max(1.0f, s(1.5f)));

		const char* author = tr(
			"Daniel Martí Casanova  ·  Master's Thesis (TFM)  ·  Universitat Oberta de Catalunya (UOC)",
			"Daniel Martí Casanova  ·  Trabajo Final de Máster (TFM)  ·  Universitat Oberta de Catalunya (UOC)");
		const float aSize = m_sansReg->LegacySize * 0.98f;
		const float aw = m_sansReg->CalcTextSizeA(aSize, FLT_MAX, 0.0f, author).x;
		dl->AddText(m_sansReg, aSize, ImVec2(cx - aw * 0.5f, cy - s(12.0f)), colTextPrimary(a), author);

		const char* stack = tr(
			"C++20  ·  OpenGL 4.6  ·  GLSL Compute  ·  SDL3  ·  Dear ImGui",
			"C++20  ·  OpenGL 4.6  ·  Compute Shaders GLSL  ·  SDL3  ·  Dear ImGui");
		const float stSize = m_monoReg->LegacySize;
		const float stw = measureTracked(m_monoReg, stSize, stack, s(1.4f));
		drawTextTracked(dl, m_monoReg, stSize, ImVec2(cx - stw * 0.5f, cy + s(40.0f)), colTextMuted(a), stack, s(1.4f));

		const char* repo = "github.com/damacaa/mesh-to-sdf-gpu";
		const float rw = measureTracked(m_monoBold, m_monoBold->LegacySize, repo, s(1.2f));
		drawTextTracked(dl, m_monoBold, m_monoBold->LegacySize, ImVec2(cx - rw * 0.5f, cy + s(96.0f)), colAccentCyan(a), repo, s(1.2f));

		const char* credits1 = tr(
			"3D Assets: Crytek Sponza (M. Dabrović, F. Meinl, A. Pestana, H.-K. Arntzen)  ·  Suzanne (W.-P. van Overbruggen / Blender)",
			"Modelos 3D: Crytek Sponza (M. Dabrović, F. Meinl, A. Pestana, H.-K. Arntzen)  ·  Suzanne (W.-P. van Overbruggen / Blender)");
		const char* credits2 = tr(
			"Noise Masks: Spatiotemporal Blue Noise (NVIDIA Research)  ·  Reference Scene: Cornell Box (Cornell University)",
			"Ruido azul STBN: NVIDIA Research  ·  Escena de prueba: Cornell Box (Universidad de Cornell)");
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
