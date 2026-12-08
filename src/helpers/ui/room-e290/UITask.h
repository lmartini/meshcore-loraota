#pragma once

#include <Arduino.h>
#include <helpers/ui/DisplayDriver.h>
#include <helpers/CommonCLI.h>

class UITask {
  DisplayDriver* _display;
  NodePrefs* _prefs = nullptr;

  int _age = 0;
  uint32_t _selected = 0;
  uint32_t _newest = 0;
  uint32_t _lastRefresh = 0;
  bool _dirty = true;

  struct Button {
    int pin;
    int raw;
    int stable;
    uint32_t changed;

    explicit Button(int buttonPin)
      : pin(buttonPin), raw(HIGH), stable(HIGH), changed(0) {}
  };

  Button _up{0};
  Button _down{21};
  
  bool pressed(Button& button, uint32_t now);
  void render();

public:
  UITask(mesh::MainBoard*, DisplayDriver* display) : _display(display) {}

  void begin(NodePrefs* prefs, const char* build_date,
             const char* firmware_version, const char* role);
  void loop();
};
