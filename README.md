# GPU-Accelerated Signed Distance Field (SDF) Generation from Polygonal Meshes

This repository contains the source code and academic documentation for the Master's Thesis (*Trabajo Fin de Máster* - TFM) at the Universitat Oberta de Catalunya (UOC).

- **Author**: Daniel Martí Casanova (`damaca`)
- **Tutor/a de TF**: Gonzalo Nicolás Barreales
- **Profesor/a Responsable de la Asignatura (PRA)**: Joan Arnedo Moreno
- **Program**: Máster Universitario en Diseño y Programación de Videojuegos (UOC)
- **PEC 2 Demo Video**: [https://youtu.be/ffXoGX69jPI](https://youtu.be/ffXoGX69jPI)
- **PEC 3 Demo Video**: [https://youtu.be/yDKmrpNbd4w](https://youtu.be/yDKmrpNbd4w)
- **PEC 4 Trailer**: [https://youtu.be/Lnx6RxSbNEI](https://youtu.be/Lnx6RxSbNEI)

## Project Overview

This project evaluates GPU methods that generate volumetric Signed Distance Fields (SDFs) from polygonal meshes. It compares a baseline point-to-triangle compute shader method (`ExactBaseline`, with shared memory tiling and solid-angle winding numbers) against three 3D Jump Flooding Algorithm (JFA) methods: triangle shell voxelization with six-direction winding votes (`JfaVoxelShell`), six-view orthographic G-Buffer capture (`JfaGBufferSplat`), and live camera G-Buffer capture with temporal seed accumulation (`JfaCameraGBuffer`).

An interactive OpenGL 4.6 path tracer viewer validates the generated 3D distance textures. The viewer uses sphere tracing with sign-crossing bisection at 1 sample per pixel (1 SPP), Spatiotemporal Blue Noise (STBN) masks, Spatiotemporal Variance-Guided Filtering (SVGF), a 2D orthogonal slice inspector (isolines and error heatmap), and a local dynamic SDF volume in Crytek Sponza.

## Repository Structure

- `src/` and `include/`: C++20 source files and header files for the application, glTF/GLB mesh loader (`Model`), volumetric SDF generator (`SdfGenerator`), and rendering pipeline (`PathTracerPipeline`).
- `shaders/`: GLSL 4.60 fragment, vertex, and compute shaders (`sdf_exact_baseline.comp`, `jfa_*.comp`, `sdf_raymarching.frag`, `svgf_temporal.frag`, `svgf_atrous.frag`, `linear_to_srgb.frag`).
- `assets/`: 3D glTF/GLB test models (`monkey/demo.gltf`, `sponza-gltf-pbr/sponza.glb`), PBR textures, and Spatiotemporal Blue Noise (STBN) masks.
- `third-party/`: Bundled dependencies (SDL3, GLAD, GLM, Dear ImGui, stb, nlohmann/json).
- `tests/`: Automated GPU regression tests, SDF benchmarks, and lighting benchmarks.
- `docs/`: Academic thesis document in LaTeX (`docs/memoria.tex` and modular chapters in `docs/capitulos/`).

## Prebuilt Binaries

Download the standalone Linux or Windows package from [GitHub Releases](https://github.com/damacaa/mesh-to-sdf-gpu/releases), when published.
Extract the ZIP archive and keep `assets/` and `shaders/` next to the executable.
You can also run the `Build Linux` and `Build Windows Native` workflows in GitHub Actions to create both packages.

## System Requirements

- **Operating System**: Linux (x86-64) or Windows (x86-64).
- **GPU**: Dedicated graphics card with OpenGL 4.6 Core Profile support.
- **Compiler**: C++20 compatible compiler (GCC 13+, Clang 16+, or MSVC 2022).
- **Build System**: CMake 3.20 or newer (Ninja is recommended).
- **Git**: Git with submodule support (`third-party/SDL`).

## Build Instructions

1. Clone the repository and initialize the submodules:
   ```bash
   git clone --recursive https://github.com/damacaa/mesh-to-sdf-gpu.git
   cd mesh-to-sdf-gpu
   ```
   If you already cloned the repository without `--recursive`, run:
   ```bash
   git submodule update --init --recursive
   ```

2. Configure the project with CMake:
   ```bash
   cmake -B build -DCMAKE_BUILD_TYPE=Release
   ```

3. Compile the main executable:
   ```bash
   cmake --build build -j
   ```

## Run Instructions

Start the viewer with the path to its executable.

```bash
./build/tfm_pathtracer
```

The development build uses the resource directories in the source tree. With `-DDEPLOY_STANDALONE=ON`, CMake copies `shaders/` and `assets/` next to the executable. Keep these directories beside the executable when you move the package. You can start the viewer from any working directory.

The mesh selector accepts paths relative to `assets/`, with or without the `assets/` prefix. Use an absolute path for a mesh outside the package.

### Controls

- **Right Mouse Button + Drag**: Rotate the camera.
- **Mouse Wheel**: Adjust camera field of view (FOV).
- **W / A / S / D**: Move the camera horizontally.
- **Space / Left Ctrl (or E / Q)**: Move the camera up or down.
- **F3** hides or shows the panel.
- **1–6** select scenes in the order below. The viewer opens in Sponza Atrium.

| Key | Scene | Purpose | Thesis and benchmark ID |
| --- | --- | --- | --- |
| 1 | Sponza Atrium | Dynamic capture and shadows | S6 |
| 2 | 3D Texture Only | Isolated Suzanne volume | S4 |
| 3 | Hybrid Mesh + SDF | Mesh and analytic geometry | S3 |
| 4 | Cornell Box | Lighting in an enclosure | S1 |
| 5 | 3D Texture Room | Six-view capture validation | S5 |
| 6 | Primitives Showcase | Analytic geometry validation | S2 |

The scene menu groups the first four scenes under **Demonstrations** and the last two under **Validation**.
The benchmarks and `--test` keep the original scene IDs. For example, `scene6.ppm` still shows Sponza.

The **Mesh-to-SDF Viewer** panel keeps the scene menu, camera reset, and screenshot controls above four tabs.

- **Scene** switches between generated surfaces and textured meshes. In Sponza, it also controls the dynamic object and its local volume.
- **SDF Generation** selects the method, JFA variant, format, and resolution. Hover over a method for details. Compare the result with the exact reference when available.
- **Inspector** shows volume bounds, orthogonal slices, isolines, and the error heatmap.
- **Rendering** controls ray bounces, SVGF, STBN, render scale, and the frame rate limit.

Open **Advanced settings** in Scene for the camera, materials, and lights.
In SDF Generation, this section contains mesh paths, volume placement, and continuous updates.
In Rendering, it contains filter parameters, upscaling, FXAA, and GPU timings.

### Interactive SDF limits

Live camera capture starts continuous updates. Selecting another method stops those updates. Exact generation runs once per request.

The viewer limits each exact dispatch to 10 billion triangle tests. It multiplies the triangle count by the number of voxels. This limit allows Suzanne at 128³ and Sponza at 32³. It applies to generation, reference comparisons, and the error heatmap. If a mesh or grid change exceeds the limit during exact generation, the viewer selects `JfaVoxelShell`. Choose a smaller grid to restore the exact controls.

### Moving mesh in Sponza

The viewer stores one sample per voxel in the local coordinates of the rigid mesh. Each visible frame can add samples. An existing sample changes only if the new sample is closer to the voxel center by more than 1/256 voxel. If all samples stay the same, the GPU skips JFA and the final distance pass. The seed checks still take time.

At thin surfaces, the nearest sample can give a positive distance on both sides. The viewer checks nearby samples with opposing normals within one voxel of the surface. This can slightly widen the silhouette. The deforming box still needs a new field each frame.

### Automated Tests

Run the viewer test from a writable directory with OpenGL 4.6 support.

```bash
./build/tfm_pathtracer --test
```

The test renders 20 frames per scene with a fixed clock. It checks raw and filtered RGB values for `NaN` and infinity on the last frame of each scene. It writes `scene1.ppm` through `scene6.ppm` in the working directory. Missing resources, shader failures, invalid lighting, and output errors cause a nonzero exit code.

Build and run the GPU tests, SDF benchmarks, and lighting benchmarks with these commands.

```bash
cmake -B build -DTFM_BUILD_RENDER_TESTS=ON -DTFM_BUILD_BENCHMARKS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
```

With Python 3 and `-DDEPLOY_STANDALONE=ON`, CTest also runs `standalone_viewer`. It checks both launch directories and simulates failures in a temporary copy of the package.

## Academic Thesis Compilation

To compile the LaTeX thesis document (`docs/memoria.tex`) into `docs/memoria.pdf`, run:

```bash
bash docs/scripts/compile_latex.sh docs/memoria.tex
```

## License

The author licenses the academic documentation and original work under a [Creative Commons Attribution-NonCommercial-NoDerivs 3.0 Spain License (CC BY-NC-ND 3.0 ES)](https://creativecommons.org/licenses/by-nc-nd/3.0/es/).

This notice and any license for the project's own software exclude third-party assets and libraries. Each resource retains its own terms. See [Third-party assets](THIRD_PARTY_ASSETS.md) for credits, sources, and unresolved redistribution rights.
