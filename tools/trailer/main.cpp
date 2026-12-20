#include <glad/glad.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "TrailerCompositor.h"
#include "TrailerOverlay.h"
#include "TrailerTimeline.h"

#ifndef SHADERS_PATH
#define SHADERS_PATH "./shaders"
#endif

#ifndef ASSETS_PATH
#define ASSETS_PATH "./assets"
#endif

namespace
{
	struct Options
	{
		std::string outputPath = "out/damaca_Trailer.mp4";
		int width = 1920;
		int height = 1080;
		int fps = 60;
		float renderScale = 1.0f;
		std::string musicCredit;
		std::string dumpKeyframesDir;
		std::string cueSheetPath;
		bool noVideo = false;
	};

	std::string resolveRoot(const std::filesystem::path& path)
	{
		if (path.is_absolute()) return path.string();
		const char* base = SDL_GetBasePath();
		if (!base) return path.string();
		return (std::filesystem::path(base) / path).lexically_normal().string();
	}

	void printUsage(const char* argv0)
	{
		std::cout << "Usage: " << argv0 << " [options]\n"
			<< "  --output <path>           Output MP4 path (default: out/damaca_Trailer.mp4)\n"
			<< "  --width <int>             Output video width (default: 1920)\n"
			<< "  --height <int>            Output video height (default: 1080)\n"
			<< "  --fps <int>               Frames per second (default: 60)\n"
			<< "  --render-scale <float>    3D pipeline scale relative to output (default: 1.0)\n"
			<< "  --music-credit <text>     Optional attribution line for post-production music\n"
			<< "  --dump-keyframes <dir>    Save verification PNGs for every shot\n"
			<< "  --no-video                Skip FFmpeg video encoding\n"
			<< "  --preview                 Shorthand: 1280x720, 30 fps, render-scale 0.75\n"
			<< "  --cue-sheet <path>        Write a 120 BPM Markdown cue sheet\n";
	}

	Options parseArgs(int argc, char* argv[])
	{
		Options opt;
		for (int i = 1; i < argc; ++i)
		{
			const std::string arg = argv[i];
			auto next = [&](const char* flag) -> std::string {
				if (i + 1 >= argc) throw std::invalid_argument(std::string("Missing value for ") + flag);
				return argv[++i];
			};

			if (arg == "--output") opt.outputPath = next("--output");
			else if (arg == "--width") opt.width = std::stoi(next("--width"));
			else if (arg == "--height") opt.height = std::stoi(next("--height"));
			else if (arg == "--fps") opt.fps = std::stoi(next("--fps"));
			else if (arg == "--render-scale") opt.renderScale = std::stof(next("--render-scale"));
			else if (arg == "--music-credit") opt.musicCredit = next("--music-credit");
			else if (arg == "--dump-keyframes") opt.dumpKeyframesDir = next("--dump-keyframes");
			else if (arg == "--cue-sheet") opt.cueSheetPath = next("--cue-sheet");
			else if (arg == "--no-video") opt.noVideo = true;
			else if (arg == "--preview")
			{
				opt.width = 1280;
				opt.height = 720;
				opt.fps = 30;
				opt.renderScale = 0.75f;
			}
			else if (arg == "--help" || arg == "-h")
			{
				printUsage(argv[0]);
				std::exit(0);
			}
			else
			{
				throw std::invalid_argument("Unknown option: " + arg);
			}
		}
		if (opt.width <= 0 || opt.height <= 0 || opt.fps <= 0)
			throw std::invalid_argument("Width, height, and fps must be positive.");
		opt.renderScale = std::clamp(opt.renderScale, 0.25f, 1.5f);
		return opt;
	}

	FILE* openFfmpegPipe(const Options& opt)
	{
		const std::filesystem::path outPath(opt.outputPath);
		if (outPath.has_parent_path())
		{
			std::filesystem::create_directories(outPath.parent_path());
		}
		std::string cmd = "ffmpeg -y -f rawvideo -pixel_format rgb24 -video_size "
			+ std::to_string(opt.width) + "x" + std::to_string(opt.height)
			+ " -framerate " + std::to_string(opt.fps)
			+ " -i - -vf vflip -c:v libx264 -preset slow -crf 16 -pix_fmt yuv420p -movflags +faststart \""
			+ opt.outputPath + "\"";
		std::cout << "[Trailer] Starting FFmpeg: " << cmd << std::endl;
		FILE* pipe = popen(cmd.c_str(), "w");
		if (!pipe)
		{
			throw std::runtime_error("Cannot launch FFmpeg pipe.");
		}
		return pipe;
	}
} // namespace

int main(int argc, char* argv[])
{
	Options opt;
	try
	{
		opt = parseArgs(argc, argv);
	}
	catch (const std::exception& e)
	{
		std::cerr << "Argument error: " << e.what() << std::endl;
		return 1;
	}

	if (!SDL_Init(SDL_INIT_VIDEO))
	{
		std::cerr << "Cannot initialize SDL3: " << SDL_GetError() << std::endl;
		return 1;
	}

	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 6);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

	SDL_Window* window = SDL_CreateWindow(
		"TFM Trailer Generator",
		640,
		360,
		SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
	if (!window)
	{
		std::cerr << "Cannot create hidden SDL window: " << SDL_GetError() << std::endl;
		SDL_Quit();
		return 1;
	}

	SDL_GLContext glContext = SDL_GL_CreateContext(window);
	if (!glContext || !SDL_GL_MakeCurrent(window, glContext))
	{
		std::cerr << "Cannot create or activate OpenGL 4.6 context: " << SDL_GetError() << std::endl;
		if (glContext) SDL_GL_DestroyContext(glContext);
		SDL_DestroyWindow(window);
		SDL_Quit();
		return 1;
	}
	SDL_GL_SetSwapInterval(0);

	if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(SDL_GL_GetProcAddress)))
	{
		std::cerr << "Cannot initialize GLAD." << std::endl;
		SDL_GL_DestroyContext(glContext);
		SDL_DestroyWindow(window);
		SDL_Quit();
		return 1;
	}

	std::cout << "[Trailer] OpenGL: " << glGetString(GL_VERSION)
		<< " | GPU: " << glGetString(GL_RENDERER) << std::endl;

	int exitCode = 0;
	FILE* ffmpegPipe = nullptr;
	try
	{
		const std::string shadersRoot = resolveRoot(SHADERS_PATH);
		const std::string assetsRoot = resolveRoot(ASSETS_PATH);
		const int renderW = std::max(160, static_cast<int>(std::round(opt.width * opt.renderScale / 2.0f)) * 2);
		const int renderH = std::max(90, static_cast<int>(std::round(opt.height * opt.renderScale / 2.0f)) * 2);

		trailer::TrailerCompositor compositor(opt.width, opt.height, shadersRoot);
		trailer::TrailerOverlay overlay(opt.width, opt.height);
		trailer::TrailerTimeline timeline(
			opt.width, opt.height, renderW, renderH, opt.fps,
			shadersRoot, assetsRoot, opt.musicCredit);

		if (!opt.cueSheetPath.empty())
		{
			const std::filesystem::path p(opt.cueSheetPath);
			if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path());
			timeline.writeCueSheet(opt.cueSheetPath);
			std::cout << "[Trailer] Wrote cue sheet: " << opt.cueSheetPath << std::endl;
		}

		if (!opt.dumpKeyframesDir.empty())
		{
			std::filesystem::create_directories(opt.dumpKeyframesDir);
			const auto& kfs = timeline.getDefaultKeyframes();
			for (size_t i = 0; i < kfs.size(); ++i)
			{
				const int shotIdx = timeline.findShotIndex(kfs[i].timeSec);
				const auto& shot = timeline.getShots()[shotIdx];
				timeline.prepareShot(shotIdx, kfs[i].timeSec - shot.startSec);

				// Trigger sub-shot updates when jumping straight into Shot 4B or Shot 5B keyframes.
				if ((shotIdx == 4 && kfs[i].timeSec >= 42.0) || (shotIdx == 5 && kfs[i].timeSec >= 52.0))
				{
					timeline.renderFrame(kfs[i].timeSec, compositor, overlay);
				}
				timeline.renderFrame(kfs[i].timeSec, compositor, overlay);

				const std::string outPng = (std::filesystem::path(opt.dumpKeyframesDir) / kfs[i].filename).string();
				compositor.savePng(outPng);
				std::cout << "[Keyframe " << (i + 1) << "/" << kfs.size() << "] t="
					<< kfs[i].timeSec << " s -> " << outPng << std::endl;
			}
		}

		if (!opt.noVideo)
		{
			ffmpegPipe = openFfmpegPipe(opt);
			const int totalFrames = static_cast<int>(std::round(trailer::TrailerTimeline::kDurationSec * opt.fps));
			std::vector<uint8_t> rgb;
			rgb.reserve(static_cast<size_t>(opt.width) * static_cast<size_t>(opt.height) * 3u);

			int lastShot = -1;
			for (int frame = 0; frame < totalFrames; ++frame)
			{
				const double t = static_cast<double>(frame) / static_cast<double>(opt.fps);
				const int shotIdx = timeline.findShotIndex(t);
				if (shotIdx != lastShot)
				{
					lastShot = shotIdx;
					std::cout << "[Shot " << (shotIdx + 1) << "/" << timeline.getShots().size()
						<< "] Frame " << frame << "/" << totalFrames
						<< " (" << (100 * frame / totalFrames) << "%) t=" << t << " s" << std::endl;
				}

				timeline.renderFrame(t, compositor, overlay);
				compositor.readFrameRgb24(rgb);

				const size_t written = std::fwrite(rgb.data(), 1, rgb.size(), ffmpegPipe);
				if (written != rgb.size())
				{
					throw std::runtime_error("Failed to write raw frame to FFmpeg pipe.");
				}

				if (frame > 0 && (frame % (opt.fps * 5) == 0 || frame == totalFrames - 1))
				{
					std::cout << "[Progress] Frame " << (frame + 1) << "/" << totalFrames
						<< " (" << (100 * (frame + 1) / totalFrames) << "%)" << std::endl;
				}
			}

			const int status = pclose(ffmpegPipe);
			ffmpegPipe = nullptr;
			if (status != 0)
			{
				throw std::runtime_error("FFmpeg exited with nonzero status: " + std::to_string(status));
			}
			std::cout << "[Trailer] Saved video: " << opt.outputPath << std::endl;
		}
	}
	catch (const std::exception& e)
	{
		std::cerr << "[Trailer] Error: " << e.what() << std::endl;
		exitCode = 1;
	}

	if (ffmpegPipe) pclose(ffmpegPipe);
	SDL_GL_DestroyContext(glContext);
	SDL_DestroyWindow(window);
	SDL_Quit();
	return exitCode;
}
