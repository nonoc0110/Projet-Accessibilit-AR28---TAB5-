// ============================================================================
//  CPLab_Maint  -  Tab5 maintenance node (M1..M4)
//
//  Vibration sensor sampled at 1 kHz (esp_timer). Every second:
//    activity = max(transitions/s, % time active)   (digital DO)
//    or RMS of the AC part of the signal            (analog AO, if wired)
//  State machine with confirmation delays:
//    OFF       activity < th_off
//    ABNORMAL  activity > th_high   (excessive)  or  std/mean > CV_ABNORMAL (irregular)
//    RUN       otherwise
//  Publishes   cplab/maint/mN/state  (retained, on change + every 5 s)
//              cplab/maint/mN/ack    (operator acknowledgement)
//  Listens     cplab/maint/mN/stats  (from Node-RED: breakdowns 24 h / 7 days,
//                                     MTBF/MTTR, next preventive / curative action)
//  Remote      cplab/cmd/maint-mN/action {"cmd":"learn"|"thresholds"|"sim_fault"|"sim_stop"|"sim_end"}
// ============================================================================
#include "cplab_common.h"
#include "esp_timer.h"

// Declared before the first function (Arduino auto-prototypes are inserted there)
enum State { S_RUN, S_OFF, S_ABN };

const String KEY = "m" + String(MACHINE_NUM);
const String DEV = "maint-" + KEY;

// ---------------------------------------------------------------- sampling -
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t sEdges = 0, sActive = 0, sTotal = 0;
volatile double sSum = 0, sSum2 = 0;
volatile int lastLevel = 0;
// 100 ms digital windows: catch short disturbances missed by 1 s averages.
volatile uint16_t vibWindowTotal = 0, vibWindowActive = 0;
volatile uint8_t vibLowWindows = 0;
volatile bool vibPulsePending = false;
// A 100 ms window with <95% active samples counts as disturbed.
constexpr uint8_t VIB_MIN_ACTIVE_PERCENT = 95;
constexpr uint8_t VIB_CONSECUTIVE_WINDOWS = 2;

void sampleCb(void*) {          // esp_timer task context
  int lv = digitalRead(VIB_PIN);
  int active = VIB_ACTIVE_LOW ? !lv : lv;
  int a = (VIB_AO_PIN >= 0) ? analogRead(VIB_AO_PIN) : 0;
  portENTER_CRITICAL(&mux);
  if (lv != lastLevel) { sEdges++; lastLevel = lv; }
  sActive += active;
  sTotal++;
  // Digital input only; analog sensors need a different detector.
  if (VIB_AO_PIN < 0) {
    vibWindowActive += active;
    vibWindowTotal++;
    if (vibWindowTotal >= 100) {
      bool low = (uint32_t)vibWindowActive * 100U <
                 (uint32_t)VIB_MIN_ACTIVE_PERCENT * vibWindowTotal;
      if (low) {
        if (vibLowWindows < VIB_CONSECUTIVE_WINDOWS) vibLowWindows++;
        if (vibLowWindows >= VIB_CONSECUTIVE_WINDOWS) vibPulsePending = true;
      } else vibLowWindows = 0;
      vibWindowTotal = vibWindowActive = 0;
    }
  }
  sSum += a; sSum2 += (double)a * a;
  portEXIT_CRITICAL(&mux);
}

// ---------------------------------------------------------------- state ----
const char* ST_CODE[3] = {"RUN", "OFF", "ABNORMAL"};
const char* ST_FR[3]   = {"EN MARCHE", "ARRET", "ANOMALIE"};
const uint16_t ST_COL[3] = {ui::GREEN, ui::GREY, ui::RED};

State state = S_OFF, pending = S_OFF;
int pendingCnt = 0;
String reason = "";
uint32_t sinceMs = 0, abnBoot = 0;
float activity = 0, ratio = 0, cv = 0;
float hist[60] = {0}; int histI = 0;
float thOff = TH_OFF_DEFAULT, thHigh = TH_HIGH_DEFAULT;

int simMode = 0; uint32_t simUntil = 0;           // 1 = fault, 2 = stop
int learnLeft = 0; float learnBuf[10];

// stats from Node-RED
int bDay = -1, bWeek = -1;
float mtbf = -1, mttr = -1;
String prevDate, prevTask, curDate, curTask;

Preferences prefs;
// Accessibility settings saved separately from vibration thresholds.
bool aEnglish = false, aContrast = false, aSound = true, aSimple = false;
int aBrightness = 150, aFont = 1;
bool settingsPage = false;
const char* tr(const char* fr, const char* en) { return aEnglish ? en : fr; }
void alertTone(int hz, int ms) { if (aSound) M5.Speaker.tone(hz, ms); }
void loadAccess() {
  aEnglish = prefs.getBool("en", false);
  aContrast = prefs.getBool("contrast", false);
  aSound = prefs.getBool("sound", true);
  aSimple = prefs.getBool("simple", false);
  aBrightness = prefs.getInt("bright", 150);
  aFont = prefs.getInt("font", 1);
  if (aBrightness != 25 && aBrightness != 150 && aBrightness != 255) aBrightness = 150;
  if (aFont < 0 || aFont > 2) aFont = 1;
  M5.Display.setBrightness(aBrightness);
}
void saveAccess() {
  prefs.putBool("en", aEnglish); prefs.putBool("contrast", aContrast);
  prefs.putBool("sound", aSound); prefs.putBool("simple", aSimple);
  prefs.putInt("bright", aBrightness); prefs.putInt("font", aFont);
  M5.Display.setBrightness(aBrightness);
  cp::requestRedraw = true;
}
uint16_t pageBg() { return aContrast ? ui::INK : ui::BG; }
uint16_t pagePanel() { return aContrast ? ui::c565(35, 48, 61) : ui::PANEL; }
uint16_t pageText() { return aContrast ? ui::WHITE : ui::INK; }
float fontFactor() { return aFont == 0 ? 0.85f : (aFont == 2 ? 1.25f : 1.0f); }
uint32_t lastPub = 0;
// Accessible fault lifecycle: acknowledgement does not clear a physical fault.
bool faultAcknowledged = false;
bool faultResolvedNotice = false;
uint32_t lastFaultBeep = 0;
// Separate latched event: does not change the machine RUN/OFF/ABNORMAL state.
bool vibrationAlert = false;
bool vibrationAlertAck = false;
uint32_t vibrationAlertAt = 0;
uint32_t lastVibrationBeep = 0;
uint32_t stableStart = 0;
uint32_t lastDisturbance = 0;
bool vibrationArmed = false;
constexpr uint32_t VIB_STABLE_ARM_MS = 3000;
constexpr uint32_t VIB_STABLE_RESET_MS = 3000;


void publishState() {
  JsonDocument d;
  d["m"] = MACHINE_NUM; d["id"] = KEY; d["name"] = MACHINE_NAME;
  d["state"] = ST_CODE[state];
  d["reason"] = reason;
  d["activity"] = roundf(activity * 10) / 10.0f;
  d["ratio"] = roundf(ratio * 100) / 100.0f;
  d["cv"] = roundf(cv * 100) / 100.0f;
  d["th_off"] = thOff; d["th_high"] = thHigh;
  d["since_s"] = (millis() - sinceMs) / 1000;
  d["abn_boot"] = abnBoot;
  d["sim"] = simMode != 0;
  d["vibration_alert"] = vibrationAlert;
  d["vibration_ack"] = vibrationAlertAck;
  d["vibration_event_ms"] = vibrationAlertAt;
  cp::publishJson("maint/" + KEY + "/state", d, true);
  lastPub = millis();
}

void setState(State s, const String& why) {
  bool wasFault = (state == S_ABN);
  state = s; reason = why; sinceMs = millis();
  if (wasFault && s != S_ABN) faultResolvedNotice = true;
  if (s == S_ABN) {
    abnBoot++;
    faultAcknowledged = false;
    faultResolvedNotice = false;
    lastFaultBeep = millis();
    alertTone(2600, 300);
  }
  publishState();
}

// Check the 100 ms pulse detector on every loop, not once per second.
void serviceVibrationPulse() {
  bool pulse;
  portENTER_CRITICAL(&mux);
  pulse = vibPulsePending;
  vibPulsePending = false;
  portEXIT_CRITICAL(&mux);
  uint32_t now = millis();
  // Only arm once the digital signal has been stable in its usual active state.
  // Do not arm during learning, fault/stop simulation or analog acquisition.
  bool eligible = (VIB_AO_PIN < 0 && learnLeft == 0 && simMode == 0);
  if (!eligible) { vibrationArmed = false; stableStart = 0; return; }
  if (pulse) {
    lastDisturbance = now;
    stableStart = 0;
    if (vibrationArmed && !vibrationAlert) {
      vibrationAlert = true;
      vibrationAlertAck = false;
      vibrationAlertAt = now;
      lastVibrationBeep = now;
      alertTone(2400, 250);
      publishState();
      cp::requestRedraw = true;
    }
    vibrationArmed = false;
  } else if (!vibrationArmed) {
    // Use the 1 s ratio as a coarse check that the baseline is back to normal.
    if (ratio >= 0.98f && (now - lastDisturbance) >= VIB_STABLE_RESET_MS) {
      if (!stableStart) stableStart = now;
      if (now - stableStart >= VIB_STABLE_ARM_MS) vibrationArmed = true;
    } else stableStart = 0;
  }
}

void evaluate() {                 // called every second
  uint32_t e, a, n; double sum, sum2;
  portENTER_CRITICAL(&mux);
  e = sEdges; a = sActive; n = sTotal; sum = sSum; sum2 = sSum2;
  sEdges = sActive = sTotal = 0; sSum = sSum2 = 0;
  portEXIT_CRITICAL(&mux);
  if (!n) return;

  ratio = (float)a / n;
  if (VIB_AO_PIN >= 0) {
    double mean = sum / n;
    activity = sqrt(fmax(0.0, sum2 / n - mean * mean)) / 10.0;      // AC RMS (ADC counts / 10)
  } else {
    float tps = e * 1000.0f / n;                                      // transitions per second
    activity = fmaxf(tps, ratio * 100.0f);
  }
  // training simulation overrides the measure
  if (simMode && millis() > simUntil) simMode = 0;
  if (simMode == 1) activity = thHigh * (1.4f + random(0, 60) / 100.0f);
  if (simMode == 2) activity = 0;

  hist[histI] = activity; histI = (histI + 1) % 60;

  // irregularity over the last 10 s
  float m = 0, v = 0;
  for (int i = 1; i <= 10; i++) m += hist[(histI - i + 60) % 60];
  m /= 10;
  for (int i = 1; i <= 10; i++) { float d = hist[(histI - i + 60) % 60] - m; v += d * d; }
  cv = m > 0.01f ? sqrtf(v / 10) / m : 0;

  // learning
  if (learnLeft > 0) {
    learnBuf[10 - learnLeft] = activity;
    if (--learnLeft == 0) {
      float mm = 0, sd = 0;
      for (float x : learnBuf) mm += x;
      mm /= 10;
      for (float x : learnBuf) sd += (x - mm) * (x - mm);
      sd = sqrtf(sd / 10);
      thOff = fmaxf(0.5f, 0.25f * mm);
      thHigh = fmaxf(mm + 5.0f, 2.0f * mm + 3.0f * sd);
      prefs.putFloat("thOff", thOff); prefs.putFloat("thHigh", thHigh);
      cp::requestRedraw = true;
    }
  }

  // candidate state
  State cand; String why;
  if (activity < thOff) { cand = S_OFF; why = ""; }
  else if (activity > thHigh) { cand = S_ABN; why = "Vibrations excessives"; }
  else if (cv > CV_ABNORMAL && m > thOff) { cand = S_ABN; why = "Vibrations irregulieres"; }
  else { cand = S_RUN; why = ""; }

  if (cand == state) { pendingCnt = 0; return; }
  if (cand != pending) { pending = cand; pendingCnt = 0; }
  pendingCnt++;
  int need = cand == S_OFF ? OFF_CONFIRM_S : cand == S_ABN ? ABN_CONFIRM_S : 2;
  if (pendingCnt >= need) { pendingCnt = 0; setState(cand, why); }
}

// ---------------------------------------------------------------- MQTT -----
void onMsg(const String& t, const String& p) {
  if (t != cp::topic("maint/" + KEY + "/stats")) return;
  JsonDocument d;
  if (deserializeJson(d, p)) return;
  bDay = d["day"] | -1;
  bWeek = d["week"] | -1;
  mtbf = d["mtbf_h"].isNull() ? -1 : d["mtbf_h"].as<float>();
  mttr = d["mttr_min"].isNull() ? -1 : d["mttr_min"].as<float>();
  prevDate = (const char*)(d["next_prev"]["date"] | "");
  prevTask = (const char*)(d["next_prev"]["task"] | "");
  curDate = (const char*)(d["next_cur"]["date"] | "");
  curTask = (const char*)(d["next_cur"]["task"] | "");
}
void onSub() { cp::subscribe("maint/" + KEY + "/stats"); publishState(); }
void onAct(JsonDocument& d) {
  String c = d["cmd"] | "";
  if (c == "learn") learnLeft = 10;
  else if (c == "thresholds") {
    thOff = d["off"] | thOff; thHigh = d["high"] | thHigh;
    prefs.putFloat("thOff", thOff); prefs.putFloat("thHigh", thHigh);
  }
  else if (c == "sim_fault") { simMode = 1; simUntil = millis() + (uint32_t)(d["duration"] | 20) * 1000; }
  else if (c == "sim_stop")  { simMode = 2; simUntil = millis() + (uint32_t)(d["duration"] | 20) * 1000; }
  else if (c == "sim_end")   simMode = 0;
}

void acknowledge() {
  JsonDocument d;
  d["id"] = KEY; d["by"] = "operateur"; d["state"] = ST_CODE[state];
  cp::publishJson("maint/" + KEY + "/ack", d);
  if (state == S_ABN) faultAcknowledged = true;
  if (vibrationAlert) {
    vibrationAlert = false;
    vibrationAlertAck = true;
    vibrationArmed = false; // re-arm only after a stable baseline
    stableStart = 0;
    lastDisturbance = millis();
    publishState();
  }
  else faultResolvedNotice = false;
  // Never clear simulation or physical fault just by acknowledging.
  alertTone(1600, 80);
  cp::requestRedraw = true;
}

// ---------------------------------------------------------------- UI -------
ui::Button bAck   = {20, 612, 295, 88, "Acquitter", ui::BLUE};
ui::Button bLearn = {335, 612, 295, 88, "Apprendre normal", ui::MUTED};
ui::Button bFault = {650, 612, 295, 88, "Simuler panne", ui::RED};
ui::Button bStop  = {965, 612, 295, 88, "Simuler arret", ui::GREY};
ui::Button bOptions = {780, 12, 110, 48, "OPTIONS", ui::BLUE};
ui::Button bBack = {30, 625, 260, 70, "RETOUR", ui::BLUE};
ui::Button bLang = {45, 135, 360, 95, "", ui::BLUE};
ui::Button bContrast = {460, 135, 360, 95, "", ui::BLUE};
ui::Button bSound = {875, 135, 360, 95, "", ui::BLUE};
ui::Button bLight = {45, 285, 360, 95, "", ui::BLUE};
ui::Button bFont = {460, 285, 360, 95, "", ui::BLUE};
ui::Button bSimple = {875, 285, 360, 95, "", ui::BLUE};
ui::Button bProfiles = {45,400,360,65,"Profils",ui::BLUE};
bool profilePage=false;
bool guidePage=false;
int guideStep=0;
ui::Button bGuide={455,400,360,90,"Guide",ui::BLUE};
ui::Button bNext={660,510,580,120,"Suivant",ui::BLUE};
ui::Button bGuideBack={40,510,580,120,"Retour",ui::BLUE};
void drawGuide(){
 M5.Display.fillScreen(pageBg());
 cp::drawHeader(tr("GUIDE INTERVENTION","INTERVENTION GUIDE"),"CP Lab 400");
 const char* fr[]={"Mettre en securite selon la procedure du site.","Verifier la fixation du capteur.","Faire controler le convoyeur par une personne habilitee.","Signaler le resultat au responsable."};
 const char* en[]={"Follow site safety and isolation procedures.","Check sensor mounting.","Have authorised staff inspect the conveyor.","Report findings to the supervisor."};
 ui::text(String(guideStep+1)+" / 4",640,150,&fonts::FreeSansBold24pt7b,pageText(),pageBg(),middle_center);
 ui::text(aEnglish?en[guideStep]:fr[guideStep],640,320,&fonts::FreeSansBold18pt7b,pageText(),pageBg(),middle_center);
 bNext.label=guideStep==3?tr("Terminer","Finish"):tr("Suivant","Next"); bNext.draw();
 bGuideBack.label=tr("Retour","Back"); bGuideBack.draw(); cp::lastLink=-1;
}
ui::Button profiles[6] = {
 {40,145,580,115,"Standard",ui::BLUE},{660,145,580,115,"Malvoyant",ui::BLUE},
 {40,280,580,115,"Daltonien",ui::BLUE},{660,280,580,115,"Malentendant",ui::BLUE},
 {40,415,580,115,"Motricite reduite",ui::BLUE},{660,415,580,115,"Personnalise",ui::BLUE}
};
void applyProfile(int i) {
 if(i==5) return;
 aFont=(i==1 || i==4)?2:1;
 aContrast=(i==1 || i==2 || i==3);
 aSound=i!=3; aSimple=i==4;
 aBrightness=i==1?255:150;
 saveAccess();
}
String sigS, sigG, sigR;

void drawSettings() {
  if(guidePage){drawGuide();return;}
  M5.Display.fillScreen(pageBg());
  cp::drawHeader(tr("Accessibilite - maintenance", "Accessibility - maintenance"), "CP Lab 400");
  if(profilePage) {
    const char* labels[]={tr("Standard","Standard"),tr("Malvoyant","Low vision"),tr("Daltonien","Color vision"),tr("Malentendant","Hearing support"),tr("Mode gants","Glove mode"),tr("Personnalise","Custom")};
    for(int i=0;i<6;i++){profiles[i].label=labels[i]; profiles[i].draw();}
    bBack.label=tr("RETOUR","BACK"); bBack.draw(); cp::lastLink=-1; return;
  }
  uint16_t bg = pagePanel(), fg = pageText();
  M5.Display.fillRoundRect(24, 95, 1230, 490, 12, bg);
  bLang.label = aEnglish ? "English" : "Francais";
  bContrast.label = aContrast ? tr("Contraste : OUI", "Contrast: ON") : tr("Contraste : NON", "Contrast: OFF");
  bSound.label = aSound ? tr("Son : OUI", "Sound: ON") : tr("Son : NON", "Sound: OFF");
  bLight.label = aBrightness == 25 ? tr("Luminosite : faible", "Brightness: low") : aBrightness == 150 ? tr("Luminosite : moyenne", "Brightness: medium") : tr("Luminosite : forte", "Brightness: high");
  bFont.label = aFont == 0 ? tr("Texte : petit", "Text: small") : aFont == 1 ? tr("Texte : normal", "Text: normal") : tr("Texte : grand", "Text: large");
  bSimple.label = aSimple ? tr("Mode simple : OUI", "Simple mode: ON") : tr("Mode simple : NON", "Simple mode: OFF");
  bLang.draw(); bContrast.draw(); bSound.draw(); bLight.draw(); bFont.draw(); bSimple.draw();
  bProfiles.label=tr("Profils","Profiles"); bProfiles.draw();
  bGuide.label=tr("Guide intervention","Intervention guide"); bGuide.draw();
  ui::text(tr("Les alarmes visuelles restent actives meme sans son.", "Visual alarms remain active when sound is off."),
           55, 510, &fonts::FreeSans12pt7b, fg, bg, top_left, fontFactor());
  bBack.label = tr("RETOUR", "BACK"); bBack.draw();
  cp::lastLink = -1;
}
void refreshAccess() { saveAccess(); drawSettings(); }


String dur(uint32_t s) {
  char b[32];
  if (s < 3600) snprintf(b, sizeof b, "%u min %02u s", (unsigned)(s / 60), (unsigned)(s % 60));
  else snprintf(b, sizeof b, "%u h %02u min", (unsigned)(s / 3600), (unsigned)((s % 3600) / 60));
  return b;
}

void drawStatic() {
  M5.Display.fillScreen(pageBg());
  cp::drawHeader("Machine " + String(MACHINE_NUM) + " - " MACHINE_NAME, tr("Maintenance", "Maintenance"));
  bOptions.draw();
  bAck.label = tr("Acquitter", "Acknowledge");
  bLearn.label = tr("Apprendre normal", "Learn normal");
  bFault.label = tr("Simuler panne", "Simulate fault");
  bStop.label = tr("Simuler arret", "Simulate stop");
  ui::panel(20, 348, 600, 244, tr("Niveau vibratoire (60 s)", "Vibration level (60 s)"));
  ui::panel(640, 92, 620, 500, tr("Historique et plan de maintenance", "History and maintenance plan"));
  if (aSimple) {
    bAck={20,595,600,115,tr("Acquitter","Acknowledge"),ui::BLUE};
    bLearn={650,595,610,115,tr("Apprendre normal","Learn normal"),ui::MUTED};
    bAck.draw(); bLearn.draw();
  } else { bAck={20,612,295,88,tr("Acquitter","Acknowledge"),ui::BLUE}; bLearn={335,612,295,88,tr("Apprendre normal","Learn normal"),ui::MUTED}; bAck.draw(); bLearn.draw(); bFault.draw(); bStop.draw(); }
  sigS = sigG = sigR = "";
}

void drawStatus() {
  uint32_t s = (millis() - sinceMs) / 1000;
  String sig = String(state) + reason + s + simMode + learnLeft + faultAcknowledged + faultResolvedNotice + vibrationAlert + vibrationAlertAck + (vibrationAlert && !vibrationAlertAck ? ((millis() / 500) % 2) : 0) + (state == S_ABN && !faultAcknowledged ? ((millis() / 500) % 2) : 0);
  if (sig == sigS) return;
  sigS = sig;
  uint16_t c = ST_COL[state];
  bool flash = state == S_ABN && !faultAcknowledged && ((millis() / 500) % 2 == 0);
  if (flash) c = ui::c565(125, 15, 15);
  if (vibrationAlert && state != S_ABN) c = ((millis() / 500) % 2) ? ui::AMBER : ui::c565(170, 85, 0);
  M5.Display.fillRoundRect(20, 92, 600, 240, 10, c);
  ui::text(vibrationAlert && state != S_ABN ? tr("VIBRATION DETECTEE", "VIBRATION DETECTED") :
           (aEnglish ? (state == S_RUN ? "RUNNING" : state == S_OFF ? "STOPPED" : "FAULT") : ST_FR[state]),
           320, 170, &fonts::FreeSansBold24pt7b, ui::WHITE, c, middle_center, 0.9f * fontFactor());
  ui::text(String(tr("depuis ", "for ")) + dur(s), 320, 240,
           &fonts::FreeSansBold12pt7b, ui::WHITE, c, middle_center, fontFactor());
  String info = reason;
  if (aEnglish && info == "Vibrations excessives") info = "Excessive vibration";
  if (aEnglish && info == "Vibrations irregulieres") info = "Irregular vibration";
  if (simMode) info = String(tr("SIMULATION ", "SIMULATION ")) + String(simMode == 1 ? tr("panne", "fault") : tr("arret", "stop"));
  if (learnLeft) info = String(tr("Apprentissage... ", "Learning... ")) + String(learnLeft) + " s";
  if (state == S_ABN) {
    info = faultAcknowledged ? tr("PANNE ACQUITTEE - DEFAUT PRESENT", "ACKNOWLEDGED - FAULT ACTIVE")
                             : tr("ALERTE VIBRATION - A ACQUITTER", "VIBRATION ALERT - ACK REQUIRED");
  } else if (faultResolvedNotice) {
    info = tr("DEFAUT DISPARU - ETAT ACTUEL", "FAULT CLEARED - CURRENT STATE");
  }
  if (vibrationAlert && state != S_ABN)
    info = tr("MACHINE EN MARCHE - A ACQUITTER", "MACHINE RUNNING - ACK REQUIRED");
  else if (vibrationAlertAck && state != S_ABN)
    info = tr("Vibration acquittee - etat machine inchange", "Vibration acknowledged - machine state unchanged");
  if (info.length()) ui::text(info, 320, 290, &fonts::FreeSans12pt7b, ui::WHITE, c, middle_center, fontFactor());
}

void drawGauge() {
  String sig = String(histI) + thOff + thHigh;
  if (sig == sigG) return;
  sigG = sig;
  int gx = 40, gy = 400, gw = 560, gh = 140;
  M5.Display.fillRect(gx - 10, gy - 10, gw + 20, gh + 50, ui::PANEL);
  float vmax = fmaxf(thHigh * 1.6f, 1.0f);
  for (int i = 0; i < 60; i++) if (hist[i] * 1.0f > vmax) vmax = hist[i];
  auto Y = [&](float v) { return gy + gh - (int)(v / vmax * gh); };
  M5.Display.fillRect(gx, Y(vmax), gw, Y(thHigh) - Y(vmax), ui::c565(250, 225, 225));
  M5.Display.drawFastHLine(gx, Y(thHigh), gw, ui::RED);
  M5.Display.drawFastHLine(gx, Y(thOff), gw, ui::GREY);
  M5.Display.drawRect(gx, gy, gw, gh, ui::LINE);
  int px = -1, py = 0;
  for (int i = 0; i < 60; i++) {
    float v = hist[(histI + i) % 60];
    int x = gx + i * gw / 59, y = Y(v);
    if (px >= 0) { M5.Display.drawLine(px, py, x, y, ui::BLUE); M5.Display.drawLine(px, py + 1, x, y + 1, ui::BLUE); }
    px = x; py = y;
  }
  char b[64];
  snprintf(b, sizeof b, aEnglish ? "Activity %.1f   thresholds %.1f / %.1f   irregular %.2f" : "Activite %.1f   seuils %.1f / %.1f   irreg. %.2f", activity, thOff, thHigh, cv);
  ui::text(b, gx, gy + gh + 12, &fonts::FreeSans9pt7b, ui::INK, ui::PANEL);
}

void drawRight() {
  String sig = String(bDay) + bWeek + mtbf + mttr + prevDate + prevTask + curDate + curTask + abnBoot;
  if (sig == sigR) return;
  sigR = sig;
  int x = 660, y = 140;
  M5.Display.fillRect(650, 136, 600, 446, ui::PANEL);
  // two big counters
  const char* lab[2] = {tr("Pannes 24 h", "Faults 24 h"), tr("Pannes 7 jours", "Faults 7 days")};
  int val[2] = {bDay, bWeek};
  for (int i = 0; i < 2; i++) {
    int bx = x + i * 295;
    M5.Display.fillRoundRect(bx, y, 280, 130, 10, ui::BG);
    ui::text(lab[i], bx + 16, y + 14, &fonts::FreeSans12pt7b, ui::MUTED, ui::BG);
    uint16_t c = val[i] > 0 ? ui::RED : ui::INK;
    ui::text(val[i] < 0 ? String("--") : String(val[i]), bx + 140, y + 82, &fonts::Font7, c, ui::BG, middle_center, 1.2f);
  }
  y += 150;
  char b[64];
  snprintf(b, sizeof b, "MTBF %s   MTTR %s   (anomalies depuis demarrage: %u)",
           mtbf < 0 ? "--" : (String(mtbf, 1) + " h").c_str(), mttr < 0 ? "--" : (String(mttr, 1) + " min").c_str(), (unsigned)abnBoot);
  ui::text(b, x, y, &fonts::FreeSans9pt7b, ui::MUTED, ui::PANEL);
  y += 36;
  // planned actions
  M5.Display.fillRoundRect(x, y, 575, 110, 10, ui::c565(225, 240, 250));
  ui::text(tr("Prochaine action preventive", "Next preventive action"), x + 16, y + 12, &fonts::FreeSans12pt7b, ui::BLUE, ui::c565(225, 240, 250));
  ui::text(prevDate.length() ? prevDate : String(tr("non planifiee", "not scheduled")), x + 16, y + 46, &fonts::FreeSansBold12pt7b, ui::INK, ui::c565(225, 240, 250));
  ui::text(prevTask, x + 16, y + 78, &fonts::FreeSans12pt7b, ui::INK, ui::c565(225, 240, 250));
  y += 126;
  M5.Display.fillRoundRect(x, y, 575, 110, 10, ui::c565(252, 236, 220));
  ui::text(tr("Prochaine action curative", "Next corrective action"), x + 16, y + 12, &fonts::FreeSans12pt7b, ui::c565(170, 90, 10), ui::c565(252, 236, 220));
  ui::text(curDate.length() ? curDate : String(tr("aucune", "none")), x + 16, y + 46, &fonts::FreeSansBold12pt7b, ui::INK, ui::c565(252, 236, 220));
  ui::text(curTask, x + 16, y + 78, &fonts::FreeSans12pt7b, ui::INK, ui::c565(252, 236, 220));
}

void drawAll() { drawStatic(); drawStatus(); drawGauge(); drawRight(); }

// ---------------------------------------------------------------- setup ----
void setup() {
  cp::initDisplay();
  prefs.begin("cplab", false);
  thOff = prefs.getFloat("thOff", TH_OFF_DEFAULT);
  thHigh = prefs.getFloat("thHigh", TH_HIGH_DEFAULT);
  loadAccess();

  pinMode(VIB_PIN, INPUT_PULLUP);
  lastLevel = digitalRead(VIB_PIN);
  if (VIB_AO_PIN >= 0) pinMode(VIB_AO_PIN, INPUT);
  esp_timer_create_args_t ta = {};
  ta.callback = sampleCb;
  ta.name = "vib";
  esp_timer_handle_t th;
  esp_timer_create(&ta, &th);
  esp_timer_start_periodic(th, 1000);           // 1 kHz
  sinceMs = millis();

  cp::onMessage = onMsg; cp::onSubscribe = onSub; cp::onAction = onAct;
  cp::begin(DEV, "maint", "maint", "Machine " + String(MACHINE_NUM) + " " MACHINE_NAME);
  drawAll();
}

void loop() {
  M5.update();
  cp::loop();

  static uint32_t lastEval = 0;
  if (millis() - lastEval >= 1000) { lastEval = millis(); evaluate(); }
  serviceVibrationPulse();
  if (millis() - lastPub > 5000) publishState();
  // Periodic audible reminder only for a new, unacknowledged fault.
  if (state == S_ABN && !faultAcknowledged && aSound && millis() - lastFaultBeep > 10000) {
    lastFaultBeep = millis();
    alertTone(2600, 180);
  }

  if (vibrationAlert && !vibrationAlertAck && aSound && millis() - lastVibrationBeep > 10000) {
    lastVibrationBeep = millis();
    alertTone(2400, 180);
  }

  auto t = M5.Touch.getDetail();
  if (t.wasPressed()) {
    alertTone(1400,35);
    if (cp::overlayTouch()) {}
    else if (settingsPage) {
      if(guidePage){
        if(bGuideBack.contains(t.x,t.y)){if(guideStep>0) --guideStep; else guidePage=false; drawSettings();}
        else if(bNext.contains(t.x,t.y)){if(guideStep<3) ++guideStep; else guidePage=false; drawSettings();}
      } else if(profilePage) {
        if(bBack.contains(t.x,t.y)) {profilePage=false; drawSettings();}
        else for(int i=0;i<6;i++) if(profiles[i].contains(t.x,t.y)){applyProfile(i); profilePage=false; drawSettings(); break;}
      } else if(bGuide.contains(t.x,t.y)){guidePage=true;guideStep=0;drawSettings();} else if(bProfiles.contains(t.x,t.y)){profilePage=true; drawSettings();}
      else if (bBack.contains(t.x, t.y)) { settingsPage = false; cp::requestRedraw = true; }
      else if (bLang.contains(t.x, t.y)) { aEnglish = !aEnglish; refreshAccess(); }
      else if (bContrast.contains(t.x, t.y)) { aContrast = !aContrast; refreshAccess(); }
      else if (bSound.contains(t.x, t.y)) { aSound = !aSound; refreshAccess(); }
      else if (bLight.contains(t.x, t.y)) { aBrightness = aBrightness == 25 ? 150 : aBrightness == 150 ? 255 : 25; refreshAccess(); }
      else if (bFont.contains(t.x, t.y)) { aFont = (aFont + 1) % 3; refreshAccess(); }
      else if (bSimple.contains(t.x, t.y)) { aSimple = !aSimple; refreshAccess(); }
    }
    else if (bOptions.contains(t.x, t.y)) { settingsPage = true; drawSettings(); }
    else if (bAck.contains(t.x, t.y)) acknowledge();
    else if (bLearn.contains(t.x, t.y)) learnLeft = 10;
    else if (!aSimple && bFault.contains(t.x, t.y)) { simMode = 1; simUntil = millis() + 20000; }
    else if (!aSimple && bStop.contains(t.x, t.y))  { simMode = 2; simUntil = millis() + 20000; }
  }

  if (!settingsPage) cp::service();
  if (cp::requestRedraw) { cp::requestRedraw = false; if (settingsPage) drawSettings(); else drawAll(); }
  static uint32_t lastUi = 0;
  if (!settingsPage && cp::canDraw() && millis() - lastUi > 500) { lastUi = millis(); drawStatus(); drawGauge(); drawRight(); }
}
