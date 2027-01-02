// SPDX-License-Identifier: MIT
// Keep the picker separate from the direct sender. Only the worker writes progress during RF slots.
void hsmPanel(hsm::live::TransferCLI& local) {
  auto& job=hsmController;
  static bool open=false,confirm=false,shown=false;
  static QuietReturn dismiss;
  static uint32_t last=0;
  static unsigned scroll=0;
  uint32_t now=millis();
#ifdef HSM_V4_OTA
  auto key=compactButton.update(digitalRead(PIN_USER_BTN)==LOW,now);
  bool next=key==Button::Short, select=key==Button::Long, cancel=select && !job.picking();
#else
  auto down=next_button.update(digitalRead(JOYSTICK_DOWN)==LOW,now);
  auto press=select_button.update(digitalRead(JOYSTICK_PRESS)==LOW,now);
  auto back=back_button.update(digitalRead(JOYSTICK_LEFT)==LOW,now);
  bool next=down==Button::Short || back==Button::Short;
  bool select=confirm ? press==Button::Long : press==Button::Short;
  bool cancel=down==Button::Long || back==Button::Long;
#endif
  if (job.discovering()) { if (cancel) job.cancel(); return; }
  if (job.result() && local.busy()) return;
  if (!open) {
    open=true; confirm=shown=false; scroll=0; last=now-2000;
    if (job.picking()) {
      scanFiles();
      if (!file_count) { job.reject("No local BIN files"); return; }
    }
    next=select=cancel=false;
  }
  if (!job.picking() && !job.result()) {
    if (cancel) job.cancel();
    else showLink(local);
    return;
  }
  linkTimer.active=false;
  if (!progress.release()) return;
  if (job.result()) {
    // The final relay owns beacon reception. The controller is back on
    // MeshCore and only needs to dismiss the successful result.
    if (!shown) dismiss.finish(job.succeeded(),millis());
    if (shown && (dismiss.due(millis()) || next || select)) {
      job.dismiss(); image.close(); open=false;
      if (restore_ui) restore_ui();
      return;
    }
    if (!shown) { last=now-2000; shown=true; }
  } else if (cancel) { job.cancel(); return; }
  else if (job.picking()) {
    if (next) {
      if (confirm) { image.close(); confirm=false; }
      else selected=(selected+1)%file_count;
      scroll=0;
    } else if (select) {
      if (confirm) { job.select(image,info); return; }
      const char* why=nullptr;
      if (!image.open(files[selected]) || !inspectImage(image,info,why)) {
        job.reject(why ? why : "Image unavailable"); return;
      }
      confirm=true; scroll=0;
    }
  }
  if (local.busy() || (!next && !select && now-last<1100)) return;
  last=now;
  display.turnOn(); display.startFrame(); display.setTextSize(1);
  display.setColor(UIColor::primary_txt);
  auto row=[](unsigned n,const char* text) {
    char s[22]; snprintf(s,sizeof(s),"%.21s",text);
    while (*s && display.getTextWidth(s)>128) s[strlen(s)-1]=0;
    display.drawTextLeftAlign(0,10*n,s);
  };
  char text[144];
  snprintf(text,sizeof(text),"%s %.12s",job.targetType(),job.targetName()); row(0,text);
  auto id=job.destination();
  snprintf(text,sizeof(text),"%02X%02X%02X%02X %s %u",id[0],id[1],id[2],id[3],job.automatic()?"Auto":"Man",job.hops());
  row(1,text);
  if (job.picking()) {
    const char* name=files[selected];
    if (scroll>=strlen(name)) scroll=0;
    row(2,name+scroll); scroll+=16;
    if (confirm) snprintf(text,sizeof(text),"B%u %lu B",unsigned(info.board),(unsigned long)info.size);
    else snprintf(text,sizeof(text),"BIN %u/%u HSM-%u",selected+1,file_count,job.activeMode());
    row(3,text);
#ifdef HSM_V4_OTA
    row(4,confirm?"Tap back":"Tap next");
    row(5,confirm?"Hold to install":"Hold to review");
#else
    row(4,confirm?"Down back":"Down next");
    row(5,confirm?"Hold to install":"Press to review");
#endif
  } else {
    job.status(text,local);
    size_t len=strlen(text);
    if (scroll>=len) scroll=0;
    for (unsigned i=0;i<3 && scroll<len;i++,scroll+=16) {
      char part[17]; snprintf(part,sizeof(part),"%.16s",text+scroll); row(i+2,part);
    }
    row(5,job.result()?"Tap to return":"hsm cancel");
  }
  display.endFrame();
}
