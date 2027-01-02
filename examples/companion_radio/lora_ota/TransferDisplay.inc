// SPDX-License-Identifier: MIT
// Included once by the selected companion port, inside companion_ota.
static TransferDisplay progress;
static ViewTimer directTimer;
static void renderProgress(const TransferView& frame) {
#if defined(Vision_Master_E290)
  const char* cancel=frame.mode ? "BOOT hold: stop" : "USER hold 2s: cancel";
#elif defined(THINKNODE_M1)
  const char* cancel=frame.mode ? "hsm cancel" : "Hold Fn 2s: cancel";
#elif defined(MESHCORE_WIO_L1_OTA)
  const char* cancel=frame.mode ? "Hold left: cancel" : "Hold press: cancel";
#else
  const char* cancel=frame.mode ? "Hold: cancel" : "ota cancel";
#endif
  frame.draw(display,cancel);
#ifdef LILYGO_TECHO_CARD
  display.sendProgressPages();
#else
  display.endFrame();
#endif
}

bool displayWorker() { return progress.inWorker(); }
bool displayPending() { return progress.pending(); }

static void directProgress(const char* file) {
  if (!directTimer.due(millis(),display.isEink())) return;
  TransferView frame{};
  frame.done=sender.offset();
  frame.total=sender.size();
  frame.seconds=transfer_clock.elapsed(transferNowMs())/1000;
  frame.retries=sender.retries();
  frame.frequency=frequency;
  frame.level=sender.speedLevel();
  frame.recovering=sender.recovering();
  frame.probing=sender.probingFSK();
  frame.signal=transport.hasRSSI() ? lroundf(transport.lastRSSI()) : 999;
  frame.noise=transport.hasNoise() ? lroundf(transport.noiseFloor()) : 999;
  if (chosen<entry_count) snprintf(frame.target,sizeof(frame.target),"%.32s",entries[chosen].name);
  if (file) snprintf(frame.file,sizeof(frame.file),"%s",file);
  progress.post(frame);
}

#ifdef HSM_OTA_CONTROLLER
static ViewTimer linkTimer;
static uint32_t linkStart;
static void showLink(const hsm::live::TransferCLI& link) {
  const auto& job=hsmController;
  uint32_t now=millis();
  if (!linkTimer.active) linkStart=now;
  if (!linkTimer.due(now,display.isEink())) return;
  TransferView frame{};
  frame.seconds=uint32_t(now-linkStart)/1000;
  frame.mode=job.activeMode();
  frame.hops=job.hops();
  frame.done=job.displayBytes(link);
  frame.total=job.imageSize();
  snprintf(frame.target,sizeof(frame.target),"%.32s",job.targetName());
  if (const char* phase=job.displayPhase()) {
    snprintf(frame.phase,sizeof(frame.phase),"%s",phase);
  } else {
    frame.level=link.linkLevel();
    frame.period=link.linkPeriod();
    frame.retries=link.linkRetries();
    frame.renewals=link.renewals();
    frame.signal=link.linkRSSI();
    frame.snr=link.linkSNR();
  }
  progress.post(frame);
}
#endif
