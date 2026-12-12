"""Read the installed default pipeline's generated asset inventory."""
from pathlib import Path
import json
import re


def pipeline_payload(directory: Path) -> list[str]:
    identity = json.loads((directory / "build.json").read_text(encoding="utf-8"))
    if identity.get("backend") != "D3D12" or identity.get("pipeline_file") != "pipeline.txt":
        raise ValueError(f"Invalid D3D12 pipeline identity in {directory}")
    shaders = identity.get("binary_sha256")
    if not isinstance(shaders, dict) or not shaders or not all(
        re.fullmatch(r"[A-Za-z0-9_-]+\.(?:vs|(?:ms\.)?ps)\.dxil", name) for name in shaders
    ):
        raise ValueError(f"Invalid D3D12 shader inventory in {directory}")
    return ["build.json", identity["pipeline_file"], *shaders]
