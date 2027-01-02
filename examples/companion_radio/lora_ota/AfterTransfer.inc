// SPDX-License-Identifier: MIT
// Shared by the three direct sender ports, inside companion_ota.
static uint32_t lastListenAttempt;
static void listenAfterSuccess() {
  // DATA and END can use fast LoRa or GFSK. Discovery uses SF7/BW250.
  // Never count time with a stopped receiver as beacon silence.
  transport.begin(frequency);
  lastListenAttempt=millis();
  quietReturn.heard(lastListenAttempt);
}

static void finishDirect() {
  transfer_clock.stop(transferNowMs());
  image.close();
  screen=Screen::Result;
  const bool complete=sender.state()==Sender::State::Complete;
  quietReturn.finish(complete,millis());
  if (complete) {
    frequency=session.frequency;
    listenAfterSuccess();
  }
  message(complete?"Transfer complete":sender.error());
}

static bool automaticReturn() {
  if (!quietReturn.active()) return false;
  // A menu action, upload or manual exit takes precedence over the timer.
  if (screen!=Screen::Result || leave_pending || sender.active() || storage.exported()
#if defined(MESHCORE_NRF_CLI_OTA) || defined(HSM_V4_OTA) || defined(HSM_FILE_SOURCE)
      || upload_active
#endif
  ) {
    quietReturn.cancel();
    return false;
  }
  // Drain the pending radio event BEFORE testing the 30-second boundary.
  if (transport.listening()) discovery();
  if (!transport.listening()) {
    if (uint32_t(millis()-lastListenAttempt)>=1000u) listenAfterSuccess();
    return false;
  }
  return quietReturn.due(millis());
}
