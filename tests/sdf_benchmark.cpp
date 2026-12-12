#include "benchmark/LightingMetrics.h"
#include "renderer/Camera.h"
#include "renderer/Model.h"
#include "renderer/PathTracerPipeline.h"
#include "renderer/Scenes.h"
#include "renderer/SdfGenerator.h"
#include "renderer/Texture3D.h"

#include <SDL3/SDL.h>
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <json.h>
#include <stb/stb_image_write.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace
{
constexpr GLenum kGpuDedicatedMemNvx = 0x9047;
constexpr int kOrthoAtlasTileSize = 256;

void require(bool condition, const std::string& message)
{
	if (!condition)
	{
		throw std::runtime_error(message);
	}
}

std::string glErrorToString(GLenum error)
{
	switch (error)
	{
	case GL_NO_ERROR: return "GL_NO_ERROR";
	case GL_INVALID_ENUM: return "GL_INVALID_ENUM";
	case GL_INVALID_VALUE: return "GL_INVALID_VALUE";
	case GL_INVALID_OPERATION: return "GL_INVALID_OPERATION";
	case GL_OUT_OF_MEMORY: return "GL_OUT_OF_MEMORY";
	case GL_INVALID_FRAMEBUFFER_OPERATION: return "GL_INVALID_FRAMEBUFFER_OPERATION";
	default: return std::to_string(error);
	}
}

std::string g_glFailure;
void APIENTRY glDebugCallback(
	GLenum,
	GLenum type,
	GLuint,
	GLenum severity,
	GLsizei,
	const GLchar* message,
	const void*)
{
	if (type == GL_DEBUG_TYPE_ERROR || severity == GL_DEBUG_SEVERITY_HIGH)
	{
		g_glFailure = message ? message : "Unknown OpenGL debug error";
	}
}

void checkGl(const std::string& context)
{
	if (!g_glFailure.empty())
	{
		std::string msg = g_glFailure;
		g_glFailure.clear();
		throw std::runtime_error("OpenGL error during " + context + ": " + msg);
	}
	GLenum err = glGetError();
	if (err != GL_NO_ERROR)
	{
		throw std::runtime_error("OpenGL code during " + context + ": " + glErrorToString(err));
	}
}

class GlContext
{
public:
	SDL_Window* window = nullptr;
	SDL_GLContext context = nullptr;

	GlContext(int width, int height)
	{
		try
		{
			require(SDL_Init(SDL_INIT_VIDEO), SDL_GetError());
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 6);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
			SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
			window = SDL_CreateWindow("SDF Benchmark", width, height, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
			require(window != nullptr, SDL_GetError());
			context = SDL_GL_CreateContext(window);
			require(context != nullptr, SDL_GetError());
			require(SDL_GL_MakeCurrent(window, context), SDL_GetError());
			require(gladLoadGLLoader(reinterpret_cast<GLADloadproc>(SDL_GL_GetProcAddress)) != 0,
				"Cannot load OpenGL 4.6 functions.");
			SDL_GL_SetSwapInterval(0);
			if (glDebugMessageCallback != nullptr)
			{
				glEnable(GL_DEBUG_OUTPUT);
				glDebugMessageCallback(glDebugCallback, nullptr);
			}
		}
		catch (...)
		{
			close();
			throw;
		}
	}

	~GlContext() { close(); }

private:
	void close()
	{
		if (context)
		{
			SDL_GL_DestroyContext(context);
			context = nullptr;
		}
		if (window)
		{
			SDL_DestroyWindow(window);
			window = nullptr;
		}
		SDL_Quit();
	}
};

std::string isoTimestampUtc()
{
	const auto now = std::chrono::system_clock::now();
	const std::time_t tt = std::chrono::system_clock::to_time_t(now);
	std::tm utc{};
#ifdef _WIN32
	gmtime_s(&utc, &tt);
#else
	gmtime_r(&tt, &utc);
#endif
	std::ostringstream out;
	out << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
	return out.str();
}

std::string readTextFile(const fs::path& path)
{
	std::ifstream file(path);
	require(bool(file), "Cannot open file: " + path.string());
	std::ostringstream ss;
	ss << file.rdbuf();
	return ss.str();
}

void writeJsonFile(const fs::path& path, const Json& data)
{
	std::ofstream file(path);
	file.exceptions(std::ios::badbit | std::ios::failbit);
	file << data.dump(2) << '\n';
}

std::string csvEscape(const std::string& value)
{
	if (value.find_first_of(",\"\n\r") == std::string::npos)
	{
		return value;
	}
	std::string out = "\"";
	for (char c : value)
	{
		if (c == '"')
		{
			out += "\"\"";
		}
		else
		{
			out += c;
		}
	}
	out += "\"";
	return out;
}

std::string jsonCell(const Json& value)
{
	if (value.is_null())
	{
		return "";
	}
	if (value.is_string())
	{
		return csvEscape(value.get<std::string>());
	}
	if (value.is_boolean())
	{
		return value.get<bool>() ? "true" : "false";
	}
	if (value.is_number_integer())
	{
		return std::to_string(value.get<int64_t>());
	}
	if (value.is_number_unsigned())
	{
		return std::to_string(value.get<uint64_t>());
	}
	if (value.is_number_float())
	{
		std::ostringstream ss;
		ss << std::setprecision(9) << value.get<double>();
		return ss.str();
	}
	return csvEscape(value.dump());
}

void writeCsvFile(const fs::path& path, const std::vector<std::string>& columns, const std::vector<Json>& rows)
{
	std::ofstream file(path);
	file.exceptions(std::ios::badbit | std::ios::failbit);
	for (size_t i = 0; i < columns.size(); ++i)
	{
		if (i > 0) file << ',';
		file << csvEscape(columns[i]);
	}
	file << '\n';
	for (const auto& row : rows)
	{
		for (size_t i = 0; i < columns.size(); ++i)
		{
			if (i > 0) file << ',';
			if (row.contains(columns[i]))
			{
				file << jsonCell(row.at(columns[i]));
			}
		}
		file << '\n';
	}
}

std::string methodName(renderer::SdfMethod m)
{
	switch (m)
	{
	case renderer::SdfMethod::ExactBaseline: return "ExactBaseline";
	case renderer::SdfMethod::JfaVoxelShell: return "JfaVoxelShell";
	case renderer::SdfMethod::JfaGBufferSplat: return "JfaGBufferSplat";
	case renderer::SdfMethod::JfaCameraGBuffer: return "JfaCameraGBuffer";
	}
	return "Unknown";
}

std::string variantName(renderer::JfaVariant v)
{
	switch (v)
	{
	case renderer::JfaVariant::Standard: return "Standard";
	case renderer::JfaVariant::JfaPlus1: return "JFA+1";
	case renderer::JfaVariant::OnePlusJfa: return "1+JFA";
	}
	return "Unknown";
}

std::string formatName(renderer::SdfFormat f)
{
	return (f == renderer::SdfFormat::R16F) ? "GL_R16F" : "GL_R32F";
}

struct StatSummary
{
	int count = 0;
	double mean = 0.0;
	double median = 0.0;
	double stddev = 0.0;
	double minVal = 0.0;
	double maxVal = 0.0;
	std::vector<double> samples;
};

StatSummary summarize(const std::vector<double>& values)
{
	StatSummary s{};
	s.samples = values;
	s.count = static_cast<int>(values.size());
	if (values.empty())
	{
		return s;
	}
	std::vector<double> sorted = values;
	std::sort(sorted.begin(), sorted.end());
	s.minVal = sorted.front();
	s.maxVal = sorted.back();
	if (sorted.size() % 2 == 1)
	{
		s.median = sorted[sorted.size() / 2];
	}
	else
	{
		s.median = 0.5 * (sorted[sorted.size() / 2 - 1] + sorted[sorted.size() / 2]);
	}
	const double sum = std::accumulate(values.begin(), values.end(), 0.0);
	s.mean = sum / static_cast<double>(values.size());
	if (values.size() > 1)
	{
		double sq = 0.0;
		for (double v : values)
		{
			const double d = v - s.mean;
			sq += d * d;
		}
		s.stddev = std::sqrt(sq / static_cast<double>(values.size() - 1));
	}
	return s;
}

Json statJson(const StatSummary& s)
{
	return {
		{"count", s.count},
		{"mean_ms", s.mean},
		{"median_ms", s.median},
		{"std_ms", s.stddev},
		{"min_ms", s.minVal},
		{"max_ms", s.maxVal},
		{"samples_ms", s.samples}
	};
}

struct VramBreakdown
{
	double outputTexMib = 0.0;
	double ssboMib = 0.0;
	double atomicSeedMib = 0.0;
	double windingDeltaMib = 0.0;
	double jfaPingPongMib = 0.0;
	double persistentSeedMib = 0.0;
	double orthoAtlasMib = 0.0;
	double reportedStaticMib = 0.0;
	double reportedTempMib = 0.0;
	double activeTempMib = 0.0;
	double totalAllocatedMib = 0.0;
	double totalActiveMib = 0.0;
};

VramBreakdown computeVramBreakdown(
	renderer::SdfMethod method,
	int resolution,
	renderer::SdfFormat format,
	size_t triangleCount,
	bool unsignedDistance,
	bool accumulateSeeds,
	bool liveCapture,
	const renderer::SdfStats* reportedStats = nullptr)
{
	constexpr double kMib = 1024.0 * 1024.0;
	const double voxels = static_cast<double>(resolution) * resolution * resolution;
	const double outBpv = (format == renderer::SdfFormat::R16F) ? 2.0 : 4.0;
	const bool isExact = (method == renderer::SdfMethod::ExactBaseline);
	const bool isGBuffer = (method == renderer::SdfMethod::JfaGBufferSplat
		|| method == renderer::SdfMethod::JfaCameraGBuffer);
	const bool usesWinding = (method == renderer::SdfMethod::JfaVoxelShell && !unsignedDistance);
	const bool usesPersistent = (method == renderer::SdfMethod::JfaCameraGBuffer && accumulateSeeds);

	VramBreakdown v{};
	v.outputTexMib = (voxels * outBpv) / kMib;
	v.ssboMib = isGBuffer ? 0.0 : (static_cast<double>(triangleCount) * sizeof(renderer::GpuTriangle)) / kMib;

	if (!isExact)
	{
		v.atomicSeedMib = (voxels * 4.0) / kMib;
		v.windingDeltaMib = (voxels * 4.0) / kMib;
		v.jfaPingPongMib = (voxels * 4.0 * 16.0) / kMib;
		v.persistentSeedMib = (voxels * 2.0 * 16.0) / kMib;
		if (isGBuffer && !liveCapture)
		{
			const double atlasPixels = static_cast<double>(kOrthoAtlasTileSize * 3) * (kOrthoAtlasTileSize * 2);
			v.orthoAtlasMib = (atlasPixels * (8.0 + 16.0 + 16.0 + 4.0 + 4.0)) / kMib;
		}
	}

	const double allocatedTemp = v.ssboMib + v.atomicSeedMib + v.windingDeltaMib
		+ v.jfaPingPongMib + v.persistentSeedMib + v.orthoAtlasMib;
	v.activeTempMib = v.ssboMib + v.atomicSeedMib + v.jfaPingPongMib + v.orthoAtlasMib
		+ (usesWinding ? v.windingDeltaMib : 0.0)
		+ (usesPersistent ? v.persistentSeedMib : 0.0);

	v.reportedStaticMib = reportedStats ? reportedStats->staticVramMb : v.outputTexMib;
	v.reportedTempMib = reportedStats ? reportedStats->tempVramMb : allocatedTemp;
	v.totalAllocatedMib = v.outputTexMib + allocatedTemp;
	v.totalActiveMib = v.outputTexMib + v.activeTempMib;
	return v;
}

Json vramJson(const VramBreakdown& v)
{
	return {
		{"output_tex_mib", v.outputTexMib},
		{"ssbo_mib", v.ssboMib},
		{"atomic_seed_mib", v.atomicSeedMib},
		{"winding_delta_mib", v.windingDeltaMib},
		{"jfa_pingpong_mib", v.jfaPingPongMib},
		{"persistent_seed_mib", v.persistentSeedMib},
		{"ortho_atlas_mib", v.orthoAtlasMib},
		{"reported_static_vram_mib", v.reportedStaticMib},
		{"reported_temp_vram_mib", v.reportedTempMib},
		{"active_temp_vram_mib", v.activeTempMib},
		{"total_allocated_mib", v.totalAllocatedMib},
		{"total_active_mib", v.totalActiveMib}
	};
}

std::vector<float> readTexture3DFloats(const renderer::Texture3D& tex)
{
	const size_t count = static_cast<size_t>(tex.getWidth())
		* static_cast<size_t>(tex.getHeight())
		* static_cast<size_t>(tex.getDepth());
	std::vector<float> data(count, 0.0f);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glBindTexture(GL_TEXTURE_3D, tex.id);
	glGetTexImage(GL_TEXTURE_3D, 0, GL_RED, GL_FLOAT, data.data());
	glBindTexture(GL_TEXTURE_3D, 0);
	return data;
}

struct DetailedError
{
	size_t totalVoxels = 0;
	size_t validVoxels = 0;
	size_t nonfiniteVoxels = 0;
	double voxelSize = 0.0;
	double mae = 0.0;
	double rmse = 0.0;
	double maxError = 0.0;
	double p95Error = 0.0;
	double p99Error = 0.0;
	double meanSignedBias = 0.0;
	double signMatchPct = 100.0;
	size_t signMismatchCount = 0;
	size_t falseInsideCount = 0;
	size_t falseOutsideCount = 0;
	size_t bandVoxels = 0;
	double bandMae = 0.0;
	double bandRmse = 0.0;
	double bandMaxError = 0.0;
	double bandP99Error = 0.0;
	double bandSignMatchPct = 100.0;
	size_t shellVoxels = 0;
	double shellMae = 0.0;
	double shellMaxError = 0.0;
};

double nthPercentile(std::vector<float>& values, double fraction)
{
	if (values.empty())
	{
		return 0.0;
	}
	size_t idx = static_cast<size_t>(std::floor(fraction * static_cast<double>(values.size() - 1)));
	idx = std::min(idx, values.size() - 1);
	std::nth_element(values.begin(), values.begin() + static_cast<ptrdiff_t>(idx), values.end());
	return static_cast<double>(values[idx]);
}

DetailedError computeDetailedError(
	const std::vector<float>& candidate,
	const std::vector<float>& reference,
	double voxelSize)
{
	require(candidate.size() == reference.size(), "Volume size mismatch during error computation.");
	DetailedError e{};
	e.totalVoxels = candidate.size();
	e.voxelSize = voxelSize;

	const double bandRadius = 2.0 * voxelSize;
	const double shellRadius = 1.74 * voxelSize;

	std::vector<float> allErrors;
	allErrors.reserve(candidate.size());
	std::vector<float> bandErrors;

	double absSum = 0.0;
	double sqSum = 0.0;
	double signedSum = 0.0;
	double bandAbsSum = 0.0;
	double bandSqSum = 0.0;
	size_t bandSignMatches = 0;
	double shellAbsSum = 0.0;

	for (size_t i = 0; i < candidate.size(); ++i)
	{
		const float c = candidate[i];
		const float r = reference[i];
		if (!std::isfinite(c) || !std::isfinite(r))
		{
			++e.nonfiniteVoxels;
			continue;
		}
		++e.validVoxels;
		const double diff = static_cast<double>(c) - static_cast<double>(r);
		const double absErr = std::abs(diff);
		absSum += absErr;
		sqSum += diff * diff;
		signedSum += diff;
		e.maxError = std::max(e.maxError, absErr);
		allErrors.push_back(static_cast<float>(absErr));

		const bool cIn = (c < 0.0f);
		const bool rIn = (r < 0.0f);
		if (cIn != rIn)
		{
			++e.signMismatchCount;
			if (cIn && !rIn) ++e.falseInsideCount;
			if (!cIn && rIn) ++e.falseOutsideCount;
		}

		const double absRef = std::abs(static_cast<double>(r));
		if (absRef <= bandRadius)
		{
			++e.bandVoxels;
			bandAbsSum += absErr;
			bandSqSum += diff * diff;
			e.bandMaxError = std::max(e.bandMaxError, absErr);
			bandErrors.push_back(static_cast<float>(absErr));
			if (cIn == rIn) ++bandSignMatches;
		}
		if (absRef <= shellRadius)
		{
			++e.shellVoxels;
			shellAbsSum += absErr;
			e.shellMaxError = std::max(e.shellMaxError, absErr);
		}
	}

	if (e.validVoxels > 0)
	{
		const double invN = 1.0 / static_cast<double>(e.validVoxels);
		e.mae = absSum * invN;
		e.rmse = std::sqrt(sqSum * invN);
		e.meanSignedBias = signedSum * invN;
		e.signMatchPct = 100.0 * static_cast<double>(e.validVoxels - e.signMismatchCount) * invN;
		e.p95Error = nthPercentile(allErrors, 0.95);
		e.p99Error = nthPercentile(allErrors, 0.99);
	}
	if (e.bandVoxels > 0)
	{
		const double invB = 1.0 / static_cast<double>(e.bandVoxels);
		e.bandMae = bandAbsSum * invB;
		e.bandRmse = std::sqrt(bandSqSum * invB);
		e.bandSignMatchPct = 100.0 * static_cast<double>(bandSignMatches) * invB;
		e.bandP99Error = nthPercentile(bandErrors, 0.99);
	}
	if (e.shellVoxels > 0)
	{
		e.shellMae = shellAbsSum / static_cast<double>(e.shellVoxels);
	}
	return e;
}

Json errorMetricsJson(const DetailedError& e)
{
	const double invV = (e.voxelSize > 0.0) ? (1.0 / e.voxelSize) : 0.0;
	return {
		{"total_voxels", e.totalVoxels},
		{"valid_voxels", e.validVoxels},
		{"nonfinite_voxels", e.nonfiniteVoxels},
		{"voxel_size_m", e.voxelSize},
		{"mae_m", e.mae},
		{"rmse_m", e.rmse},
		{"max_error_m", e.maxError},
		{"p95_error_m", e.p95Error},
		{"p99_error_m", e.p99Error},
		{"mean_signed_bias_m", e.meanSignedBias},
		{"mae_voxels", e.mae * invV},
		{"rmse_voxels", e.rmse * invV},
		{"max_error_voxels", e.maxError * invV},
		{"p95_error_voxels", e.p95Error * invV},
		{"p99_error_voxels", e.p99Error * invV},
		{"sign_match_pct", e.signMatchPct},
		{"sign_mismatch_count", e.signMismatchCount},
		{"false_inside_count", e.falseInsideCount},
		{"false_outside_count", e.falseOutsideCount},
		{"band_2vx_voxels", e.bandVoxels},
		{"band_2vx_mae_m", e.bandMae},
		{"band_2vx_rmse_m", e.bandRmse},
		{"band_2vx_max_error_m", e.bandMaxError},
		{"band_2vx_p99_error_m", e.bandP99Error},
		{"band_2vx_mae_voxels", e.bandMae * invV},
		{"band_2vx_rmse_voxels", e.bandRmse * invV},
		{"band_2vx_sign_match_pct", e.bandSignMatchPct},
		{"shell_1_74vx_voxels", e.shellVoxels},
		{"shell_1_74vx_mae_m", e.shellMae},
		{"shell_1_74vx_max_error_m", e.shellMaxError},
		{"shell_1_74vx_max_error_voxels", e.shellMaxError * invV}
	};
}

// Writes a minimal glTF 2.0 mesh with external binary data for Model::loadGLTF.
fs::path writeSyntheticGltf(
	const fs::path& dir,
	const std::string& baseName,
	const std::vector<glm::vec3>& positions,
	const std::vector<glm::vec3>& normals,
	const std::vector<uint32_t>& indices)
{
	require(!positions.empty() && positions.size() == normals.size(), "Invalid synthetic mesh buffers.");
	require(!indices.empty() && indices.size() % 3 == 0, "Invalid synthetic mesh index count.");

	fs::create_directories(dir);
	const std::string binName = baseName + ".bin";
	const fs::path binPath = dir / binName;
	const fs::path gltfPath = dir / (baseName + ".gltf");

	glm::vec3 minPos(std::numeric_limits<float>::max());
	glm::vec3 maxPos(std::numeric_limits<float>::lowest());
	for (const auto& p : positions)
	{
		minPos = glm::min(minPos, p);
		maxPos = glm::max(maxPos, p);
	}

	const size_t posBytes = positions.size() * sizeof(float) * 3;
	const size_t normBytes = normals.size() * sizeof(float) * 3;
	const size_t idxBytes = indices.size() * sizeof(uint32_t);
	const size_t totalBytes = posBytes + normBytes + idxBytes;

	{
		std::ofstream bin(binPath, std::ios::binary);
		bin.exceptions(std::ios::badbit | std::ios::failbit);
		bin.write(reinterpret_cast<const char*>(positions.data()), static_cast<std::streamsize>(posBytes));
		bin.write(reinterpret_cast<const char*>(normals.data()), static_cast<std::streamsize>(normBytes));
		bin.write(reinterpret_cast<const char*>(indices.data()), static_cast<std::streamsize>(idxBytes));
	}

	Json gltf = {
		{"asset", {{"version", "2.0"}, {"generator", "tfm_sdf_benchmark"}}},
		{"scene", 0},
		{"scenes", Json::array({{{"nodes", Json::array({0})}}})},
		{"nodes", Json::array({{{"mesh", 0}, {"name", baseName}}})},
		{"meshes", Json::array({{
			{"name", baseName},
			{"primitives", Json::array({{
				{"attributes", {{"POSITION", 0}, {"NORMAL", 1}}},
				{"indices", 2},
				{"mode", 4}
			}})}
		}})},
		{"buffers", Json::array({{{"uri", binName}, {"byteLength", totalBytes}}})},
		{"bufferViews", Json::array({
			{{"buffer", 0}, {"byteOffset", 0}, {"byteLength", posBytes}, {"target", 34962}},
			{{"buffer", 0}, {"byteOffset", posBytes}, {"byteLength", normBytes}, {"target", 34962}},
			{{"buffer", 0}, {"byteOffset", posBytes + normBytes}, {"byteLength", idxBytes}, {"target", 34963}}
		})},
		{"accessors", Json::array({
			{
				{"bufferView", 0},
				{"componentType", 5126},
				{"count", positions.size()},
				{"type", "VEC3"},
				{"min", {minPos.x, minPos.y, minPos.z}},
				{"max", {maxPos.x, maxPos.y, maxPos.z}}
			},
			{
				{"bufferView", 1},
				{"componentType", 5126},
				{"count", normals.size()},
				{"type", "VEC3"}
			},
			{
				{"bufferView", 2},
				{"componentType", 5125},
				{"count", indices.size()},
				{"type", "SCALAR"}
			}
		})}
	};

	writeJsonFile(gltfPath, gltf);
	return gltfPath;
}

fs::path createControlCubeGltf(const fs::path& dir, float halfExtent)
{
	struct FaceDef
	{
		glm::vec3 normal;
		std::array<glm::vec3, 4> corners;
	};
	const float h = halfExtent;
	const std::array<FaceDef, 6> faces = {{
		{{ 1, 0, 0}, {{{ h,-h,-h}, { h, h,-h}, { h, h, h}, { h,-h, h}}}},
		{{-1, 0, 0}, {{{-h,-h, h}, {-h, h, h}, {-h, h,-h}, {-h,-h,-h}}}},
		{{ 0, 1, 0}, {{{-h, h,-h}, {-h, h, h}, { h, h, h}, { h, h,-h}}}},
		{{ 0,-1, 0}, {{{-h,-h, h}, {-h,-h,-h}, { h,-h,-h}, { h,-h, h}}}},
		{{ 0, 0, 1}, {{{-h,-h, h}, { h,-h, h}, { h, h, h}, {-h, h, h}}}},
		{{ 0, 0,-1}, {{{ h,-h,-h}, {-h,-h,-h}, {-h, h,-h}, { h, h,-h}}}}
	}};

	std::vector<glm::vec3> positions;
	std::vector<glm::vec3> normals;
	std::vector<uint32_t> indices;
	for (const auto& f : faces)
	{
		const uint32_t base = static_cast<uint32_t>(positions.size());
		for (const auto& c : f.corners)
		{
			positions.push_back(c);
			normals.push_back(f.normal);
		}
		std::array<uint32_t, 6> tri = {base + 0, base + 1, base + 2, base + 0, base + 2, base + 3};
		for (int t = 0; t < 2; ++t)
		{
			uint32_t i0 = tri[t * 3 + 0];
			uint32_t i1 = tri[t * 3 + 1];
			uint32_t i2 = tri[t * 3 + 2];
			const glm::vec3 n = glm::cross(positions[i1] - positions[i0], positions[i2] - positions[i0]);
			if (glm::dot(n, f.normal) < 0.0f)
			{
				std::swap(i1, i2);
			}
			indices.push_back(i0);
			indices.push_back(i1);
			indices.push_back(i2);
		}
	}
	return writeSyntheticGltf(dir, "control_cube", positions, normals, indices);
}

struct IcosphereInfo
{
	fs::path path;
	int triangleCount = 0;
	double maxSagitta = 0.0;
	double maxEdgeLength = 0.0;
};

IcosphereInfo createIcosphereGltf(const fs::path& dir, const std::string& name, float radius, int subdivisions)
{
	const float phi = (1.0f + std::sqrt(5.0f)) * 0.5f;
	std::vector<glm::vec3> verts = {
		{-1,  phi, 0}, { 1,  phi, 0}, {-1, -phi, 0}, { 1, -phi, 0},
		{ 0, -1,  phi}, { 0,  1,  phi}, { 0, -1, -phi}, { 0,  1, -phi},
		{ phi, 0, -1}, { phi, 0,  1}, {-phi, 0, -1}, {-phi, 0,  1}
	};
	for (auto& v : verts)
	{
		v = glm::normalize(v);
	}

	std::vector<std::array<uint32_t, 3>> tris = {
		{0,11,5}, {0,5,1}, {0,1,7}, {0,7,10}, {0,10,11},
		{1,5,9}, {5,11,4}, {11,10,2}, {10,7,6}, {7,1,8},
		{3,9,4}, {3,4,2}, {3,2,6}, {3,6,8}, {3,8,9},
		{4,9,5}, {2,4,11}, {6,2,10}, {8,6,7}, {9,8,1}
	};

	for (int s = 0; s < subdivisions; ++s)
	{
		std::unordered_map<uint64_t, uint32_t> midpointCache;
		midpointCache.reserve(tris.size() * 2);
		auto midpoint = [&](uint32_t a, uint32_t b) -> uint32_t {
			const uint64_t lo = std::min(a, b);
			const uint64_t hi = std::max(a, b);
			const uint64_t key = (lo << 32) | hi;
			auto it = midpointCache.find(key);
			if (it != midpointCache.end())
			{
				return it->second;
			}
			const uint32_t idx = static_cast<uint32_t>(verts.size());
			verts.push_back(glm::normalize(0.5f * (verts[a] + verts[b])));
			midpointCache.emplace(key, idx);
			return idx;
		};

		std::vector<std::array<uint32_t, 3>> next;
		next.reserve(tris.size() * 4);
		for (const auto& t : tris)
		{
			const uint32_t ab = midpoint(t[0], t[1]);
			const uint32_t bc = midpoint(t[1], t[2]);
			const uint32_t ca = midpoint(t[2], t[0]);
			next.push_back({t[0], ab, ca});
			next.push_back({t[1], bc, ab});
			next.push_back({t[2], ca, bc});
			next.push_back({ab, bc, ca});
		}
		tris.swap(next);
	}

	std::vector<glm::vec3> positions(verts.size());
	std::vector<glm::vec3> normals(verts.size());
	for (size_t i = 0; i < verts.size(); ++i)
	{
		normals[i] = verts[i];
		positions[i] = verts[i] * radius;
	}

	double maxSagitta = 0.0;
	double maxEdge = 0.0;
	std::vector<uint32_t> indices;
	indices.reserve(tris.size() * 3);
	for (auto t : tris)
	{
		const glm::vec3& a = positions[t[0]];
		const glm::vec3& b = positions[t[1]];
		const glm::vec3& c = positions[t[2]];
		glm::vec3 n = glm::cross(b - a, c - a);
		if (glm::dot(n, a + b + c) < 0.0f)
		{
			std::swap(t[1], t[2]);
			n = -n;
		}
		const glm::vec3 unitN = glm::normalize(n);
		const double planeDist = static_cast<double>(glm::dot(a, unitN));
		maxSagitta = std::max(maxSagitta, static_cast<double>(radius) - planeDist);
		maxEdge = std::max(maxEdge, static_cast<double>(glm::length(b - a)));
		maxEdge = std::max(maxEdge, static_cast<double>(glm::length(c - b)));
		maxEdge = std::max(maxEdge, static_cast<double>(glm::length(a - c)));

		indices.push_back(t[0]);
		indices.push_back(t[1]);
		indices.push_back(t[2]);
	}

	IcosphereInfo info{};
	info.path = writeSyntheticGltf(dir, name, positions, normals, indices);
	info.triangleCount = static_cast<int>(tris.size());
	info.maxSagitta = maxSagitta;
	info.maxEdgeLength = maxEdge;
	return info;
}

std::vector<float> evaluateAnalyticCube(int res, float worldSize, const glm::vec3& worldOffset, const glm::vec3& halfExtents)
{
	std::vector<float> out(static_cast<size_t>(res) * res * res, 0.0f);
	for (int z = 0; z < res; ++z)
	{
		for (int y = 0; y < res; ++y)
		{
			for (int x = 0; x < res; ++x)
			{
				const glm::vec3 uvw = (glm::vec3(x, y, z) + 0.5f) / static_cast<float>(res);
				const glm::vec3 p = (uvw - 0.5f) * worldSize + worldOffset;
				const glm::vec3 q = glm::abs(p) - halfExtents;
				const float outside = glm::length(glm::max(q, glm::vec3(0.0f)));
				const float inside = std::min(std::max(q.x, std::max(q.y, q.z)), 0.0f);
				out[(static_cast<size_t>(z) * res + static_cast<size_t>(y)) * res + static_cast<size_t>(x)] = outside + inside;
			}
		}
	}
	return out;
}

std::vector<float> evaluateAnalyticSphere(int res, float worldSize, const glm::vec3& worldOffset, float radius)
{
	std::vector<float> out(static_cast<size_t>(res) * res * res, 0.0f);
	for (int z = 0; z < res; ++z)
	{
		for (int y = 0; y < res; ++y)
		{
			for (int x = 0; x < res; ++x)
			{
				const glm::vec3 uvw = (glm::vec3(x, y, z) + 0.5f) / static_cast<float>(res);
				const glm::vec3 p = (uvw - 0.5f) * worldSize + worldOffset;
				out[(static_cast<size_t>(z) * res + static_cast<size_t>(y)) * res + static_cast<size_t>(x)] = glm::length(p) - radius;
			}
		}
	}
	return out;
}

// Dispatches ExactBaseline math in small Z-slabs so large reference builds avoid GPU watchdog resets.
class ChunkedExactReference
{
public:
	explicit ChunkedExactReference(const std::string& shadersRoot)
	{
		const std::string common = readTextFile(fs::path(shadersRoot) / "compute" / "sdf_common.glsl");
		std::ostringstream src;
		src << "#version 460 core\n"
			<< "layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;\n"
			<< "layout(r32f, binding = 0) uniform writeonly image3D u_sdfTexture;\n"
			<< common << "\n"
			<< R"(
layout(std430, binding = 0) readonly buffer TriangleBuffer
{
	GpuTriangle triangles[];
};

uniform ivec3 u_resolution;
uniform float u_worldSize;
uniform vec3 u_worldOffset;
uniform uint u_triangleCount;
uniform int u_unsignedDistance;
uniform int u_zOffset;
uniform int u_zLimit;

shared GpuTriangle s_tile[64];

void main()
{
	ivec3 coord = ivec3(
		int(gl_GlobalInvocationID.x),
		int(gl_GlobalInvocationID.y),
		u_zOffset + int(gl_GlobalInvocationID.z));
	bool inBounds = all(lessThan(coord.xy, u_resolution.xy)) && coord.z < u_zLimit && coord.z < u_resolution.z;
	vec3 worldPos = inBounds ? voxelToWorld(coord, u_resolution, u_worldSize, u_worldOffset) : vec3(0.0);

	float minDistSq = u_worldSize * u_worldSize * 16.0;
	float totalSolidAngle = 0.0;
	uint localIdx = gl_LocalInvocationIndex;

	for (uint base = 0u; base < u_triangleCount; base += 64u)
	{
		uint loadIdx = base + localIdx;
		if (loadIdx < u_triangleCount)
		{
			s_tile[localIdx] = triangles[loadIdx];
		}
		barrier();

		if (inBounds)
		{
			uint tileCount = min(64u, u_triangleCount - base);
			for (uint i = 0u; i < tileCount; ++i)
			{
				vec3 a = s_tile[i].v0.xyz;
				vec3 b = s_tile[i].v1.xyz;
				vec3 c = s_tile[i].v2.xyz;

				vec3 bary;
				vec3 q = closestPointOnTriangle(worldPos, a, b, c, bary);
				vec3 diff = worldPos - q;
				float dSq = dot(diff, diff);
				if (dSq < minDistSq)
				{
					minDistSq = dSq;
				}
				if (u_unsignedDistance == 0)
				{
					totalSolidAngle += triangleSolidAngle(worldPos, a, b, c);
				}
			}
		}
		barrier();
	}

	if (!inBounds)
	{
		return;
	}

	float winding = totalSolidAngle / (4.0 * 3.14159265359);
	float signVal = (abs(winding) >= 0.5) ? -1.0 : 1.0;
	float dist = signVal * sqrt(max(minDistSq, 0.0));
	imageStore(u_sdfTexture, coord, vec4(dist, 0.0, 0.0, 0.0));
}
)";
		const std::string code = src.str();
		const char* ptr = code.c_str();
		GLuint shader = glCreateShader(GL_COMPUTE_SHADER);
		glShaderSource(shader, 1, &ptr, nullptr);
		glCompileShader(shader);
		GLint ok = 0;
		glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
		if (!ok)
		{
			GLint len = 0;
			glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &len);
			std::string log(static_cast<size_t>(std::max(1, len)), '\0');
			glGetShaderInfoLog(shader, len, nullptr, log.data());
			glDeleteShader(shader);
			throw std::runtime_error("Chunked reference shader compile failed: " + log);
		}
		m_program = glCreateProgram();
		glAttachShader(m_program, shader);
		glLinkProgram(m_program);
		glDeleteShader(shader);
		glGetProgramiv(m_program, GL_LINK_STATUS, &ok);
		if (!ok)
		{
			GLint len = 0;
			glGetProgramiv(m_program, GL_INFO_LOG_LENGTH, &len);
			std::string log(static_cast<size_t>(std::max(1, len)), '\0');
			glGetProgramInfoLog(m_program, len, nullptr, log.data());
			glDeleteProgram(m_program);
			m_program = 0;
			throw std::runtime_error("Chunked reference shader link failed: " + log);
		}
		glGenBuffers(1, &m_ssbo);
		glGenQueries(1, &m_query);
	}

	~ChunkedExactReference()
	{
		if (m_query) glDeleteQueries(1, &m_query);
		if (m_ssbo) glDeleteBuffers(1, &m_ssbo);
		if (m_program) glDeleteProgram(m_program);
	}

	double build(
		const std::vector<renderer::GpuTriangle>& triangles,
		int res,
		float worldSize,
		const glm::vec3& worldOffset,
		bool unsignedDistance,
		int slabDepth,
		renderer::Texture3D& output)
	{
		if (output.id == 0 || output.getWidth() != res || output.getHeight() != res
			|| output.getDepth() != res || output.getInternalFormat() != GL_R32F)
		{
			output.allocate(res, res, res, GL_R32F);
		}

		glBindBuffer(GL_SHADER_STORAGE_BUFFER, m_ssbo);
		glBufferData(
			GL_SHADER_STORAGE_BUFFER,
			static_cast<GLsizeiptr>(std::max<size_t>(1, triangles.size()) * sizeof(renderer::GpuTriangle)),
			triangles.empty() ? nullptr : triangles.data(),
			GL_STATIC_DRAW);
		glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, m_ssbo);
		output.bindImage(0, GL_WRITE_ONLY);

		glUseProgram(m_program);
		glUniform3i(glGetUniformLocation(m_program, "u_resolution"), res, res, res);
		glUniform1f(glGetUniformLocation(m_program, "u_worldSize"), worldSize);
		glUniform3fv(glGetUniformLocation(m_program, "u_worldOffset"), 1, glm::value_ptr(worldOffset));
		glUniform1ui(glGetUniformLocation(m_program, "u_triangleCount"), static_cast<GLuint>(triangles.size()));
		glUniform1i(glGetUniformLocation(m_program, "u_unsignedDistance"), unsignedDistance ? 1 : 0);

		const GLuint groupsXY = static_cast<GLuint>((res + 3) / 4);
		const int clampedSlab = std::max(4, (slabDepth / 4) * 4);
		double sumGpuMs = 0.0;
		for (int z = 0; z < res; z += clampedSlab)
		{
			const int zEnd = std::min(res, z + clampedSlab);
			const GLuint groupsZ = static_cast<GLuint>((zEnd - z + 3) / 4);
			glUniform1i(glGetUniformLocation(m_program, "u_zOffset"), z);
			glUniform1i(glGetUniformLocation(m_program, "u_zLimit"), zEnd);
			glBeginQuery(GL_TIME_ELAPSED, m_query);
			glDispatchCompute(groupsXY, groupsXY, groupsZ);
			glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
			glEndQuery(GL_TIME_ELAPSED);
			GLuint64 ns = 0;
			glGetQueryObjectui64v(m_query, GL_QUERY_RESULT, &ns);
			glFinish();
			SDL_PumpEvents();
			sumGpuMs += static_cast<double>(ns) / 1e6;
		}
		glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, 0);
		glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
		return sumGpuMs;
	}

private:
	GLuint m_program = 0;
	GLuint m_ssbo = 0;
	GLuint m_query = 0;
};

struct TimedSdfRun
{
	StatSummary total;
	StatSummary seed;
	StatSummary flood;
	StatSummary finalize;
	renderer::SdfStats lastStats{};
};

TimedSdfRun runTimedGeneration(
	renderer::SdfGenerator& generator,
	const renderer::Model& model,
	const renderer::SdfGenerationParams& params,
	renderer::Texture3D& output,
	int targetRuns)
{
	// Warm up triangle SSBO cache, intermediate 3D textures, and GPU clocks.
	renderer::SdfStats warm = generator.generate(model, params, output);
	glFinish();
	SDL_PumpEvents();
	if (warm.totalGpuMs < 50.0f)
	{
		for (int w = 0; w < 3; ++w)
		{
			warm = generator.generate(model, params, output);
			glFinish();
		}
		SDL_PumpEvents();
	}

	int runs = std::max(1, targetRuns);
	if (warm.totalGpuMs > 1500.0f)
	{
		runs = 1;
	}
	else if (warm.totalGpuMs > 250.0f)
	{
		runs = std::min(runs, 3);
	}

	std::vector<double> totals, seeds, floods, fins;
	totals.reserve(static_cast<size_t>(runs));
	seeds.reserve(static_cast<size_t>(runs));
	floods.reserve(static_cast<size_t>(runs));
	fins.reserve(static_cast<size_t>(runs));

	renderer::SdfStats last = warm;
	for (int i = 0; i < runs; ++i)
	{
		last = generator.generate(model, params, output);
		glFinish();
		SDL_PumpEvents();
		totals.push_back(last.totalGpuMs);
		seeds.push_back(last.seedGpuMs);
		floods.push_back(last.floodGpuMs);
		fins.push_back(last.finalizeGpuMs);
	}

	TimedSdfRun result{};
	result.total = summarize(totals);
	result.seed = summarize(seeds);
	result.flood = summarize(floods);
	result.finalize = summarize(fins);
	result.lastStats = last;
	return result;
}

void saveLinearPng(const fs::path& path, const benchmark::Image& image, int width, int height)
{
	std::vector<unsigned char> rgb(static_cast<size_t>(width) * height * 3);
	for (int y = 0; y < height; ++y)
	{
		for (int x = 0; x < width; ++x)
		{
			const auto& px = image[static_cast<size_t>(y) * width + x];
			for (int c = 0; c < 3; ++c)
			{
				const double lin = std::clamp(px[c], 0.0, 1.0);
				const double srgb = (lin <= 0.0031308)
					? 12.92 * lin
					: 1.055 * std::pow(lin, 1.0 / 2.4) - 0.055;
				rgb[(static_cast<size_t>(height - 1 - y) * width + x) * 3 + c] =
					static_cast<unsigned char>(std::lround(std::clamp(srgb, 0.0, 1.0) * 255.0));
			}
		}
	}
	require(stbi_write_png(path.string().c_str(), width, height, 3, rgb.data(), width * 3) != 0,
		"Failed to write PNG: " + path.string());
}

void saveDiffHeatmapPng(
	const fs::path& path,
	const benchmark::Image& candidate,
	const benchmark::Image& reference,
	int width,
	int height,
	double scale)
{
	auto infernoLike = [](double t) -> glm::dvec3 {
		t = std::clamp(t, 0.0, 1.0);
		const std::array<glm::dvec3, 5> stops = {{
			{0.05, 0.06, 0.22},
			{0.38, 0.11, 0.55},
			{0.80, 0.18, 0.25},
			{0.97, 0.56, 0.10},
			{0.99, 0.96, 0.55}
		}};
		const double pos = t * 4.0;
		const size_t idx = std::min<size_t>(3, static_cast<size_t>(std::floor(pos)));
		const double f = pos - static_cast<double>(idx);
		return glm::mix(stops[idx], stops[idx + 1], f);
	};

	std::vector<unsigned char> rgb(static_cast<size_t>(width) * height * 3);
	for (int y = 0; y < height; ++y)
	{
		for (int x = 0; x < width; ++x)
		{
			const size_t i = static_cast<size_t>(y) * width + x;
			const glm::dvec3 d = glm::abs(candidate[i] - reference[i]);
			const double mag = (d.x + d.y + d.z) / 3.0;
			const glm::dvec3 col = infernoLike(mag * scale);
			for (int c = 0; c < 3; ++c)
			{
				rgb[(static_cast<size_t>(height - 1 - y) * width + x) * 3 + c] =
					static_cast<unsigned char>(std::lround(std::clamp(col[c], 0.0, 1.0) * 255.0));
			}
		}
	}
	require(stbi_write_png(path.string().c_str(), width, height, 3, rgb.data(), width * 3) != 0,
		"Failed to write diff heatmap PNG: " + path.string());
}

void saveFloatSliceBin(
	const fs::path& path,
	const std::vector<float>& volume,
	int res,
	int axis,
	int sliceIndex)
{
	std::vector<float> slice(static_cast<size_t>(res) * res, 0.0f);
	const int clamped = std::clamp(sliceIndex, 0, res - 1);
	for (int v = 0; v < res; ++v)
	{
		for (int u = 0; u < res; ++u)
		{
			int x = 0, y = 0, z = 0;
			if (axis == 0) { x = clamped; y = v; z = u; }
			else if (axis == 1) { x = u; y = clamped; z = v; }
			else { x = u; y = v; z = clamped; }
			slice[static_cast<size_t>(v) * res + u] =
				volume[(static_cast<size_t>(z) * res + static_cast<size_t>(y)) * res + static_cast<size_t>(x)];
		}
	}
	std::ofstream out(path, std::ios::binary);
	out.exceptions(std::ios::badbit | std::ios::failbit);
	out.write(reinterpret_cast<const char*>(slice.data()), static_cast<std::streamsize>(slice.size() * sizeof(float)));
}

double computeSsimLuminance(
	const benchmark::Image& a,
	const benchmark::Image& b,
	int width,
	int height)
{
	constexpr double c1 = 0.01 * 0.01;
	constexpr double c2 = 0.03 * 0.03;
	const int block = 8;
	double ssimSum = 0.0;
	int blocks = 0;
	for (int by = 0; by + block <= height; by += block)
	{
		for (int bx = 0; bx + block <= width; bx += block)
		{
			double muA = 0.0, muB = 0.0;
			for (int dy = 0; dy < block; ++dy)
			{
				for (int dx = 0; dx < block; ++dx)
				{
					const size_t i = static_cast<size_t>(by + dy) * width + (bx + dx);
					muA += std::clamp(benchmark::luminance(a[i]), 0.0, 1.0);
					muB += std::clamp(benchmark::luminance(b[i]), 0.0, 1.0);
				}
			}
			const double n = static_cast<double>(block * block);
			muA /= n;
			muB /= n;
			double varA = 0.0, varB = 0.0, cov = 0.0;
			for (int dy = 0; dy < block; ++dy)
			{
				for (int dx = 0; dx < block; ++dx)
				{
					const size_t i = static_cast<size_t>(by + dy) * width + (bx + dx);
					const double la = std::clamp(benchmark::luminance(a[i]), 0.0, 1.0) - muA;
					const double lb = std::clamp(benchmark::luminance(b[i]), 0.0, 1.0) - muB;
					varA += la * la;
					varB += lb * lb;
					cov += la * lb;
				}
			}
			varA /= (n - 1.0);
			varB /= (n - 1.0);
			cov /= (n - 1.0);
			const double num = (2.0 * muA * muB + c1) * (2.0 * cov + c2);
			const double den = (muA * muA + muB * muB + c1) * (varA + varB + c2);
			ssimSum += (den > 0.0) ? (num / den) : 1.0;
			++blocks;
		}
	}
	return (blocks > 0) ? (ssimSum / static_cast<double>(blocks)) : 1.0;
}

renderer::Camera makeSceneCamera(const renderer::SceneDefinition& scene, int width, int height)
{
	renderer::Camera cam(scene.cameraPosition);
	cam.yaw = scene.cameraYaw;
	cam.pitch = scene.cameraPitch;
	cam.updateVectors();
	cam.updateMatrix(width, height);
	return cam;
}

struct Options
{
	fs::path outputDir;
	int runs = 5;
	bool quick = false;
	std::string only = "all";
	double maxSingleExactMs = 2500.0;
	double maxChunkedRefSec = 45.0;
	int lightingRawFrames = 256;
	int viewerFrames = 40;
	int dynamicFrames = 30;
};

Options parseArgs(int argc, char** argv)
{
	Options opt{};
	for (int i = 1; i < argc; ++i)
	{
		const std::string arg = argv[i];
		if (arg == "--help" || arg == "-h")
		{
			std::cout << "Usage: tfm_sdf_benchmark --output DIR [options]\n"
				<< "  --runs N                 Timed runs per SDF config (default: 5)\n"
				<< "  --quick                  Run a smaller fast smoke check\n"
				<< "  --only SECTION           all|analytic|matrix|scaling|camera|dynamic|viewer|lighting\n"
				<< "  --max-single-exact-ms M  Guard limit for one ExactBaseline dispatch (default: 2500)\n"
				<< "  --max-chunked-ref-s S    Time budget for chunked exact reference (default: 45)\n"
				<< "  --lighting-frames N      Raw frames averaged in lighting comparison (default: 256)\n";
			std::exit(0);
		}
		auto nextVal = [&]() -> std::string {
			require(i + 1 < argc, "Missing value for option: " + arg);
			return argv[++i];
		};
		if (arg == "--output") opt.outputDir = nextVal();
		else if (arg == "--runs") opt.runs = std::max(1, std::stoi(nextVal()));
		else if (arg == "--quick") opt.quick = true;
		else if (arg == "--only") opt.only = nextVal();
		else if (arg == "--max-single-exact-ms") opt.maxSingleExactMs = std::stod(nextVal());
		else if (arg == "--max-chunked-ref-s") opt.maxChunkedRefSec = std::stod(nextVal());
		else if (arg == "--lighting-frames") opt.lightingRawFrames = std::max(4, std::stoi(nextVal()));
		else throw std::runtime_error("Unknown option: " + arg);
	}
	require(!opt.outputDir.empty(), "Specify --output DIR.");
	if (opt.quick)
	{
		opt.runs = std::min(opt.runs, 2);
		opt.lightingRawFrames = std::min(opt.lightingRawFrames, 16);
		opt.viewerFrames = 10;
		opt.dynamicFrames = 10;
		opt.maxChunkedRefSec = std::min(opt.maxChunkedRefSec, 5.0);
	}
	return opt;
}

bool sectionEnabled(const Options& opt, const std::string& name)
{
	return opt.only == "all" || opt.only == name;
}

} // namespace

int main(int argc, char** argv)
{
	try
	{
		const Options opt = parseArgs(argc, argv);
		fs::create_directories(opt.outputDir);
		const fs::path synthDir = opt.outputDir / "synthetic_meshes";
		const fs::path sliceDir = opt.outputDir / "slices";
		const fs::path imgDir = opt.outputDir / "images";
		fs::create_directories(synthDir);
		fs::create_directories(sliceDir);
		fs::create_directories(imgDir);

		GlContext gl(960, 540);
		const auto strOrEmpty = [](const GLubyte* s) -> std::string {
			return s ? reinterpret_cast<const char*>(s) : "";
		};
		GLint dedicatedVramKb = 0;
		glGetIntegerv(kGpuDedicatedMemNvx, &dedicatedVramKb);
		if (glGetError() != GL_NO_ERROR)
		{
			dedicatedVramKb = 0;
		}

		Json manifest = {
			{"status", "running"},
			{"started_utc", isoTimestampUtc()},
#ifdef NDEBUG
			{"build_type", "Release"},
#else
			{"build_type", "Debug"},
#endif
			{"gpu_vendor", strOrEmpty(glGetString(GL_VENDOR))},
			{"gpu_renderer", strOrEmpty(glGetString(GL_RENDERER))},
			{"gl_version", strOrEmpty(glGetString(GL_VERSION))},
			{"glsl_version", strOrEmpty(glGetString(GL_SHADING_LANGUAGE_VERSION))},
			{"dedicated_vram_mib", static_cast<double>(dedicatedVramKb) / 1024.0},
			{"options", {
				{"runs", opt.runs},
				{"quick", opt.quick},
				{"only", opt.only},
				{"max_single_exact_ms", opt.maxSingleExactMs},
				{"max_chunked_ref_s", opt.maxChunkedRefSec},
				{"lighting_raw_frames", opt.lightingRawFrames},
				{"viewer_frames", opt.viewerFrames},
				{"dynamic_frames", opt.dynamicFrames}
			}}
		};
		writeJsonFile(opt.outputDir / "manifest.json", manifest);

		std::cout << "GPU: " << manifest["gpu_renderer"].get<std::string>()
			<< " (" << manifest["gl_version"].get<std::string>() << ")\n";

		// Build synthetic control meshes (watertight, outward CCW winding).
		const float kControlHalfExtent = 0.75f;
		const float kControlRadius = 0.75f;
		const fs::path cubePath = createControlCubeGltf(synthDir, kControlHalfExtent);
		const IcosphereInfo sphereS3 = createIcosphereGltf(synthDir, "control_sphere_s3", kControlRadius, 3);
		const IcosphereInfo sphereS4 = createIcosphereGltf(synthDir, "control_sphere_s4", kControlRadius, 4);

		renderer::Model cubeModel, sphereS3Model, sphereS4Model, suzanneModel, sponzaModel;
		require(cubeModel.loadGLTF(cubePath.string()), "Failed to load control_cube.gltf");
		require(sphereS3Model.loadGLTF(sphereS3.path.string()), "Failed to load control_sphere_s3.gltf");
		require(sphereS4Model.loadGLTF(sphereS4.path.string()), "Failed to load control_sphere_s4.gltf");

		const fs::path suzannePath = fs::path(ASSETS_PATH) / "monkey" / "demo.gltf";
		const fs::path sponzaPath = fs::path(ASSETS_PATH) / "sponza-gltf-pbr" / "sponza.glb";
		require(suzanneModel.loadGLTF(suzannePath.string()), "Failed to load demo.gltf");
		require(sponzaModel.loadGLTF(sponzaPath.string()), "Failed to load sponza.glb");

		auto countDoubleSided = [](const renderer::Model& m) -> size_t {
			const auto tris = m.buildGpuTriangles(glm::mat4(1.0f));
			size_t n = 0;
			for (const auto& t : tris)
			{
				if (t.n0.w > 0.5f) ++n;
			}
			return n;
		};
		const size_t sponzaDoubleSided = countDoubleSided(sponzaModel);
		const size_t suzanneDoubleSided = countDoubleSided(suzanneModel);
		std::cout << "Loaded models: cube=" << cubeModel.getTriangleCount()
			<< ", sphere_s3=" << sphereS3Model.getTriangleCount()
			<< ", sphere_s4=" << sphereS4Model.getTriangleCount()
			<< ", suzanne=" << suzanneModel.getTriangleCount()
			<< " (double-sided=" << suzanneDoubleSided << ")"
			<< ", sponza=" << sponzaModel.getTriangleCount()
			<< " (double-sided=" << sponzaDoubleSided << ")\n";

		manifest["models"] = {
			{"control_cube", {{"triangles", cubeModel.getTriangleCount()}, {"half_extent_m", kControlHalfExtent}}},
			{"control_sphere_s3", {{"triangles", sphereS3Model.getTriangleCount()}, {"radius_m", kControlRadius}, {"max_sagitta_m", sphereS3.maxSagitta}, {"max_edge_m", sphereS3.maxEdgeLength}}},
			{"control_sphere_s4", {{"triangles", sphereS4Model.getTriangleCount()}, {"radius_m", kControlRadius}, {"max_sagitta_m", sphereS4.maxSagitta}, {"max_edge_m", sphereS4.maxEdgeLength}}},
			{"suzanne", {{"triangles", suzanneModel.getTriangleCount()}, {"double_sided_triangles", suzanneDoubleSided}}},
			{"sponza", {{"triangles", sponzaModel.getTriangleCount()}, {"double_sided_triangles", sponzaDoubleSided}}}
		};

		renderer::SdfGenerator generator(SHADERS_PATH);
		ChunkedExactReference chunkedRef(SHADERS_PATH);
		checkGl("initialization");

		// Verify chunked exact reference matches SdfGenerator::ExactBaseline on Suzanne at 32^3.
		{
			renderer::SdfGenerationParams p{};
			p.method = renderer::SdfMethod::ExactBaseline;
			p.format = renderer::SdfFormat::R32F;
			p.resolution = 32;
			p.worldSize = 2.0f;
			p.worldOffset = glm::vec3(0.0f);
			p.modelTransform = suzanneModel.computeFitTransform(2.0f, glm::vec3(0.0f), 0.15f);
			renderer::Texture3D directTex, chunkTex;
			generator.generate(suzanneModel, p, directTex);
			chunkedRef.build(suzanneModel.buildGpuTriangles(p.modelTransform), 32, 2.0f, glm::vec3(0.0f), false, 8, chunkTex);
			const auto a = readTexture3DFloats(directTex);
			const auto b = readTexture3DFloats(chunkTex);
			float maxDiff = 0.0f;
			for (size_t i = 0; i < a.size(); ++i)
			{
				maxDiff = std::max(maxDiff, std::abs(a[i] - b[i]));
			}
			require(maxDiff < 1e-6f, "Chunked reference differs from ExactBaseline by " + std::to_string(maxDiff));
			manifest["chunked_reference_verification_max_diff_m"] = maxDiff;
			std::cout << "Verified chunked exact reference max diff = " << maxDiff << " m\n";
		}

		const std::vector<int> resolutions = opt.quick
			? std::vector<int>{32, 64}
			: std::vector<int>{32, 64, 128, 256};

		Json summary = Json::object();

		// -----------------------------------------------------------------
		// 1. Analytic closed-form validation (OE3)
		// -----------------------------------------------------------------
		if (sectionEnabled(opt, "analytic"))
		{
			std::cout << "\n=== Section 1: Analytic SDF Validation (OE3) ===\n";
			std::vector<Json> rows;
			struct AnalyticCase
			{
				std::string name;
				const renderer::Model* model;
				bool isCube;
				double maxSagitta;
			};
			const std::vector<AnalyticCase> cases = {
				{"control_cube", &cubeModel, true, 0.0},
				{"control_sphere_s3", &sphereS3Model, false, sphereS3.maxSagitta},
				{"control_sphere_s4", &sphereS4Model, false, sphereS4.maxSagitta}
			};
			for (const auto& c : cases)
			{
				for (int res : resolutions)
				{
					const float worldSize = 2.0f;
					const glm::vec3 offset(0.0f);
					const double voxelSize = static_cast<double>(worldSize) / res;
					const auto analytic = c.isCube
						? evaluateAnalyticCube(res, worldSize, offset, glm::vec3(kControlHalfExtent))
						: evaluateAnalyticSphere(res, worldSize, offset, kControlRadius);

					for (auto fmt : {renderer::SdfFormat::R32F, renderer::SdfFormat::R16F})
					{
						renderer::SdfGenerationParams p{};
						p.method = renderer::SdfMethod::ExactBaseline;
						p.format = fmt;
						p.resolution = res;
						p.worldSize = worldSize;
						p.worldOffset = offset;
						p.modelTransform = glm::mat4(1.0f);
						p.unsignedDistance = false;

						renderer::Texture3D tex;
						const auto timed = runTimedGeneration(generator, *c.model, p, tex, opt.runs);
						const auto values = readTexture3DFloats(tex);
						const auto err = computeDetailedError(values, analytic, voxelSize);

						Json row = {
							{"model", c.name},
							{"triangles", c.model->getTriangleCount()},
							{"resolution", res},
							{"world_size_m", worldSize},
							{"voxel_size_m", voxelSize},
							{"format", formatName(fmt)},
							{"theoretical_max_sagitta_m", c.maxSagitta},
							{"total_median_ms", timed.total.median},
							{"mae_m", err.mae},
							{"rmse_m", err.rmse},
							{"max_error_m", err.maxError},
							{"mae_voxels", err.mae / voxelSize},
							{"rmse_voxels", err.rmse / voxelSize},
							{"max_error_voxels", err.maxError / voxelSize},
							{"sign_match_pct", err.signMatchPct},
							{"sign_mismatch_count", err.signMismatchCount},
							{"nonfinite_voxels", err.nonfiniteVoxels}
						};
						rows.push_back(row);
						std::cout << "  " << c.name << " " << res << "^3 " << formatName(fmt)
							<< " | MAE=" << std::scientific << std::setprecision(3) << err.mae
							<< " m, max=" << err.maxError << " m, sign=" << std::fixed << std::setprecision(4)
							<< err.signMatchPct << "%\n";
					}
				}
			}
			summary["analytic"] = rows;
			writeJsonFile(opt.outputDir / "analytic.json", rows);
			writeCsvFile(opt.outputDir / "analytic.csv", {
				"model", "triangles", "resolution", "world_size_m", "voxel_size_m", "format",
				"theoretical_max_sagitta_m", "total_median_ms", "mae_m", "rmse_m", "max_error_m",
				"mae_voxels", "rmse_voxels", "max_error_voxels", "sign_match_pct",
				"sign_mismatch_count", "nonfinite_voxels"
			}, rows);
			checkGl("analytic");
		}

		// -----------------------------------------------------------------
		// 2. Full Static SDF Generation Matrix (H1, H2, OE6)
		// -----------------------------------------------------------------
		if (sectionEnabled(opt, "matrix"))
		{
			std::cout << "\n=== Section 2: Full Static SDF Matrix (H1, H2) ===\n";
			struct ModelSpec
			{
				std::string id;
				const renderer::Model* model;
				float worldSize;
				glm::vec3 worldOffset;
				bool useAutoFit;
				bool unsignedDistance;
				bool exportMidSlice128;
			};
			const std::vector<ModelSpec> specs = {
				{"control_cube", &cubeModel, 2.0f, glm::vec3(0.0f), false, false, true},
				{"control_sphere", &sphereS4Model, 2.0f, glm::vec3(0.0f), false, false, true},
				{"suzanne_4m", &suzanneModel, 4.0f, glm::vec3(0.0f, 2.0f, -1.0f), true, false, true},
				{"sponza_unsigned", &sponzaModel, 30.0f, glm::vec3(0.0f, 5.2f, 0.0f), true, true, true},
				{"sponza_signed", &sponzaModel, 30.0f, glm::vec3(0.0f, 5.2f, 0.0f), true, false, true}
			};

			std::vector<Json> jsonRows;
			std::vector<Json> csvRows;
			Json sliceMeta = Json::array();

			for (const auto& spec : specs)
			{
				const glm::mat4 transform = spec.useAutoFit
					? spec.model->computeFitTransform(spec.worldSize, spec.worldOffset, 0.15f)
					: glm::mat4(1.0f);

				// Measure CPU preprocessing + GPU SSBO upload time once per model.
				const auto tCpu0 = std::chrono::steady_clock::now();
				const auto gpuTris = spec.model->buildGpuTriangles(transform);
				const auto tCpu1 = std::chrono::steady_clock::now();
				const double cpuPackMs = std::chrono::duration<double, std::milli>(tCpu1 - tCpu0).count();

				std::cout << "\n--- Model: " << spec.id << " (" << gpuTris.size() << " tris, W="
					<< spec.worldSize << " m, " << (spec.unsignedDistance ? "unsigned" : "signed")
					<< ", CPU pack=" << std::fixed << std::setprecision(2) << cpuPackMs << " ms) ---\n";

				// Calibrate ExactBaseline GPU time starting from 16^3 on Sponza to avoid GPU watchdog resets.
				double lastExactRes = 0.0;
				double lastExactMs = 0.0;
				std::vector<int> modelResolutions = resolutions;
				if (spec.model->getTriangleCount() > 100000)
				{
					modelResolutions.insert(modelResolutions.begin(), 16);
				}

				for (int res : modelResolutions)
				{
					const double voxelSize = static_cast<double>(spec.worldSize) / res;
					const bool isCalibrationOnly = (res == 16);

					// Determine whether single-dispatch ExactBaseline is safe.
					double estExactMs = 0.0;
					if (lastExactRes > 0.0)
					{
						const double ratio = static_cast<double>(res) / lastExactRes;
						estExactMs = lastExactMs * ratio * ratio * ratio;
					}
					const bool canRunSingleExact = (lastExactRes == 0.0) || (estExactMs <= opt.maxSingleExactMs);

					std::vector<float> refData;
					bool hasRef = false;
					std::string refSource = "none";
					double exactRefTotalMs = -1.0;

					// Build ExactBaseline R32F reference (single dispatch if safe, else chunked if inside budget).
					if (canRunSingleExact)
					{
						renderer::SdfGenerationParams p{};
						p.method = renderer::SdfMethod::ExactBaseline;
						p.jfaVariant = renderer::JfaVariant::Standard;
						p.format = renderer::SdfFormat::R32F;
						p.resolution = res;
						p.worldSize = spec.worldSize;
						p.worldOffset = spec.worldOffset;
						p.modelTransform = transform;
						p.unsignedDistance = spec.unsignedDistance;

						renderer::Texture3D refTex;
						const auto timed = runTimedGeneration(generator, *spec.model, p, refTex, opt.runs);
						refData = readTexture3DFloats(refTex);
						hasRef = true;
						refSource = "single_dispatch";
						exactRefTotalMs = timed.total.median;
						lastExactRes = static_cast<double>(res);
						lastExactMs = timed.total.median;

						const auto vram = computeVramBreakdown(
							p.method, res, p.format, gpuTris.size(), spec.unsignedDistance, false, false, &timed.lastStats);

						Json fullRow = {
							{"model", spec.id},
							{"triangles", gpuTris.size()},
							{"unsigned_distance", spec.unsignedDistance},
							{"resolution", res},
							{"world_size_m", spec.worldSize},
							{"voxel_size_m", voxelSize},
							{"method", "ExactBaseline"},
							{"variant", "N/A"},
							{"format", "GL_R32F"},
							{"cpu_pack_ms", cpuPackMs},
							{"exact_dispatch_mode", "single_dispatch"},
							{"timing", {
								{"total", statJson(timed.total)},
								{"seed", statJson(timed.seed)},
								{"flood", statJson(timed.flood)},
								{"finalize", statJson(timed.finalize)}
							}},
							{"speedup_vs_exact", 1.0},
							{"vram", vramJson(vram)},
							{"has_reference", true},
							{"reference_source", refSource},
							{"error_vs_ref", nullptr},
							{"quant_vs_r32f", nullptr}
						};
						jsonRows.push_back(fullRow);
						csvRows.push_back({
							{"model", spec.id}, {"triangles", gpuTris.size()}, {"unsigned", spec.unsignedDistance},
							{"resolution", res}, {"world_size_m", spec.worldSize}, {"voxel_size_m", voxelSize},
							{"method", "ExactBaseline"}, {"variant", "N/A"}, {"format", "GL_R32F"},
							{"runs", timed.total.count}, {"total_median_ms", timed.total.median},
							{"total_mean_ms", timed.total.mean}, {"total_std_ms", timed.total.stddev},
							{"seed_median_ms", timed.seed.median}, {"flood_median_ms", timed.flood.median},
							{"finalize_median_ms", timed.finalize.median}, {"speedup_vs_exact", 1.0},
							{"static_vram_mib", vram.outputTexMib}, {"reported_temp_vram_mib", vram.reportedTempMib},
							{"active_temp_vram_mib", vram.activeTempMib}, {"reference_source", refSource},
							{"mae_m", 0.0}, {"rmse_m", 0.0}, {"max_error_m", 0.0}, {"p99_error_m", 0.0},
							{"mae_voxels", 0.0}, {"rmse_voxels", 0.0}, {"max_error_voxels", 0.0},
							{"sign_match_pct", 100.0}, {"band_mae_voxels", 0.0}, {"band_sign_match_pct", 100.0},
							{"quant_mae_m", 0.0}, {"quant_max_m", 0.0}
						});

						std::cout << "  [" << res << "^3] ExactBaseline R32F: " << std::fixed << std::setprecision(3)
							<< timed.total.median << " ms (std " << timed.total.stddev << ", n=" << timed.total.count << ")\n";

						// ExactBaseline R16F quantization check.
						if (!isCalibrationOnly)
						{
							p.format = renderer::SdfFormat::R16F;
							renderer::Texture3D r16Tex;
							const auto timed16 = runTimedGeneration(generator, *spec.model, p, r16Tex, opt.runs);
							const auto r16Data = readTexture3DFloats(r16Tex);
							const auto qErr = computeDetailedError(r16Data, refData, voxelSize);
							const auto vram16 = computeVramBreakdown(
								p.method, res, p.format, gpuTris.size(), spec.unsignedDistance, false, false, &timed16.lastStats);
							const double sp16 = exactRefTotalMs / std::max(1e-6, timed16.total.median);

							jsonRows.push_back({
								{"model", spec.id}, {"triangles", gpuTris.size()}, {"unsigned_distance", spec.unsignedDistance},
								{"resolution", res}, {"world_size_m", spec.worldSize}, {"voxel_size_m", voxelSize},
								{"method", "ExactBaseline"}, {"variant", "N/A"}, {"format", "GL_R16F"},
								{"cpu_pack_ms", cpuPackMs}, {"exact_dispatch_mode", "single_dispatch"},
								{"timing", {
									{"total", statJson(timed16.total)},
									{"seed", statJson(timed16.seed)},
									{"flood", statJson(timed16.flood)},
									{"finalize", statJson(timed16.finalize)}
								}},
								{"speedup_vs_exact", sp16},
								{"vram", vramJson(vram16)},
								{"has_reference", true}, {"reference_source", refSource},
								{"error_vs_ref", errorMetricsJson(qErr)},
								{"quant_vs_r32f", errorMetricsJson(qErr)}
							});
							csvRows.push_back({
								{"model", spec.id}, {"triangles", gpuTris.size()}, {"unsigned", spec.unsignedDistance},
								{"resolution", res}, {"world_size_m", spec.worldSize}, {"voxel_size_m", voxelSize},
								{"method", "ExactBaseline"}, {"variant", "N/A"}, {"format", "GL_R16F"},
								{"runs", timed16.total.count}, {"total_median_ms", timed16.total.median},
								{"total_mean_ms", timed16.total.mean}, {"total_std_ms", timed16.total.stddev},
								{"seed_median_ms", timed16.seed.median}, {"flood_median_ms", timed16.flood.median},
								{"finalize_median_ms", timed16.finalize.median}, {"speedup_vs_exact", sp16},
								{"static_vram_mib", vram16.outputTexMib}, {"reported_temp_vram_mib", vram16.reportedTempMib},
								{"active_temp_vram_mib", vram16.activeTempMib}, {"reference_source", refSource},
								{"mae_m", qErr.mae}, {"rmse_m", qErr.rmse}, {"max_error_m", qErr.maxError}, {"p99_error_m", qErr.p99Error},
								{"mae_voxels", qErr.mae / voxelSize}, {"rmse_voxels", qErr.rmse / voxelSize},
								{"max_error_voxels", qErr.maxError / voxelSize}, {"sign_match_pct", qErr.signMatchPct},
								{"band_mae_voxels", qErr.bandMae / voxelSize}, {"band_sign_match_pct", qErr.bandSignMatchPct},
								{"quant_mae_m", qErr.mae}, {"quant_max_m", qErr.maxError}
							});
						}
					}
					else if (!isCalibrationOnly && estExactMs <= opt.maxChunkedRefSec * 1000.0)
					{
						// Choose slab depth targeting roughly 150 ms per GPU submission.
						const double msPerSlice = estExactMs / static_cast<double>(res);
						int slab = std::max(4, static_cast<int>(std::floor(150.0 / std::max(1e-3, msPerSlice))));
						slab = std::min(res, std::max(4, (slab / 4) * 4));
						std::cout << "  [" << res << "^3] ExactBaseline single dispatch skipped (est "
							<< std::fixed << std::setprecision(1) << estExactMs
							<< " ms > guard); building chunked reference (slab=" << slab << ")..." << std::flush;
						renderer::Texture3D refTex;
						const double chunkMs = chunkedRef.build(
							gpuTris, res, spec.worldSize, spec.worldOffset, spec.unsignedDistance, slab, refTex);
						refData = readTexture3DFloats(refTex);
						hasRef = true;
						refSource = "chunked_z_slab";
						exactRefTotalMs = chunkMs;
						lastExactRes = static_cast<double>(res);
						lastExactMs = chunkMs;
						std::cout << " done (" << chunkMs << " ms GPU sum)\n";

						const auto vram = computeVramBreakdown(
							renderer::SdfMethod::ExactBaseline, res, renderer::SdfFormat::R32F,
							gpuTris.size(), spec.unsignedDistance, false, false, nullptr);
						jsonRows.push_back({
							{"model", spec.id}, {"triangles", gpuTris.size()}, {"unsigned_distance", spec.unsignedDistance},
							{"resolution", res}, {"world_size_m", spec.worldSize}, {"voxel_size_m", voxelSize},
							{"method", "ExactBaseline"}, {"variant", "N/A"}, {"format", "GL_R32F"},
							{"cpu_pack_ms", cpuPackMs}, {"exact_dispatch_mode", "chunked_z_slab"},
							{"slab_depth", slab},
							{"timing", {
								{"total", statJson(summarize({chunkMs}))},
								{"seed", statJson(summarize({chunkMs}))},
								{"flood", statJson(summarize({0.0}))},
								{"finalize", statJson(summarize({0.0}))}
							}},
							{"speedup_vs_exact", 1.0}, {"vram", vramJson(vram)},
							{"has_reference", true}, {"reference_source", refSource},
							{"error_vs_ref", nullptr}, {"quant_vs_r32f", nullptr}
						});
						csvRows.push_back({
							{"model", spec.id}, {"triangles", gpuTris.size()}, {"unsigned", spec.unsignedDistance},
							{"resolution", res}, {"world_size_m", spec.worldSize}, {"voxel_size_m", voxelSize},
							{"method", "ExactBaseline"}, {"variant", "N/A"}, {"format", "GL_R32F"},
							{"runs", 1}, {"total_median_ms", chunkMs}, {"total_mean_ms", chunkMs}, {"total_std_ms", 0.0},
							{"seed_median_ms", chunkMs}, {"flood_median_ms", 0.0}, {"finalize_median_ms", 0.0},
							{"speedup_vs_exact", 1.0}, {"static_vram_mib", vram.outputTexMib},
							{"reported_temp_vram_mib", vram.reportedTempMib}, {"active_temp_vram_mib", vram.activeTempMib},
							{"reference_source", refSource},
							{"mae_m", 0.0}, {"rmse_m", 0.0}, {"max_error_m", 0.0}, {"p99_error_m", 0.0},
							{"mae_voxels", 0.0}, {"rmse_voxels", 0.0}, {"max_error_voxels", 0.0},
							{"sign_match_pct", 100.0}, {"band_mae_voxels", 0.0}, {"band_sign_match_pct", 100.0},
							{"quant_mae_m", 0.0}, {"quant_max_m", 0.0}
						});
					}
					else if (!isCalibrationOnly)
					{
						std::cout << "  [" << res << "^3] ExactBaseline skipped (est "
							<< std::fixed << std::setprecision(1) << (estExactMs / 1000.0)
							<< " s > budget " << opt.maxChunkedRefSec << " s)\n";
					}

					if (isCalibrationOnly)
					{
						continue;
					}

					const bool exportSliceNow = spec.exportMidSlice128
						&& (res == 128 || (spec.id.rfind("sponza", 0) == 0 && res == 64));
					if (exportSliceNow && hasRef)
					{
						const int axis = (spec.id == "suzanne_4m" || spec.id.rfind("sponza", 0) == 0) ? 1 : 2;
						const std::string fname = spec.id + "_" + std::to_string(res) + "_ref.bin";
						saveFloatSliceBin(sliceDir / fname, refData, res, axis, res / 2);
						sliceMeta.push_back({
							{"model", spec.id}, {"resolution", res}, {"world_size_m", spec.worldSize},
							{"method", "ExactBaseline"}, {"axis", axis}, {"slice_index", res / 2},
							{"unsigned", spec.unsignedDistance}, {"file", fname}
						});
					}

					// Evaluate JfaVoxelShell and JfaGBufferSplat across variants and formats.
					const std::array<renderer::SdfMethod, 2> methods = {
						renderer::SdfMethod::JfaVoxelShell,
						renderer::SdfMethod::JfaGBufferSplat
					};
					const std::array<renderer::JfaVariant, 3> variants = {
						renderer::JfaVariant::Standard,
						renderer::JfaVariant::JfaPlus1,
						renderer::JfaVariant::OnePlusJfa
					};

					for (auto method : methods)
					{
						for (auto variant : variants)
						{
							std::vector<float> r32Data;
							for (auto fmt : {renderer::SdfFormat::R32F, renderer::SdfFormat::R16F})
							{
								renderer::SdfGenerationParams p{};
								p.method = method;
								p.jfaVariant = variant;
								p.format = fmt;
								p.resolution = res;
								p.worldSize = spec.worldSize;
								p.worldOffset = spec.worldOffset;
								p.modelTransform = transform;
								p.unsignedDistance = spec.unsignedDistance;

								renderer::Texture3D outTex;
								const auto timed = runTimedGeneration(generator, *spec.model, p, outTex, opt.runs);
								const auto data = readTexture3DFloats(outTex);

								if (fmt == renderer::SdfFormat::R32F)
								{
									r32Data = data;
									if (exportSliceNow && variant == renderer::JfaVariant::JfaPlus1)
									{
										const int axis = (spec.id == "suzanne_4m" || spec.id.rfind("sponza", 0) == 0) ? 1 : 2;
										const std::string fname = spec.id + "_" + std::to_string(res) + "_" + methodName(method) + ".bin";
										saveFloatSliceBin(sliceDir / fname, data, res, axis, res / 2);
										sliceMeta.push_back({
											{"model", spec.id}, {"resolution", res}, {"world_size_m", spec.worldSize},
											{"method", methodName(method)}, {"axis", axis}, {"slice_index", res / 2},
											{"unsigned", spec.unsignedDistance}, {"file", fname}
										});
									}
								}

								std::optional<DetailedError> errRef;
								if (hasRef)
								{
									errRef = computeDetailedError(data, refData, voxelSize);
								}
								std::optional<DetailedError> errQuant;
								if (fmt == renderer::SdfFormat::R16F && !r32Data.empty())
								{
									errQuant = computeDetailedError(data, r32Data, voxelSize);
								}

								const auto vram = computeVramBreakdown(
									method, res, fmt, gpuTris.size(), spec.unsignedDistance, false, false, &timed.lastStats);
								const Json speedup = (exactRefTotalMs > 0.0)
									? Json(exactRefTotalMs / std::max(1e-6, timed.total.median))
									: Json(nullptr);

								jsonRows.push_back({
									{"model", spec.id}, {"triangles", gpuTris.size()}, {"unsigned_distance", spec.unsignedDistance},
									{"resolution", res}, {"world_size_m", spec.worldSize}, {"voxel_size_m", voxelSize},
									{"method", methodName(method)}, {"variant", variantName(variant)}, {"format", formatName(fmt)},
									{"cpu_pack_ms", cpuPackMs}, {"exact_dispatch_mode", "n/a"},
									{"timing", {
										{"total", statJson(timed.total)},
										{"seed", statJson(timed.seed)},
										{"flood", statJson(timed.flood)},
										{"finalize", statJson(timed.finalize)}
									}},
									{"speedup_vs_exact", speedup},
									{"vram", vramJson(vram)},
									{"has_reference", hasRef}, {"reference_source", refSource},
									{"error_vs_ref", errRef ? errorMetricsJson(*errRef) : Json(nullptr)},
									{"quant_vs_r32f", errQuant ? errorMetricsJson(*errQuant) : Json(nullptr)}
								});

								csvRows.push_back({
									{"model", spec.id}, {"triangles", gpuTris.size()}, {"unsigned", spec.unsignedDistance},
									{"resolution", res}, {"world_size_m", spec.worldSize}, {"voxel_size_m", voxelSize},
									{"method", methodName(method)}, {"variant", variantName(variant)}, {"format", formatName(fmt)},
									{"runs", timed.total.count}, {"total_median_ms", timed.total.median},
									{"total_mean_ms", timed.total.mean}, {"total_std_ms", timed.total.stddev},
									{"seed_median_ms", timed.seed.median}, {"flood_median_ms", timed.flood.median},
									{"finalize_median_ms", timed.finalize.median}, {"speedup_vs_exact", speedup},
									{"static_vram_mib", vram.outputTexMib}, {"reported_temp_vram_mib", vram.reportedTempMib},
									{"active_temp_vram_mib", vram.activeTempMib}, {"reference_source", refSource},
									{"mae_m", errRef ? Json(errRef->mae) : Json(nullptr)},
									{"rmse_m", errRef ? Json(errRef->rmse) : Json(nullptr)},
									{"max_error_m", errRef ? Json(errRef->maxError) : Json(nullptr)},
									{"p99_error_m", errRef ? Json(errRef->p99Error) : Json(nullptr)},
									{"mae_voxels", errRef ? Json(errRef->mae / voxelSize) : Json(nullptr)},
									{"rmse_voxels", errRef ? Json(errRef->rmse / voxelSize) : Json(nullptr)},
									{"max_error_voxels", errRef ? Json(errRef->maxError / voxelSize) : Json(nullptr)},
									{"sign_match_pct", errRef ? Json(errRef->signMatchPct) : Json(nullptr)},
									{"band_mae_voxels", errRef ? Json(errRef->bandMae / voxelSize) : Json(nullptr)},
									{"band_sign_match_pct", errRef ? Json(errRef->bandSignMatchPct) : Json(nullptr)},
									{"quant_mae_m", errQuant ? Json(errQuant->mae) : Json(0.0)},
									{"quant_max_m", errQuant ? Json(errQuant->maxError) : Json(0.0)}
								});

								if (fmt == renderer::SdfFormat::R32F && variant == renderer::JfaVariant::JfaPlus1)
								{
									std::cout << "  [" << res << "^3] " << methodName(method) << " JFA+1 R32F: "
										<< std::fixed << std::setprecision(3) << timed.total.median
										<< " ms (seed=" << timed.seed.median << ", flood=" << timed.flood.median
										<< ", fin=" << timed.finalize.median << ")";
									if (errRef)
									{
										std::cout << " | MAE=" << std::setprecision(4) << (errRef->mae * 1000.0)
											<< " mm (" << (errRef->mae / voxelSize) << " vx), sign="
											<< std::setprecision(3) << errRef->signMatchPct << "%";
									}
									std::cout << '\n';
								}
							}
						}
					}
					checkGl("matrix " + spec.id + " " + std::to_string(res));
				}
			}

			// Add Suzanne W=2.0 m sanity check at 128^3 for direct comparison with unit-scale setups.
			if (!opt.quick)
			{
				const float w = 2.0f;
				const int res = 128;
				const glm::mat4 tr = suzanneModel.computeFitTransform(w, glm::vec3(0.0f), 0.15f);
				renderer::SdfGenerationParams p{};
				p.resolution = res;
				p.worldSize = w;
				p.worldOffset = glm::vec3(0.0f);
				p.modelTransform = tr;
				p.format = renderer::SdfFormat::R32F;
				p.method = renderer::SdfMethod::ExactBaseline;
				renderer::Texture3D refTex;
				generator.generate(suzanneModel, p, refTex);
				const auto refData = readTexture3DFloats(refTex);

				Json scaleCheck = Json::array();
				for (auto m : {renderer::SdfMethod::JfaVoxelShell, renderer::SdfMethod::JfaGBufferSplat})
				{
					p.method = m;
					p.jfaVariant = renderer::JfaVariant::JfaPlus1;
					renderer::Texture3D t;
					const auto timed = runTimedGeneration(generator, suzanneModel, p, t, opt.runs);
					const auto e = computeDetailedError(readTexture3DFloats(t), refData, w / double(res));
					scaleCheck.push_back({
						{"model", "suzanne_2m"}, {"resolution", res}, {"world_size_m", w},
						{"method", methodName(m)}, {"variant", "JFA+1"}, {"total_median_ms", timed.total.median},
						{"error_vs_ref", errorMetricsJson(e)}
					});
				}
				summary["suzanne_2m_check"] = scaleCheck;
				writeJsonFile(opt.outputDir / "suzanne_2m_check.json", scaleCheck);
			}

			summary["matrix"] = jsonRows;
			summary["slices"] = sliceMeta;
			writeJsonFile(opt.outputDir / "matrix.json", jsonRows);
			writeJsonFile(sliceDir / "slices_meta.json", sliceMeta);
			writeCsvFile(opt.outputDir / "matrix.csv", {
				"model", "triangles", "unsigned", "resolution", "world_size_m", "voxel_size_m",
				"method", "variant", "format", "runs", "total_median_ms", "total_mean_ms", "total_std_ms",
				"seed_median_ms", "flood_median_ms", "finalize_median_ms", "speedup_vs_exact",
				"static_vram_mib", "reported_temp_vram_mib", "active_temp_vram_mib", "reference_source",
				"mae_m", "rmse_m", "max_error_m", "p99_error_m", "mae_voxels", "rmse_voxels",
				"max_error_voxels", "sign_match_pct", "band_mae_voxels", "band_sign_match_pct",
				"quant_mae_m", "quant_max_m"
			}, csvRows);
		}

		// -----------------------------------------------------------------
		// 3. Triangle-Count Scaling Sweep at fixed resolution (H1)
		// -----------------------------------------------------------------
		if (sectionEnabled(opt, "scaling"))
		{
			const int res = opt.quick ? 64 : 128;
			std::cout << "\n=== Section 3: Triangle-Count Scaling at " << res << "^3 (H1) ===\n";

			std::vector<std::unique_ptr<renderer::Model>> ownedModels;
			struct ScaleItem
			{
				std::string label;
				std::string category;
				const renderer::Model* model;
				float worldSize;
				glm::vec3 offset;
				bool autoFit;
				bool unsignedDist;
			};
			std::vector<ScaleItem> items;
			items.push_back({"cube_12", "synthetic", &cubeModel, 2.0f, glm::vec3(0.0f), false, false});

			const int maxSubdiv = opt.quick ? 4 : 6;
			for (int s = 0; s <= maxSubdiv; ++s)
			{
				const std::string name = "icosphere_s" + std::to_string(s);
				const auto info = createIcosphereGltf(synthDir, name, kControlRadius, s);
				auto m = std::make_unique<renderer::Model>();
				require(m->loadGLTF(info.path.string()), "Failed to load " + name);
				const renderer::Model* ptr = m.get();
				ownedModels.push_back(std::move(m));
				items.push_back({name, "synthetic", ptr, 2.0f, glm::vec3(0.0f), false, false});
			}
			items.push_back({"suzanne", "real_mesh", &suzanneModel, 4.0f, glm::vec3(0.0f, 2.0f, -1.0f), true, false});
			items.push_back({"sponza_unsigned", "real_mesh", &sponzaModel, 30.0f, glm::vec3(0.0f, 5.2f, 0.0f), true, true});
			items.push_back({"sponza_signed", "real_mesh", &sponzaModel, 30.0f, glm::vec3(0.0f, 5.2f, 0.0f), true, false});

			std::sort(items.begin(), items.end(), [](const ScaleItem& a, const ScaleItem& b) {
				if (a.model->getTriangleCount() != b.model->getTriangleCount())
					return a.model->getTriangleCount() < b.model->getTriangleCount();
				return a.label < b.label;
			});

			double lastSignedTris = 0.0;
			double lastSignedMs = 0.0;
			std::vector<Json> rows;

			for (const auto& it : items)
			{
				const size_t tris = it.model->getTriangleCount();
				const glm::mat4 tr = it.autoFit
					? it.model->computeFitTransform(it.worldSize, it.offset, 0.15f)
					: glm::mat4(1.0f);

				Json row = {
					{"label", it.label},
					{"category", it.category},
					{"triangles", tris},
					{"resolution", res},
					{"unsigned", it.unsignedDist}
				};

				// Predict ExactBaseline runtime linearly from last measured signed mesh.
				double estExactMs = 0.0;
				if (lastSignedTris > 0.0)
				{
					estExactMs = lastSignedMs * (static_cast<double>(tris) / lastSignedTris);
					if (it.unsignedDist) estExactMs *= 0.6;
				}

				if (lastSignedTris == 0.0 || estExactMs <= opt.maxSingleExactMs)
				{
					renderer::SdfGenerationParams p{};
					p.method = renderer::SdfMethod::ExactBaseline;
					p.format = renderer::SdfFormat::R32F;
					p.resolution = res;
					p.worldSize = it.worldSize;
					p.worldOffset = it.offset;
					p.modelTransform = tr;
					p.unsignedDistance = it.unsignedDist;
					renderer::Texture3D tex;
					const auto timed = runTimedGeneration(generator, *it.model, p, tex, opt.runs);
					row["exact_total_ms"] = timed.total.median;
					row["exact_mode"] = "single_dispatch";
					if (!it.unsignedDist && tris >= 320)
					{
						lastSignedTris = static_cast<double>(tris);
						lastSignedMs = timed.total.median;
					}
				}
				else if (estExactMs <= opt.maxChunkedRefSec * 1000.0)
				{
					const double msPerSlice = estExactMs / static_cast<double>(res);
					int slab = std::max(4, static_cast<int>(std::floor(150.0 / std::max(1e-3, msPerSlice))));
					slab = std::min(res, std::max(4, (slab / 4) * 4));
					renderer::Texture3D tex;
					const double chunkMs = chunkedRef.build(
						it.model->buildGpuTriangles(tr), res, it.worldSize, it.offset, it.unsignedDist, slab, tex);
					row["exact_total_ms"] = chunkMs;
					row["exact_mode"] = "chunked_z_slab";
					if (!it.unsignedDist)
					{
						lastSignedTris = static_cast<double>(tris);
						lastSignedMs = chunkMs;
					}
				}
				else
				{
					row["exact_total_ms"] = nullptr;
					row["exact_mode"] = "skipped_budget";
					row["exact_estimated_ms"] = estExactMs;
				}

				for (auto m : {renderer::SdfMethod::JfaVoxelShell, renderer::SdfMethod::JfaGBufferSplat})
				{
					renderer::SdfGenerationParams p{};
					p.method = m;
					p.jfaVariant = renderer::JfaVariant::JfaPlus1;
					p.format = renderer::SdfFormat::R32F;
					p.resolution = res;
					p.worldSize = it.worldSize;
					p.worldOffset = it.offset;
					p.modelTransform = tr;
					p.unsignedDistance = it.unsignedDist;
					renderer::Texture3D tex;
					const auto timed = runTimedGeneration(generator, *it.model, p, tex, opt.runs);
					const std::string prefix = (m == renderer::SdfMethod::JfaVoxelShell) ? "shell_" : "gbuf_";
					row[prefix + "seed_ms"] = timed.seed.median;
					row[prefix + "flood_ms"] = timed.flood.median;
					row[prefix + "finalize_ms"] = timed.finalize.median;
					row[prefix + "total_ms"] = timed.total.median;
				}

				rows.push_back(row);
				std::cout << "  " << std::setw(16) << std::left << it.label
					<< " tris=" << std::setw(7) << std::right << tris
					<< " | exact=" << (row["exact_total_ms"].is_null() ? "skip" : std::to_string(row["exact_total_ms"].get<double>()))
					<< " ms | shell=" << std::fixed << std::setprecision(3) << row["shell_total_ms"].get<double>()
					<< " ms (flood=" << row["shell_flood_ms"].get<double>()
					<< ") | gbuf=" << row["gbuf_total_ms"].get<double>() << " ms\n";
			}

			summary["scaling"] = rows;
			writeJsonFile(opt.outputDir / "scaling.json", rows);
			writeCsvFile(opt.outputDir / "scaling.csv", {
				"label", "category", "triangles", "resolution", "unsigned",
				"exact_total_ms", "exact_mode", "shell_seed_ms", "shell_flood_ms",
				"shell_finalize_ms", "shell_total_ms", "gbuf_seed_ms", "gbuf_flood_ms",
				"gbuf_finalize_ms", "gbuf_total_ms"
			}, rows);
			checkGl("scaling");
		}

		// -----------------------------------------------------------------
		// 4. Camera G-Buffer Capture & Temporal Seed Accumulation (OE4, OE6)
		// -----------------------------------------------------------------
		if (sectionEnabled(opt, "camera"))
		{
			std::cout << "\n=== Section 4: Multi-View Camera G-Buffer Accumulation ===\n";
			const std::vector<int> camRes = opt.quick ? std::vector<int>{64} : std::vector<int>{64, 128};
			const float worldSize = 2.0f;
			const glm::vec3 offset(0.0f);
			const glm::mat4 tr = suzanneModel.computeFitTransform(worldSize, offset, 0.15f);
			const glm::mat4 proj = glm::perspective(glm::radians(45.0f), 1.0f, 0.1f, 50.0f);

			struct ViewDef { std::string name; glm::vec3 eye; glm::vec3 up; };
			const std::vector<ViewDef> views = {
				{"front_+Z", {0.0f, 0.0f, 3.0f}, {0.0f, 1.0f, 0.0f}},
				{"back_-Z", {0.0f, 0.0f, -3.0f}, {0.0f, 1.0f, 0.0f}},
				{"right_+X", {3.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
				{"left_-X", {-3.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
				{"top_+Y", {0.0f, 3.0f, 0.0f}, {0.0f, 0.0f, -1.0f}},
				{"bottom_-Y", {0.0f, -3.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
				{"diag_+++", {2.0f, 1.7f, 2.0f}, {0.0f, 1.0f, 0.0f}},
				{"diag_-++", {-2.0f, 1.7f, 2.0f}, {0.0f, 1.0f, 0.0f}},
				{"diag_++-", {2.0f, 1.7f, -2.0f}, {0.0f, 1.0f, 0.0f}},
				{"diag_-+-", {-2.0f, 1.7f, -2.0f}, {0.0f, 1.0f, 0.0f}},
				{"diag_+-+", {2.0f, -1.7f, 2.0f}, {0.0f, 1.0f, 0.0f}},
				{"diag_--+", {-2.0f, -1.7f, 2.0f}, {0.0f, 1.0f, 0.0f}}
			};

			std::vector<Json> rows;
			for (int res : camRes)
			{
				const double voxelSize = static_cast<double>(worldSize) / res;
				renderer::SdfGenerationParams refParams{};
				refParams.method = renderer::SdfMethod::ExactBaseline;
				refParams.format = renderer::SdfFormat::R32F;
				refParams.resolution = res;
				refParams.worldSize = worldSize;
				refParams.worldOffset = offset;
				refParams.modelTransform = tr;
				renderer::Texture3D refTex;
				generator.generate(suzanneModel, refParams, refTex);
				const auto refData = readTexture3DFloats(refTex);

				for (float slabHalf : {0.0f, 0.9f})
				{
					const std::string mode = (slabHalf > 0.0f) ? "thin_slab_0_9vx" : "normal_signed";
					generator.clearPersistentSeeds();
					renderer::Texture3D camTex;
					for (size_t i = 0; i < views.size(); ++i)
					{
						renderer::SdfGenerationParams p{};
						p.method = renderer::SdfMethod::JfaCameraGBuffer;
						p.jfaVariant = renderer::JfaVariant::JfaPlus1;
						p.format = renderer::SdfFormat::R32F;
						p.resolution = res;
						p.worldSize = worldSize;
						p.worldOffset = offset;
						p.modelTransform = tr;
						p.cameraViewportWidth = 512;
						p.cameraViewportHeight = 512;
						p.accumulateSeeds = true;
						p.resetAccumulatedSeeds = (i == 0);
						p.shellHalfThicknessVoxels = slabHalf;
						p.cameraViewProj = proj * glm::lookAt(views[i].eye, glm::vec3(0.0f), views[i].up);

						const renderer::SdfStats st = generator.generate(suzanneModel, p, camTex);
						glFinish();
						const auto data = readTexture3DFloats(camTex);
						const auto err = computeDetailedError(data, refData, voxelSize);

						if (res == 128 && slabHalf == 0.0f && (i == 0 || i == 1 || i == 5 || i == 11))
						{
							const std::string fn = "suzanne_cam_128_v" + std::to_string(i + 1) + ".bin";
							saveFloatSliceBin(sliceDir / fn, data, res, 1, res / 2);
						}

						rows.push_back({
							{"resolution", res},
							{"world_size_m", worldSize},
							{"voxel_size_m", voxelSize},
							{"sign_mode", mode},
							{"shell_half_voxels", slabHalf},
							{"view_count", static_cast<int>(i + 1)},
							{"added_view", views[i].name},
							{"seed_ms", st.seedGpuMs},
							{"flood_ms", st.floodGpuMs},
							{"finalize_ms", st.finalizeGpuMs},
							{"total_ms", st.totalGpuMs},
							{"mae_m", err.mae},
							{"rmse_m", err.rmse},
							{"max_error_m", err.maxError},
							{"mae_voxels", err.mae / voxelSize},
							{"rmse_voxels", err.rmse / voxelSize},
							{"sign_match_pct", err.signMatchPct},
							{"band_2vx_mae_m", err.bandMae},
							{"band_2vx_mae_voxels", err.bandMae / voxelSize},
							{"band_2vx_sign_match_pct", err.bandSignMatchPct}
						});

						if (i == 0 || i == 1 || i == 3 || i == 5 || i == 11)
						{
							std::cout << "  [" << res << "^3 " << mode << "] views=" << std::setw(2) << (i + 1)
								<< " | MAE=" << std::fixed << std::setprecision(4) << (err.mae * 1000.0)
								<< " mm (" << (err.mae / voxelSize) << " vx), bandMAE="
								<< (err.bandMae * 1000.0) << " mm, sign=" << std::setprecision(2)
								<< err.signMatchPct << "%, gpu=" << st.totalGpuMs << " ms\n";
						}
					}
				}
				if (res == 128)
				{
					saveFloatSliceBin(sliceDir / "suzanne_cam_128_ref.bin", refData, res, 1, res / 2);
				}
			}

			summary["camera"] = rows;
			writeJsonFile(opt.outputDir / "camera.json", rows);
			writeCsvFile(opt.outputDir / "camera.csv", {
				"resolution", "world_size_m", "voxel_size_m", "sign_mode", "shell_half_voxels",
				"view_count", "added_view", "seed_ms", "flood_ms", "finalize_ms", "total_ms",
				"mae_m", "rmse_m", "max_error_m", "mae_voxels", "rmse_voxels", "sign_match_pct",
				"band_2vx_mae_m", "band_2vx_mae_voxels", "band_2vx_sign_match_pct"
			}, rows);
			checkGl("camera");
		}

		// -----------------------------------------------------------------
		// 5. Dynamic Local SDF Volume in Crytek Sponza (Scene 6)
		// -----------------------------------------------------------------
		if (sectionEnabled(opt, "dynamic"))
		{
			std::cout << "\n=== Section 5: Dynamic Local SDF in Sponza (Scene 6) ===\n";
			const auto scenes = renderer::getPredefinedScenes();
			const auto& sponzaScene = scenes[5];

			renderer::PathTracerPipeline::Config cfg{};
			cfg.renderWidth = 960;
			cfg.renderHeight = 540;
			cfg.collectGpuTimings = true;
			cfg.enableDenoising = true;
			cfg.atrousIterations = 2;
			cfg.enableBlueNoise = true;
			cfg.enableFxaa = true;

			renderer::PathTracerPipeline pipeline(cfg, SHADERS_PATH, ASSETS_PATH);
			pipeline.setScene(sponzaScene, 5);
			pipeline.generateSdf3DTexture(5);
			const renderer::Camera cam = makeSceneCamera(sponzaScene, 960, 540);

			const std::vector<int> dynResList = opt.quick
				? std::vector<int>{32, 48}
				: std::vector<int>{24, 32, 48, 64, 96, 128};

			std::vector<Json> rows;
			for (auto objMode : {renderer::PathTracerPipeline::DynamicObject::MovingMesh,
			                     renderer::PathTracerPipeline::DynamicObject::StretchingBox})
			{
				const std::string modeStr = (objMode == renderer::PathTracerPipeline::DynamicObject::MovingMesh)
					? "MovingMesh" : "StretchingBox";
				for (int dynRes : dynResList)
				{
					auto& c = pipeline.getConfig();
					c.dynamicObject = objMode;
					c.dynamicResolution = dynRes;
					c.dynamicGridSize = 3.0f;
					c.boxThicknessMm = 10.0f;
					c.pauseDynamicObject = false;
					c.useDynamicReference = false;
					c.showTexturedMeshes = true;
					pipeline.restartDynamicExperiment();

					const int warmup = 10;
					double simTime = 0.0;
					for (int f = 0; f < warmup; ++f)
					{
						pipeline.render(cam, simTime, sponzaScene, 960, 540);
						glFinish();
						SDL_PumpEvents();
						simTime += 1.0 / 60.0;
					}

					std::vector<double> clearS, splatS, resolveS, seedS, floodS, finS, buildS, traceS, renderS;
					for (int f = 0; f < opt.dynamicFrames; ++f)
					{
						pipeline.render(cam, simTime, sponzaScene, 960, 540);
						glFinish();
						SDL_PumpEvents();
						simTime += 1.0 / 60.0;
						const auto& t = pipeline.getFrameGpuTimings();
						if (t && t->hasDynamicBreakdown)
						{
							clearS.push_back(t->dynamicClearMs);
							splatS.push_back(t->dynamicSplatMs);
							resolveS.push_back(t->dynamicResolveMs);
							seedS.push_back(t->dynamicSeedMs);
							floodS.push_back(t->dynamicFloodMs);
							finS.push_back(t->dynamicFinalizeMs);
							buildS.push_back(t->sdfBuildMs);
							traceS.push_back(t->pathTraceMs);
							renderS.push_back(t->renderMs);
						}
					}

					const auto sClear = summarize(clearS);
					const auto sSplat = summarize(splatS);
					const auto sRes = summarize(resolveS);
					const auto sSeed = summarize(seedS);
					const auto sFlood = summarize(floodS);
					const auto sFin = summarize(finS);
					const auto sBuild = summarize(buildS);
					const auto sTrace = summarize(traceS);
					const auto sRender = summarize(renderS);

					const auto format = pipeline.readDynamicSdfFormat();
					const auto vram = computeVramBreakdown(
						renderer::SdfMethod::JfaCameraGBuffer, dynRes, format,
						0, false, (objMode == renderer::PathTracerPipeline::DynamicObject::MovingMesh), true);

					rows.push_back({
						{"mode", modeStr},
						{"dynamic_resolution", dynRes},
						{"format", formatName(format)},
						{"grid_size_m", 3.0},
						{"voxel_size_mm", 3000.0 / dynRes},
						{"samples", sBuild.count},
						{"clear_median_ms", sClear.median},
						{"splat_median_ms", sSplat.median},
						{"resolve_median_ms", sRes.median},
						{"seed_median_ms", sSeed.median},
						{"flood_median_ms", sFlood.median},
						{"finalize_median_ms", sFin.median},
						{"dynamic_build_median_ms", sBuild.median},
						{"dynamic_build_mean_ms", sBuild.mean},
						{"dynamic_build_std_ms", sBuild.stddev},
						{"path_trace_median_ms", sTrace.median},
						{"render_median_ms", sRender.median},
						{"total_frame_gpu_ms", sBuild.median + sRender.median},
						{"output_vram_mib", vram.outputTexMib},
						{"allocated_temp_vram_mib", vram.reportedTempMib},
						{"active_temp_vram_mib", vram.activeTempMib}
					});

					std::cout << "  " << std::setw(13) << std::left << modeStr
						<< " " << std::setw(3) << std::right << dynRes << "^3"
						<< " | build=" << std::fixed << std::setprecision(3) << sBuild.median
						<< " ms (clr=" << sClear.median << ", splt=" << sSplat.median
						<< ", rsv=" << sRes.median << ", fld=" << sFlood.median
						<< ", fin=" << sFin.median << ") | trace=" << sTrace.median
						<< " ms | render=" << sRender.median << " ms\n";
				}
			}

			summary["dynamic"] = rows;
			writeJsonFile(opt.outputDir / "dynamic.json", rows);
			writeCsvFile(opt.outputDir / "dynamic.csv", {
				"mode", "dynamic_resolution", "format", "grid_size_m", "voxel_size_mm", "samples",
				"clear_median_ms", "splat_median_ms", "resolve_median_ms", "seed_median_ms",
				"flood_median_ms", "finalize_median_ms", "dynamic_build_median_ms",
				"dynamic_build_mean_ms", "dynamic_build_std_ms", "path_trace_median_ms",
				"render_median_ms", "total_frame_gpu_ms", "output_vram_mib",
				"allocated_temp_vram_mib", "active_temp_vram_mib"
			}, rows);
			checkGl("dynamic");
		}

		// -----------------------------------------------------------------
		// 6. Interactive Viewer Frame Timings across All 6 Scenes (960x540)
		// -----------------------------------------------------------------
		if (sectionEnabled(opt, "viewer"))
		{
			std::cout << "\n=== Section 6: Viewer Frame Timings (960x540, 1 SPP + SVGF) ===\n";
			const auto scenes = renderer::getPredefinedScenes();
			renderer::PathTracerPipeline::Config cfg{};
			cfg.allowLargeExactSdf = true; // Include the 256³ Suzanne reference in this offline sweep.
			cfg.renderWidth = 960;
			cfg.renderHeight = 540;
			cfg.collectGpuTimings = true;
			cfg.enableDenoising = true;
			cfg.atrousIterations = 2;
			cfg.enableBlueNoise = true;
			cfg.enableFxaa = true;

			renderer::PathTracerPipeline pipeline(cfg, SHADERS_PATH, ASSETS_PATH);
			std::vector<Json> rows;

			auto measureViewerCase = [&](
				int sceneIdx,
				const std::string& label,
				renderer::SdfMethod method,
				int res,
				renderer::SdfFormat fmt,
				bool showTexturedMeshes,
				const std::string& screenshotName) {
				const auto& sc = scenes[static_cast<size_t>(sceneIdx)];
				pipeline.setScene(sc, sceneIdx);
				auto& c = pipeline.getConfig();
				c.sdfMethod = method;
				c.jfaVariant = renderer::JfaVariant::JfaPlus1;
				c.sdfTextureResolution = res;
				c.sdfFormat = fmt;
				c.showTexturedMeshes = showTexturedMeshes;
				c.pauseDynamicObject = false;
				if (sc.enableSdf3DTexture)
				{
					pipeline.generateSdf3DTexture(sceneIdx);
				}
				const renderer::Camera cam = makeSceneCamera(sc, 960, 540);
				double t = 0.0;
				for (int f = 0; f < 10; ++f)
				{
					pipeline.render(cam, t, sc, 960, 540);
					glFinish();
					SDL_PumpEvents();
					t += 1.0 / 60.0;
				}
				std::vector<double> renderS, traceS, buildS;
				for (int f = 0; f < opt.viewerFrames; ++f)
				{
					pipeline.render(cam, t, sc, 960, 540);
					glFinish();
					SDL_PumpEvents();
					t += 1.0 / 60.0;
					const auto& g = pipeline.getFrameGpuTimings();
					if (g)
					{
						renderS.push_back(g->renderMs);
						traceS.push_back(g->pathTraceMs);
						buildS.push_back(g->sdfBuildMs);
					}
				}
				if (!screenshotName.empty())
				{
					pipeline.saveScreenshot((imgDir / screenshotName).string());
				}
				const auto sR = summarize(renderS);
				const auto sT = summarize(traceS);
				const auto sB = summarize(buildS);
				const double fps = 1000.0 / std::max(1e-3, sR.median + sB.median);
				rows.push_back({
					{"scene_index", sceneIdx + 1},
					{"scene_name", sc.name},
					{"label", label},
					{"method", sc.enableSdf3DTexture ? methodName(method) : "AnalyticOnly"},
					{"resolution", sc.enableSdf3DTexture ? res : 0},
					{"format", formatName(fmt)},
					{"textured_meshes", showTexturedMeshes},
					{"samples", sR.count},
					{"path_trace_median_ms", sT.median},
					{"path_trace_std_ms", sT.stddev},
					{"render_median_ms", sR.median},
					{"render_std_ms", sR.stddev},
					{"dynamic_build_median_ms", sB.median},
					{"total_gpu_ms", sR.median + sB.median},
					{"equiv_gpu_fps", fps}
				});
				std::cout << "  S" << (sceneIdx + 1) << " " << std::setw(26) << std::left << label
					<< " | trace=" << std::fixed << std::setprecision(3) << sT.median
					<< " ms | render=" << sR.median << " ms | dyn=" << sB.median
					<< " ms | ~" << std::setprecision(1) << fps << " FPS\n";
			};

			// Default configuration of all 6 predefined scenes.
			for (int i = 0; i < static_cast<int>(scenes.size()); ++i)
			{
				const auto& s = scenes[static_cast<size_t>(i)];
				measureViewerCase(i, "default", s.sdfMethod, s.sdfTextureResolution, s.sdfFormat,
					s.showTexturedMeshes, "viewer_scene" + std::to_string(i + 1) + "_default.png");
			}

			// Resolution & method sweep on Scene 1 (Cornell), Scene 3 (Hybrid), Scene 6 (Sponza).
			const std::vector<int> sweepRes = opt.quick
				? std::vector<int>{64}
				: std::vector<int>{32, 64, 128, 256};
			for (int res : sweepRes)
			{
				measureViewerCase(0, "exact_" + std::to_string(res), renderer::SdfMethod::ExactBaseline, res, renderer::SdfFormat::R32F, false, "");
				measureViewerCase(0, "shell_" + std::to_string(res), renderer::SdfMethod::JfaVoxelShell, res, renderer::SdfFormat::R16F, false, "");
				measureViewerCase(2, "shell_" + std::to_string(res), renderer::SdfMethod::JfaVoxelShell, res, renderer::SdfFormat::R16F, false, "");
				if (res >= 64)
				{
					const std::string spSdf = (res == 128 || res == 256) ? ("sponza_sdf_" + std::to_string(res) + ".png") : "";
					const std::string spPbr = (res == 128 || res == 256) ? ("sponza_pbr_" + std::to_string(res) + ".png") : "";
					measureViewerCase(5, "sponza_sdf_" + std::to_string(res), renderer::SdfMethod::JfaVoxelShell, res, renderer::SdfFormat::R16F, false, spSdf);
					measureViewerCase(5, "sponza_pbr_" + std::to_string(res), renderer::SdfMethod::JfaVoxelShell, res, renderer::SdfFormat::R16F, true, spPbr);
				}
			}

			summary["viewer"] = rows;
			writeJsonFile(opt.outputDir / "viewer.json", rows);
			writeCsvFile(opt.outputDir / "viewer.csv", {
				"scene_index", "scene_name", "label", "method", "resolution", "format",
				"textured_meshes", "samples", "path_trace_median_ms", "path_trace_std_ms",
				"render_median_ms", "render_std_ms", "dynamic_build_median_ms",
				"total_gpu_ms", "equiv_gpu_fps"
			}, rows);
			checkGl("viewer");
		}

		// -----------------------------------------------------------------
		// 7. Controlled Lighting Quality Comparison across SDF Methods (H3)
		// -----------------------------------------------------------------
		if (sectionEnabled(opt, "lighting"))
		{
			std::cout << "\n=== Section 7: Controlled Lighting Comparison (H3, "
				<< opt.lightingRawFrames << " raw spp) ===\n";
			const int w = 480;
			const int h = 270;
			const int nFrames = (opt.lightingRawFrames % 2 == 0) ? opt.lightingRawFrames : (opt.lightingRawFrames + 1);
			const auto scenes = renderer::getPredefinedScenes();

			renderer::PathTracerPipeline::Config cfg{};
			cfg.renderWidth = static_cast<unsigned int>(w);
			cfg.renderHeight = static_cast<unsigned int>(h);
			cfg.enableDenoising = true;
			cfg.atrousIterations = 0;
			cfg.demodulateAlbedo = true;
			cfg.enableAntialiasing = false;
			cfg.enableFxaa = false;
			cfg.enableBlueNoise = false;
			cfg.rayBounces = 2;
			cfg.collectGpuTimings = false;
			cfg.reduceExactSdfStep = true;
			cfg.allowLargeExactSdf = true; // Compare against Suzanne at every grid resolution.
			constexpr float stepScale = renderer::PathTracerPipeline::Config::reducedSdfStepScale;
			manifest["options"]["lighting_sdf_step_scale"] = stepScale;

			renderer::PathTracerPipeline pipeline(cfg, SHADERS_PATH, ASSETS_PATH);

			struct AveragedRender
			{
				benchmark::Image mean;
				benchmark::Mask mask;
				double splitRmse = 0.0;
				double estNoiseRmse = 0.0;
			};

			auto renderAveraged = [&](
				int sceneIdx,
				renderer::SdfMethod method,
				renderer::JfaVariant variant,
				renderer::SdfFormat fmt,
				int res,
				bool showTextured,
				int seed,
				bool computeSplit) -> AveragedRender {
				const auto& sc = scenes[static_cast<size_t>(sceneIdx)];
				pipeline.setScene(sc, sceneIdx);
				auto& c = pipeline.getConfig();
				c.sdfMethod = method;
				c.jfaVariant = variant;
				c.sdfFormat = fmt;
				c.sdfTextureResolution = res;
				c.showTexturedMeshes = showTextured;
				c.pauseDynamicObject = true;
				c.useDynamicReference = true;
				c.enableDenoising = true;
				c.atrousIterations = 0;
				c.demodulateAlbedo = true;
				c.enableAntialiasing = false;
				c.enableFxaa = false;
				c.enableBlueNoise = false;
				c.rayBounces = 2;
				pipeline.generateSdf3DTexture(sceneIdx);
				pipeline.restartSampling(seed);

				const renderer::Camera cam = makeSceneCamera(sc, w, h);
				const size_t nPix = static_cast<size_t>(w) * h;
				benchmark::Image sum(nPix, glm::dvec3(0.0));
				benchmark::Image sumEven(nPix, glm::dvec3(0.0));
				benchmark::Image sumOdd(nPix, glm::dvec3(0.0));
				benchmark::Mask mask;

				for (int f = 0; f < nFrames; ++f)
				{
					pipeline.render(cam, 0.0, sc, w, h);
					if (f == 0)
					{
						const auto& shader = pipeline.getSdfShader();
						const GLint location = shader.getUniformLocation("u_sdfStepScale");
						require(location >= 0, "The lighting shader has no SDF step scale.");
						float actualStep = 0.0f;
						glGetUniformfv(shader.id, location, &actualStep);
						require(actualStep == stepScale, "The lighting comparison requires the same SDF step scale.");
						mask = pipeline.readSurfaceMask();
					}
					const auto raw = benchmark::linearImage(pipeline.readLighting(renderer::PathTracerPipeline::LightingStage::Raw));
					for (size_t i = 0; i < nPix; ++i)
					{
						sum[i] += raw[i];
						if (computeSplit)
						{
							if ((f & 1) == 0) sumEven[i] += raw[i];
							else sumOdd[i] += raw[i];
						}
					}
					if ((f + 1) % 64 == 0) SDL_PumpEvents();
				}

				AveragedRender out{};
				out.mean.resize(nPix);
				out.mask = std::move(mask);
				const double invN = 1.0 / static_cast<double>(nFrames);
				for (size_t i = 0; i < nPix; ++i)
				{
					out.mean[i] = sum[i] * invN;
				}
				if (computeSplit)
				{
					const double invHalf = 2.0 / static_cast<double>(nFrames);
					for (size_t i = 0; i < nPix; ++i)
					{
						sumEven[i] *= invHalf;
						sumOdd[i] *= invHalf;
					}
					const auto sp = benchmark::compare(sumEven, sumOdd, out.mask);
					out.splitRmse = sp.rmse();
					out.estNoiseRmse = 0.5 * out.splitRmse;
				}
				return out;
			};

			std::vector<Json> rows;
			const std::vector<int> lightRes = opt.quick
				? std::vector<int>{64}
				: std::vector<int>{64, 128, 256};

			struct LightScene { int idx; std::string tag; };
			const std::vector<LightScene> lightScenes = {
				{0, "cornell_box"},
				{2, "hybrid_suzanne"},
				{3, "texture_only_suzanne"}
			};

			for (const auto& ls : lightScenes)
			{
				// High-resolution reference at max resolution with ExactBaseline R32F.
				const int hiRes = lightRes.back();
				const auto hiRef = renderAveraged(
					ls.idx, renderer::SdfMethod::ExactBaseline, renderer::JfaVariant::Standard,
					renderer::SdfFormat::R32F, hiRes, false, 42, true);
				saveLinearPng(imgDir / ("light_" + ls.tag + "_exact_" + std::to_string(hiRes) + ".png"), hiRef.mean, w, h);

				std::cout << "  Scene " << ls.tag << " ref " << hiRes << "^3 (est MC noise RMSE="
					<< std::fixed << std::setprecision(5) << hiRef.estNoiseRmse << ")\n";

				for (int res : lightRes)
				{
					const AveragedRender* sameResRefPtr = &hiRef;
					AveragedRender sameResRefStorage{};
					if (res != hiRes)
					{
						sameResRefStorage = renderAveraged(
							ls.idx, renderer::SdfMethod::ExactBaseline, renderer::JfaVariant::Standard,
							renderer::SdfFormat::R32F, res, false, 42, true);
						sameResRefPtr = &sameResRefStorage;
						saveLinearPng(imgDir / ("light_" + ls.tag + "_exact_" + std::to_string(res) + ".png"), sameResRefPtr->mean, w, h);
					}

					struct Cand { renderer::SdfMethod m; renderer::JfaVariant v; renderer::SdfFormat f; };
					std::vector<Cand> cands = {
						{renderer::SdfMethod::ExactBaseline, renderer::JfaVariant::Standard, renderer::SdfFormat::R32F},
						{renderer::SdfMethod::ExactBaseline, renderer::JfaVariant::Standard, renderer::SdfFormat::R16F},
						{renderer::SdfMethod::JfaVoxelShell, renderer::JfaVariant::Standard, renderer::SdfFormat::R32F},
						{renderer::SdfMethod::JfaVoxelShell, renderer::JfaVariant::JfaPlus1, renderer::SdfFormat::R32F},
						{renderer::SdfMethod::JfaVoxelShell, renderer::JfaVariant::OnePlusJfa, renderer::SdfFormat::R32F},
						{renderer::SdfMethod::JfaVoxelShell, renderer::JfaVariant::JfaPlus1, renderer::SdfFormat::R16F},
						{renderer::SdfMethod::JfaGBufferSplat, renderer::JfaVariant::JfaPlus1, renderer::SdfFormat::R32F}
					};

					for (const auto& cand : cands)
					{
						const AveragedRender cur = (cand.m == renderer::SdfMethod::ExactBaseline && cand.f == renderer::SdfFormat::R32F)
							? *sameResRefPtr
							: renderAveraged(ls.idx, cand.m, cand.v, cand.f, res, false, 42, false);

						// Build union surface mask so silhouette differences are counted.
						benchmark::Mask unionSame(sameResRefPtr->mask.size(), 0);
						benchmark::Mask unionHi(hiRef.mask.size(), 0);
						for (size_t i = 0; i < unionSame.size(); ++i)
						{
							unionSame[i] = (sameResRefPtr->mask[i] || cur.mask[i]) ? 1 : 0;
							unionHi[i] = (hiRef.mask[i] || cur.mask[i]) ? 1 : 0;
						}

						const auto errSame = benchmark::compare(cur.mean, sameResRefPtr->mean, unionSame);
						const auto errHi = benchmark::compare(cur.mean, hiRef.mean, unionHi);
						const double ssimSame = computeSsimLuminance(cur.mean, sameResRefPtr->mean, w, h);
						const double ssimHi = computeSsimLuminance(cur.mean, hiRef.mean, w, h);
						const Json psnrSame1 = (errSame.mse > 0.0) ? Json(10.0 * std::log10(1.0 / errSame.mse)) : Json(nullptr);
						const Json psnrHi1 = (errHi.mse > 0.0) ? Json(10.0 * std::log10(1.0 / errHi.mse)) : Json(nullptr);

						if (res == 128 && cand.f == renderer::SdfFormat::R32F
							&& (cand.v == renderer::JfaVariant::JfaPlus1)
							&& cand.m != renderer::SdfMethod::ExactBaseline)
						{
							const std::string base = "light_" + ls.tag + "_" + methodName(cand.m) + "_128";
							saveLinearPng(imgDir / (base + ".png"), cur.mean, w, h);
							saveDiffHeatmapPng(imgDir / (base + "_diff5x.png"), cur.mean, sameResRefPtr->mean, w, h, 5.0);
						}

						rows.push_back({
							{"scene", ls.tag},
							{"resolution", res},
							{"method", methodName(cand.m)},
							{"variant", cand.m == renderer::SdfMethod::ExactBaseline ? "N/A" : variantName(cand.v)},
							{"format", formatName(cand.f)},
							{"width", w},
							{"height", h},
							{"raw_frames", nFrames},
							{"sdf_step_scale", stepScale},
							{"same_res_ref_noise_rmse", sameResRefPtr->estNoiseRmse},
							{"rmse_vs_same_res_exact", errSame.rmse()},
							{"mae_vs_same_res_exact", errSame.mae},
							{"lum_bias_vs_same_res", errSame.luminanceBias},
							{"psnr1_vs_same_res_db", psnrSame1},
							{"ssim_vs_same_res", ssimSame},
							{"hi_res_ref", hiRes},
							{"rmse_vs_hi_res_exact", errHi.rmse()},
							{"mae_vs_hi_res_exact", errHi.mae},
							{"psnr1_vs_hi_res_db", psnrHi1},
							{"ssim_vs_hi_res", ssimHi}
						});

						if (cand.f == renderer::SdfFormat::R32F && cand.v != renderer::JfaVariant::OnePlusJfa)
						{
							std::cout << "    [" << res << "^3] " << std::setw(15) << std::left << methodName(cand.m)
								<< " " << std::setw(8) << (cand.m == renderer::SdfMethod::ExactBaseline ? "N/A" : variantName(cand.v))
								<< " | RMSE(same)=" << std::fixed << std::setprecision(5) << errSame.rmse()
								<< ", SSIM=" << std::setprecision(4) << ssimSame
								<< " | RMSE(" << hiRes << ")=" << std::setprecision(5) << errHi.rmse() << '\n';
						}
					}
				}
			}

			// Sponza lighting resolution comparison (64^3 and 128^3 vs 256^3 JfaVoxelShell R32F).
			if (!opt.quick)
			{
				for (bool textured : {true, false})
				{
					const std::string tag = textured ? "sponza_pbr" : "sponza_sdf";
					const auto ref256 = renderAveraged(
						5, renderer::SdfMethod::JfaVoxelShell, renderer::JfaVariant::JfaPlus1,
						renderer::SdfFormat::R32F, 256, textured, 42, true);
					saveLinearPng(imgDir / ("light_" + tag + "_shell_256.png"), ref256.mean, w, h);
					for (int res : {64, 128, 256})
					{
						for (auto fmt : {renderer::SdfFormat::R32F, renderer::SdfFormat::R16F})
						{
							if (res == 256 && fmt == renderer::SdfFormat::R32F) continue;
							const auto cur = renderAveraged(
								5, renderer::SdfMethod::JfaVoxelShell, renderer::JfaVariant::JfaPlus1,
								fmt, res, textured, 42, false);
							benchmark::Mask u(ref256.mask.size(), 0);
							for (size_t i = 0; i < u.size(); ++i) u[i] = (ref256.mask[i] || cur.mask[i]) ? 1 : 0;
							const auto err = benchmark::compare(cur.mean, ref256.mean, u);
							const double ssim = computeSsimLuminance(cur.mean, ref256.mean, w, h);
							if (fmt == renderer::SdfFormat::R32F)
							{
								saveLinearPng(imgDir / ("light_" + tag + "_shell_" + std::to_string(res) + ".png"), cur.mean, w, h);
								saveDiffHeatmapPng(imgDir / ("light_" + tag + "_shell_" + std::to_string(res) + "_diff5x.png"),
									cur.mean, ref256.mean, w, h, 5.0);
							}
							rows.push_back({
								{"scene", tag},
								{"resolution", res},
								{"method", "JfaVoxelShell"},
								{"variant", "JFA+1"},
								{"format", formatName(fmt)},
								{"width", w},
								{"height", h},
								{"raw_frames", nFrames},
								{"sdf_step_scale", stepScale},
								{"same_res_ref_noise_rmse", ref256.estNoiseRmse},
								{"rmse_vs_same_res_exact", nullptr},
								{"mae_vs_same_res_exact", nullptr},
								{"lum_bias_vs_same_res", err.luminanceBias},
								{"psnr1_vs_same_res_db", nullptr},
								{"ssim_vs_same_res", nullptr},
								{"hi_res_ref", 256},
								{"rmse_vs_hi_res_exact", err.rmse()},
								{"mae_vs_hi_res_exact", err.mae},
								{"psnr1_vs_hi_res_db", err.mse > 0.0 ? Json(10.0 * std::log10(1.0 / err.mse)) : Json(nullptr)},
								{"ssim_vs_hi_res", ssim}
							});
							std::cout << "  " << tag << " " << res << "^3 " << formatName(fmt)
								<< " vs 256^3 R32F | RMSE=" << std::fixed << std::setprecision(5)
								<< err.rmse() << ", SSIM=" << std::setprecision(4) << ssim << '\n';
						}
					}
				}
			}

			summary["lighting"] = rows;
			writeJsonFile(opt.outputDir / "lighting.json", rows);
			writeCsvFile(opt.outputDir / "lighting.csv", {
				"scene", "resolution", "method", "variant", "format", "width", "height", "raw_frames", "sdf_step_scale",
				"same_res_ref_noise_rmse", "rmse_vs_same_res_exact", "mae_vs_same_res_exact",
				"lum_bias_vs_same_res", "psnr1_vs_same_res_db", "ssim_vs_same_res",
				"hi_res_ref", "rmse_vs_hi_res_exact", "mae_vs_hi_res_exact",
				"psnr1_vs_hi_res_db", "ssim_vs_hi_res"
			}, rows);
			checkGl("lighting");
		}

		writeJsonFile(opt.outputDir / "summary.json", summary);
		manifest["status"] = "complete";
		manifest["finished_utc"] = isoTimestampUtc();
		writeJsonFile(opt.outputDir / "manifest.json", manifest);
		std::cout << "\nBenchmark complete. Output written to: " << opt.outputDir << '\n';
		return 0;
	}
	catch (const std::exception& ex)
	{
		std::cerr << "BENCHMARK ERROR: " << ex.what() << '\n';
		return 1;
	}
}
