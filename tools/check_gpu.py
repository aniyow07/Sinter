"""Check that PyTorch sees the GPU and was built for it (RTX 50 series needs sm_120).

Run: uv run --project tools tools/check_gpu.py
Exits non-zero if anything is missing.
"""

import sys

import torch


def main() -> int:
    print(f"torch {torch.__version__}, built for CUDA {torch.version.cuda}")
    if not torch.cuda.is_available():
        print("FAIL: CUDA is not available to PyTorch (CPU-only wheel or driver problem).")
        return 1

    name = torch.cuda.get_device_name(0)
    major, minor = torch.cuda.get_device_capability(0)
    arch = f"sm_{major}{minor}"
    archs = torch.cuda.get_arch_list()
    print(f"GPU: {name}, compute capability {major}.{minor} ({arch})")
    print(f"Wheel compiled for: {' '.join(archs)}")
    if arch not in archs:
        print(f"FAIL: this PyTorch build has no kernels for {arch}.")
        return 1

    a = torch.randn(2048, 2048, device="cuda")
    b = a @ a.T
    torch.cuda.synchronize()
    print(f"OK: matmul on GPU ran, checksum {b.trace().item():.1f}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
