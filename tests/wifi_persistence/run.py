#!/usr/bin/env python3
"""Run the real preference serializer/save verifier against simulated storage."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="e290-wifi-prefs-") as temp:
    exe = str(Path(temp) / "test")
    for label, flags in [
        ("BLE-only", []),
        ("Wi-Fi-only", ["-DENABLE_WIFI_INTERFACE"]),
        ("BLE/Wi-Fi", ["-DENABLE_WIFI_INTERFACE", "-DBLE_PIN_CODE=123456",
                       "-DMESHCORE_DUAL_TRANSPORT", "-DMESHCORE_LORA_OTA_COMPANION"]),
    ]:
        print(label, flush=True)
        subprocess.run([
            "g++", "-std=c++17", *flags,
            "-fsanitize=undefined", "-fno-sanitize-recover=undefined",
            "-ffunction-sections", "-fdata-sections",
            "-I", str(root / "src"), "-I", str(root / "test/mocks"),
            str(root / "tests/wifi_persistence/test.cpp"),
            str(root / "src/helpers/ConfigSerializer.cpp"),
            str(root / "src/helpers/DynamicConfigSerializer.cpp"),
            str(root / "src/Utils.cpp"), "-Wl,--gc-sections", "-o", exe,
        ], check=True)
        subprocess.run([exe], check=True)
