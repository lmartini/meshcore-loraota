#!/usr/bin/env python3
"""Host regression test for E22M33SRadio's chip-drive guard.

Compile the production header against a minimal API mock matching RadioLib
7.8.1. This tests C++ virtual dispatch and range handling, NOT real RadioLib,
PlatformIO, an nRF52840 firmware image, or RF hardware. CI separately builds
both ProMicro firmware environments against the actual dependencies.

Run from any directory: python3 variants/promicro/tests/test_e22_m33s_power.py
Requires Python 3 and a host C++ compiler (CXX, or g++).
"""

from pathlib import Path
import configparser
import os
import shlex
import shutil
import subprocess
import tempfile

MOCK_HEADER = r"""
#pragma once
#include <cstdint>
constexpr int16_t RADIOLIB_ERR_NONE = 0;
constexpr int16_t RADIOLIB_ERR_INVALID_OUTPUT_POWER = -13;
struct Module {};
class PhysicalLayer {
public:
  virtual ~PhysicalLayer() = default;
  virtual int16_t setOutputPower(int8_t) = 0;
  virtual int16_t checkOutputPower(int8_t, int8_t*) = 0;
};
class SX1262 : public PhysicalLayer {
public:
  int8_t lastPower = 0;
  bool lastOptimized = true;
  unsigned calls = 0;
  int16_t hardwareResult = 0;
  SX1262(Module*) {}
  int16_t setOutputPower(int8_t power) override {
    return setOutputPower(power, true);
  }
  int16_t setOutputPower(int8_t power, bool optimize) {
    const int16_t state = checkOutputPower(power, nullptr);
    if (state != RADIOLIB_ERR_NONE) return state;
    lastPower = power;
    lastOptimized = optimize;
    ++calls;
    return hardwareResult;
  }
  int16_t checkOutputPower(int8_t power, int8_t* clipped) override {
    if (clipped) *clipped = power < -9 ? -9 : (power > 22 ? 22 : power);
    return power < -9 || power > 22 ? RADIOLIB_ERR_INVALID_OUTPUT_POWER : 0;
  }
  // Models the virtual call made by the real SX1262::begin(cfg).
  int16_t beginModel(int8_t power) { return setOutputPower(power); }
};
class CustomSX1262 : public SX1262 {
public:
  CustomSX1262(Module* mod) : SX1262(mod) {}
};
"""

TEST_SOURCE = r"""
#include <cassert>
#include <iostream>
#include <type_traits>
#include "E22M33SRadio.h"

static_assert(std::is_convertible<Module*, E22M33SRadio>::value,
              "target.cpp's implicit Module* initialization must work");
static_assert(E22M33SRadio::kMinChipPowerDbm == -9, "minimum changed");
static_assert(E22M33SRadio::kMaxChipPowerDbm == 8, "M33S safety cap changed");

int main() {
  Module module;
  E22M33SRadio radio = &module;
  PhysicalLayer* layer = &radio;
  CustomSX1262* custom = &radio;
  for (int requested = -128; requested <= 127; ++requested) {
    const auto power = static_cast<int8_t>(requested);
    const int expected = requested < -9 ? -9 : (requested > 8 ? 8 : requested);
    assert(E22M33SRadio::clampChipPower(power) == expected);
    assert(radio.setOutputPower(power) == 0);
    assert(radio.lastPower == expected && !radio.lastOptimized);
    assert(layer->setOutputPower(power) == 0);
    assert(radio.lastPower == expected && !radio.lastOptimized);
    assert(custom->setOutputPower(power) == 0);
    assert(radio.lastPower == expected && !radio.lastOptimized);
    assert(radio.beginModel(power) == 0);
    assert(radio.lastPower == expected && !radio.lastOptimized);

    int8_t clipped = 100;
    const int16_t expectedStatus = requested == expected ? 0 :
                                  RADIOLIB_ERR_INVALID_OUTPUT_POWER;
    assert(layer->checkOutputPower(power, &clipped) == expectedStatus);
    assert(clipped == expected);
    assert(layer->checkOutputPower(power, nullptr) == expectedStatus);

    // The non-virtual SX1262 overload must reject excessive nominal drive.
    const unsigned before = radio.calls;
    assert(radio.SX1262::setOutputPower(power, false) == expectedStatus);
    assert(radio.calls == before + (requested == expected ? 1U : 0U));
  }

  // Startup followed by an old saved 22 dBm value remains bounded.
  assert(radio.beginModel(8) == 0);
  assert(layer->setOutputPower(22) == 0);
  assert(radio.lastPower == 8 && !radio.lastOptimized);
  // Do not conceal a real lower-level driver error.
  radio.hardwareResult = -707;
  assert(layer->setOutputPower(33) == -707);
  assert(radio.lastPower == 8 && !radio.lastOptimized);
  std::cout << "PASS: all 256 int8 inputs; virtual/startup-model dispatch; "
               "range checks; saved-power model; error propagation\n";
}
"""


def check_environment(variant_dir: Path) -> None:
    config = configparser.ConfigParser(interpolation=None)
    config.read(variant_dir.parent / 'promicro-e22-m33s' / 'platformio.ini')
    shared_config = configparser.ConfigParser(interpolation=None)
    shared_config.read(variant_dir / 'platformio.ini')
    root_config = configparser.ConfigParser(interpolation=None)
    root_config.read(variant_dir.parent.parent / 'platformio.ini')
    includes = root_config['platformio'].get('extra_configs', '').split()
    assert 'variants/*/platformio.ini' in includes, \
        'Root configuration must load the standalone variant file'
    name = 'ProMicro_E22_900M33S_repeater'
    env = config['env:' + name]
    assert name.endswith('_repeater'), 'Release discovery requires this suffix'
    assert env['extends'] == 'Promicro'
    assert 'env:' + name not in shared_config, 'Duplicate environment from v1'
    flags = env['build_flags']
    assert '${nrf52_base.build_flags}' in flags
    assert '${Promicro.build_flags}' not in flags, 'Would inherit 22 dBm default'
    for token in ('RADIO_CLASS=E22M33SRadio', 'LORA_TX_POWER=8',
                  'PIN_BOARD_SCL=7', 'PIN_BOARD_SDA=8',
                  'ENV_INCLUDE_INA3221=1', 'ENV_INCLUDE_AHTX0=1',
                  'ENV_INCLUDE_BME280=1', 'ENV_INCLUDE_BMP280=1'):
        assert token in flags, 'Missing build flag: ' + token
    assert 'LORA_TX_POWER=22' not in flags
    assert 'Promicro' in shared_config, 'Missing upstream ProMicro base section'
    assert 'DISPLAY_CLASS=' not in flags and 'ENV_INCLUDE_GPS=1' not in flags
    assert '+<../examples/simple_repeater>' in env['build_src_filter']
    print('PASS: target configuration, sensor flags and release-name convention', flush=True)


def main() -> None:
    variant_dir = Path(__file__).resolve().parents[1]
    check_environment(variant_dir)
    compiler = shlex.split(os.environ.get('CXX', 'g++'))
    if not compiler or shutil.which(compiler[0]) is None:
        raise SystemExit('A host C++ compiler is required; install g++ or set CXX.')
    with tempfile.TemporaryDirectory(prefix='e22-m33s-test-') as temp:
        tmp = Path(temp)
        mock = tmp / 'helpers/radiolib/CustomSX1262.h'
        mock.parent.mkdir(parents=True)
        mock.write_text(MOCK_HEADER, encoding='utf-8')
        source = tmp / 'test.cpp'
        source.write_text(TEST_SOURCE, encoding='utf-8')
        for standard in ('c++11', 'c++17'):
            executable = tmp / ('test-' + standard)
            subprocess.run(compiler + ['-std=' + standard, '-Wall', '-Wextra',
                           '-Werror', '-pedantic', '-I' + str(tmp),
                           '-I' + str(variant_dir), str(source), '-o', str(executable)],
                           check=True)
            subprocess.run([str(executable)], check=True)
            print('PASS: ' + standard + ' host-header compile', flush=True)
    print('NOT TESTED HERE: actual PlatformIO firmware build or hardware RF behavior.')


if __name__ == '__main__':
    main()
