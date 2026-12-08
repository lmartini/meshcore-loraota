#pragma once

#define RADIOLIB_STATIC_ONLY 1
#include <RadioLib.h>
#include <helpers/radiolib/RadioLibWrappers.h>
#include <HeltecE290Board.h>
#include <helpers/radiolib/CustomSX1262Wrapper.h>
#include <helpers/AutoDiscoverRTCClock.h>
#ifdef E290_ROOM_ENVIRONMENT
#include <helpers/sensors/EnvironmentSensorManager.h>
#else
#include <helpers/SensorManager.h>
#endif
#ifdef DISPLAY_CLASS
#include <helpers/ui/E290Display.h>
#include <helpers/ui/MomentaryButton.h>
#include <UITask.h>
#endif

extern HeltecE290Board board;
extern WRAPPER_CLASS radio_driver;
extern AutoDiscoverRTCClock rtc_clock;
#ifdef E290_ROOM_ENVIRONMENT
extern EnvironmentSensorManager sensors;
#else
extern SensorManager sensors;
#endif

#ifdef DISPLAY_CLASS
extern DISPLAY_CLASS display;
extern MomentaryButton user_btn;
extern UITask ui_task;
#endif

bool radio_init();
mesh::LocalIdentity radio_new_identity();
