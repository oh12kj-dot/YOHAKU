"""Local TripoSR recipe adapters. Upstream code is pinned and left unchanged."""
from pathlib import Path
import sys
import types


def configure_runtime(repo_root, packages_root, dino_config):
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(Path(packages_root).resolve()))
    sys.path.insert(0, str(Path(packages_root).resolve().parent / 'triposr_transformers'))
    sys.path.insert(0, str(Path(repo_root).resolve()))
    # torchmcubes exposes z,y,x coordinates; skimage uses x,y,z.
    # Keep the upstream MarchingCubeHelper's coordinate convention unchanged.
    import torch
    import numpy as np
    from skimage.measure import marching_cubes
    adapter = types.ModuleType('torchmcubes')
    def cpu_marching_cubes(level, threshold):
        vertices, faces, _, _ = marching_cubes(level.detach().float().cpu().numpy(), level=float(threshold), gradient_direction='descent', allow_degenerate=False)
        return torch.from_numpy(np.ascontiguousarray(vertices[:, [2,1,0]])), torch.from_numpy(np.ascontiguousarray(faces.astype(np.int64)))
    adapter.marching_cubes = cpu_marching_cubes
    sys.modules['torchmcubes'] = adapter
    import tsr.models.tokenizers.image as tokenizer
    def offline_config(repo_id, filename, **kwargs):
        if repo_id != 'facebook/dino-vitb16' or filename != 'config.json':
            raise ValueError('Unexpected upstream configuration dependency')
        return str(Path(dino_config).resolve())
    tokenizer.hf_hub_download = offline_config
