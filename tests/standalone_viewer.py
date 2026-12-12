"""Check the viewer in a temporary copy of the standalone package."""

from pathlib import Path
import math
import re
import shutil
import subprocess
import sys
import tempfile


def run(executable, cwd, expected_error=None):
    result = subprocess.run(
        [str(executable), "--test"], cwd=cwd, capture_output=True, text=True, timeout=90
    )
    success = "All scenes rendered successfully" in result.stdout
    if expected_error:
        if result.returncode != 1 or success or expected_error not in result.stderr:
            raise AssertionError(f"Expected {expected_error!r}\n{result.stdout}{result.stderr}")
        print(f"PASS: rejected {expected_error}")
        return
    if result.returncode or not success:
        raise AssertionError(result.stdout + result.stderr)
    values = re.findall(r"Scene (\d+) .* Average Brightness: (\S+)", result.stdout)
    if [int(i) for i, _ in values] != list(range(1, 7)):
        raise AssertionError(result.stdout)
    for i, _ in values:
        if not (cwd / f"scene{i}.ppm").stat().st_size:
            raise AssertionError(f"Scene {i} has no image.")
    return [float(v) for _, v in values]


def main():
    source = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="viewer package ") as folder:
        root = Path(folder)
        package = root / "standalone viewer"
        other = root / "empty directory"
        package.mkdir()
        other.mkdir()
        executable = package / source.name
        shutil.copy2(source, executable)
        for library in source.parent.glob("*.dll"):
            shutil.copy2(library, package)
        for directory in ("assets", "shaders"):
            shutil.copytree(source.parent / directory, package / directory)

        local = run(executable, package)
        external = run(executable, other)
        if not all(math.isclose(a, b, abs_tol=1e-4) for a, b in zip(local, external)):
            raise AssertionError(f"Different scene brightness. Local {local}, external {external}")
        print("PASS: all six scenes match in both launch directories.")

        for resource in ("shaders/3d/gbuffer.frag", "shaders/compute/jfa_step.comp",
                         "assets/monkey/demo.bin", "assets/stbn/stbn0.bin",
                         "assets/sponza-gltf-pbr/sponza.glb"):
            path = package / resource
            backup = path.rename(path.with_suffix(".missing"))
            try:
                run(executable, other, path.name)
            finally:
                backup.rename(path)

        # Change only the test copy. Check real compiler errors and floating-point readback.
        shader = package / "shaders/3d/sdf_raymarching.frag"
        original = shader.read_text(encoding="utf-8")
        shader.write_text(original + "\n#error Test compile failure\n", encoding="utf-8")
        run(executable, other, "Cannot build the shader program")
        for bits in ("0x7fc00000u", "0x7f800000u"):  # NaN and positive infinity
            shader.write_text(
                original.rsplit("}", 1)[0] + f"\nout_illumination.r = uintBitsToFloat({bits});\n}}\n",
                encoding="utf-8",
            )
            run(executable, other, "non-finite raw lighting")
        shader.write_text(original, encoding="utf-8")
        filtered = package / "shaders/denoise/svgf_atrous.frag"
        # The second pass repairs invalid input. Inject the error only at its output.
        body = filtered.read_text(encoding="utf-8").replace("void main()", "void filterPixel()")
        filtered.write_text(body + """
void main()
{
    filterPixel();
    if (u_stepSize == 2) out_filtered.b = uintBitsToFloat(0x7f800000u);
}
""", encoding="utf-8")
        run(executable, other, "non-finite filtered lighting")


if __name__ == "__main__":
    main()
