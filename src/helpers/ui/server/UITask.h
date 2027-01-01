#pragma once

#include <helpers/ui/BaseUITask.h>
#include <helpers/CommonCLI.h>
#ifdef Vision_Master_E290
#include "E290Console.h"
#endif

class UITask : public BaseUITask {
  unsigned long _next_read;
  int _prevBtnState;
  NodePrefs* _node_prefs;
  const char* _version_info;
  const char* _version_date;
  const char* _role_label;
  unsigned long _powering_off_at = 0;
  unsigned long _started_at = 0;

protected:
  long renderCurrScreen() override;

public:
  UITask(mesh::MainBoard* board, DisplayDriver* display) : BaseUITask(board, display) { _next_read = 0; }
  void begin(NodePrefs* node_prefs, const char* build_date, const char* firmware_version, const char* role_lbl);

#ifdef Vision_Master_E290
  E290Console console;
  void loop(bool canRefresh);
  void loop() override { loop(true); }
#else
  void loop() override;
#endif
};
