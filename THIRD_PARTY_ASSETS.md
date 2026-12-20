# Third-party assets

The project license excludes third-party models, textures, and other external assets.
Their respective owners retain their rights. These credits do not grant permission to redistribute the files.

## Suzanne

[Willem-Paul van Overbruggen](https://atlas.mascotti.studio/m/suzanne/) created Suzanne.
Blender includes the [Monkey mesh primitive](https://docs.blender.org/manual/en/latest/modeling/meshes/primitives.html#monkey).
The viewer uses `assets/monkey/demo.gltf` and `demo.bin`.
The glTF metadata identifies the Blender glTF exporter, version 4.3.47.

The export contains no license notice. The [Blender FAQ](https://archive.blender.org/www/education-help/faq/gpl-for-artists/index.html) explains the license for program output.
We could not verify a separate redistribution license for the original mesh.

## Crytek Sponza

- [Marko Dabrović created the original model. Frank Meinl adapted it for Crytek.](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/main/Models/Sponza/README.md)
- [Alexandre Pestana](https://www.alexandre-pestana.com/pbr-textures-sponza/) created the PBR textures.
- Hans-Kristian Arntzen published the [glTF package](https://themaister.net/sponza-gltf-pbr/). The GLB metadata identifies the Granite exporter.

All 69 filenames and CRC-32 checksums in `assets/sponza-gltf-pbr/` match the entries in `sponza-gltf-pbr.zip`.
The [package README](https://themaister.net/sponza-gltf-pbr/README.txt) lists the sources. It gives no explicit permission to redistribute the model or textures.
We could not verify redistribution rights for this package.

## Spatiotemporal blue noise

NVIDIA Research supplies the [STBN masks](https://github.com/NVIDIA-RTX/STBN).
The [conversion script](assets/stbn/export_stbn.py) packs the masks into `assets/stbn/stbn0.bin` and `stbn1.bin`.
See [NVIDIA's license terms](https://github.com/NVIDIA-RTX/STBN/blob/main/License.txt) for the upstream project.

## Cornell Box

The viewer uses procedural geometry based on the [Cornell University reference scene](https://www.graphics.cornell.edu/online/box/).
