"""Stage the two unlit passes used to check raw D3D12 texel values."""
from verification_common import ROOT, cache, file_path, identity, logged, new_directory


def stage_raw_texture_pipeline(build, directory):
    """Compile only inside this run's output; the installed game pack stays independent."""
    directory = new_directory(directory)
    source = ROOT / "assets/shaders/hlsl"
    dxc = file_path(cache(build)["SYMOCRAFT_DXC"])
    for name in ("blocks", "selection"):
        for stage in ("vs", "ps"):
            filename = f"{name}.{stage}.dxil"
            logged(dxc, ["-nologo", "-Ges", "-WX", "-O3", "-Zpc", "-T", f"{stage}_6_0",
                         "-E", f"{stage.upper()}Main", "-I", source, "-Fo", directory / filename,
                         source / f"{name}.hlsl"], directory / f"{filename}.log")
    (directory / "pipeline.txt").write_text(
        "symocraft-pipeline 1\nclear 0.529 0.808 0.922 1 1\n"
        "pass raw_texel scene_meshes blocks.vs.dxil blocks.ps.dxil texture_array frame_color_depth less_write back\n"
        "pass selection selection_lines selection.vs.dxil selection.ps.dxil none frame_color_depth less_write none\n",
        encoding="ascii")
    return directory, identity(dxc)
