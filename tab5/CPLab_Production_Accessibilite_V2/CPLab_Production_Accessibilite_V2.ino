
#include "cplab_common.h"
#include <Preferences.h>

// ============================================================
// CPLab - Interface de production M5Stack Tab5
// Accessibilite : taille du texte, contraste, alertes
// ============================================================

struct St {
  bool known = false, online = false;
  uint32_t count = 0, cycle = 0;
  float cadence = 0;
  String name, kanban = "UNKNOWN", state = "";
} st[4];

const char* COL_NAME[5] = {
  "RED", "GREEN", "BLUE", "BLACK", "UNKNOWN"
};

const char* COL_FR[5] = {
  "Rouge", "Vert", "Bleu", "Noir", "Inconnu"
};

const uint16_t COL_UI[5] = {
  ui::RED, ui::GREEN, ui::BLUE, ui::INK, ui::GREY
};

uint32_t colCnt[5] = {0};
uint32_t target[4] = {0};

String ofName = "--";
float taktS = 0;
int wipMax = WIP_MAX_DEFAULT;

const char* DEV_OF[4] = {
  "prod-st1", "prod-st2", "prod-st3", "prod-color"
};

// ============================================================
// ACCESSIBILITE
// ============================================================

uint8_t niveauTexte = 1;
bool contrasteFort = false;
bool sonActif = true; // Mode sonore active au demarrage
Preferences prefs;
bool anglais = false;
const char* tr(const char* fr, const char* en) { return anglais ? en : fr; }
uint8_t luminosite = 255; // 25, 150 ou 255

bool prefsDirty = false;
uint32_t prefsChanged = 0;
void sauvegarderAccessibilite();

void reglerLuminosite(uint8_t valeur) {
  luminosite = valeur;
  M5.Display.setBrightness(luminosite);
  sauvegarderAccessibilite();
}


void sauvegarderAccessibilite() {
  prefsDirty = true;
  prefsChanged = millis();
}

void enregistrerSiNecessaire() {
  if (!prefsDirty || millis() - prefsChanged < 2000) return;
  prefsDirty = false;
  Serial.println("NVS debut");
  prefs.putUChar("lum", luminosite);
  prefs.putUChar("texte", niveauTexte);
  prefs.putBool("contraste", contrasteFort);
  prefs.putBool("son", sonActif);
  prefs.putBool("anglais", anglais);
  Serial.println("NVS fin");
}


const float ECHELLE[3] = {
  1.0f, 1.12f, 1.24f
};

float echelle() {
  return ECHELLE[niveauTexte];
}

uint16_t fond() {
  return contrasteFort ? ui::INK : ui::BG;
}

uint16_t panneau() {
  return contrasteFort ? ui::INK : ui::PANEL;
}

uint16_t encre() {
  return contrasteFort ? ui::WHITE : ui::INK;
}

uint16_t secondaire() {
  return contrasteFort ? ui::WHITE : ui::MUTED;
}

uint16_t contour() {
  return contrasteFort ? ui::WHITE : ui::LINE;
}

// ============================================================
// NOTIFICATIONS VISUELLES ET SONORES
// ============================================================

String notification = "";
bool notificationErreur = false;
bool confirmationQualite = false;

// Historique volatile : les cinq derniers essais d'envoi MQTT.
// Temps = duree depuis le demarrage (pas une horloge civile).
struct EntreeAlerte {
  String type;
  bool envoye;
  uint32_t secondes;
};
EntreeAlerte historique[5];
uint8_t nbHistorique = 0;
bool historiqueOuvert = false;

// Etat des seuils WIP (un etat par intervalle entre postes).
bool wipDepasse[3] = {false, false, false};
// Aucune alerte avant d'avoir recu un OF avec sa limite WIP.
bool limiteWipRecue = false;


void ajouterHistorique(const char* type, bool envoye) {
  for (int i = 4; i > 0; --i) historique[i] = historique[i - 1];
  historique[0].type = strcmp(type, "quality") == 0
                         ? "Alerte qualite" :
                         strcmp(type, "supervisor") == 0
                         ? "Appel superviseur" : String(type);
  historique[0].envoye = envoye;
  historique[0].secondes = millis() / 1000;
  if (nbHistorique < 5) ++nbHistorique;
}

const int HIST_X = 230, HIST_Y = 125;
const int HIST_W = 820, HIST_H = 470;
const int HIST_CLOSE_X = 500, HIST_CLOSE_Y = 515;
const int HIST_CLOSE_W = 280, HIST_CLOSE_H = 65;

void afficherHistorique() {
  if (!historiqueOuvert) return;
  M5.Display.fillRoundRect(HIST_X - 6, HIST_Y - 6,
                            HIST_W + 12, HIST_H + 12, 18, ui::INK);
  M5.Display.fillRoundRect(HIST_X, HIST_Y, HIST_W, HIST_H, 14, ui::PANEL);
  M5.Display.fillRoundRect(HIST_X, HIST_Y, HIST_W, 75, 14, ui::BLUE);
  M5.Display.fillRect(HIST_X, HIST_Y + 55, HIST_W, 20, ui::BLUE);
  ui::text(tr("HISTORIQUE DES ALERTES", "ALERT HISTORY"), 640, HIST_Y + 38,
           &fonts::FreeSansBold18pt7b, ui::WHITE, ui::BLUE, middle_center);
  if (nbHistorique == 0) {
    ui::text(tr("Aucune alerte depuis le demarrage", "No alerts since startup"), 640, 325,
             &fonts::FreeSansBold12pt7b, ui::INK, ui::PANEL, middle_center);
  } else {
    for (int i = 0; i < nbHistorique; ++i) {
      int y = 225 + i * 55;
      uint32_t sec = historique[i].secondes;
      String temps = String(sec / 60) + "m " + String(sec % 60) + "s";
      ui::text(temps, 265, y, &fonts::FreeSans12pt7b,
               ui::INK, ui::PANEL, middle_left);
      ui::text(historique[i].type, 425, y, &fonts::FreeSans12pt7b,
               ui::INK, ui::PANEL, middle_left);
      ui::text(historique[i].envoye ? tr("Envoye", "Sent") : tr("Echec MQTT", "MQTT failure"), 1000, y,
               &fonts::FreeSansBold12pt7b,
               historique[i].envoye ? ui::GREEN : ui::RED,
               ui::PANEL, middle_right);
    }
  }
  M5.Display.fillRoundRect(HIST_CLOSE_X, HIST_CLOSE_Y,
                            HIST_CLOSE_W, HIST_CLOSE_H, 10, ui::BLUE);
  ui::text(tr("Fermer", "Close"), HIST_CLOSE_X + HIST_CLOSE_W / 2,
           HIST_CLOSE_Y + HIST_CLOSE_H / 2,
           &fonts::FreeSansBold18pt7b, ui::WHITE, ui::BLUE, middle_center);
  ui::text(tr("Temps depuis demarrage - efface au redemarrage", "Time since startup - cleared on restart"), 640, 503,
           &fonts::FreeSans9pt7b, ui::INK, ui::PANEL, middle_center);
}

uint32_t andonUntil = 0;

// Fenetre modale : reste visible jusqu'au toucher du bouton Fermer.
const int NOTIF_X = 230, NOTIF_Y = 185;
const int NOTIF_W = 820, NOTIF_H = 350;
const int FERMER_X = 500, FERMER_Y = 425;
const int FERMER_W = 280, FERMER_H = 75;

// Confirmation avant publication de l'alerte qualite.
const int ANNULER_X = 350, CONFIRMER_X = 690;
const int CONFIRM_Y = 425, CONFIRM_W = 240, CONFIRM_H = 75;

void afficherConfirmationQualite() {
  if (!confirmationQualite) return;
  M5.Display.fillRoundRect(NOTIF_X - 6, NOTIF_Y - 6,
                            NOTIF_W + 12, NOTIF_H + 12, 18, ui::INK);
  M5.Display.fillRoundRect(NOTIF_X, NOTIF_Y,
                            NOTIF_W, NOTIF_H, 14, ui::PANEL);
  M5.Display.fillRoundRect(NOTIF_X, NOTIF_Y, NOTIF_W, 85, 14, ui::RED);
  M5.Display.fillRect(NOTIF_X, NOTIF_Y + 60, NOTIF_W, 25, ui::RED);
  ui::text(tr("CONFIRMER L'ALERTE QUALITE ?", "CONFIRM QUALITY ALERT?"), 640, NOTIF_Y + 43,
           &fonts::FreeSansBold18pt7b, ui::WHITE, ui::RED, middle_center);
  ui::text(tr("Envoyer une alerte au superviseur ?", "Send an alert to the supervisor?"), 640, NOTIF_Y + 172,
           &fonts::FreeSansBold18pt7b, ui::INK, ui::PANEL, middle_center);
  M5.Display.fillRoundRect(ANNULER_X, CONFIRM_Y,
                            CONFIRM_W, CONFIRM_H, 10, ui::GREY);
  ui::text(tr("Annuler", "Cancel"), ANNULER_X + CONFIRM_W / 2,
           CONFIRM_Y + CONFIRM_H / 2,
           &fonts::FreeSansBold18pt7b, ui::WHITE, ui::GREY, middle_center);
  M5.Display.fillRoundRect(CONFIRMER_X, CONFIRM_Y,
                            CONFIRM_W, CONFIRM_H, 10, ui::RED);
  ui::text(tr("Confirmer", "Confirm"), CONFIRMER_X + CONFIRM_W / 2,
           CONFIRM_Y + CONFIRM_H / 2,
           &fonts::FreeSansBold18pt7b, ui::WHITE, ui::RED, middle_center);
}

void afficherNotification() {
  if (notification.length() == 0) return;

  // Fond opaque : la fenetre reste lisible, meme en contraste eleve.
  M5.Display.fillRoundRect(NOTIF_X - 6, NOTIF_Y - 6,
                            NOTIF_W + 12, NOTIF_H + 12, 18, ui::INK);
  M5.Display.fillRoundRect(NOTIF_X, NOTIF_Y,
                            NOTIF_W, NOTIF_H, 14, ui::PANEL);

  uint16_t couleur = notificationErreur ? ui::RED : ui::BLUE;
  M5.Display.fillRoundRect(NOTIF_X, NOTIF_Y, NOTIF_W, 85, 14, couleur);
  M5.Display.fillRect(NOTIF_X, NOTIF_Y + 60, NOTIF_W, 25, couleur);

  ui::text(notificationErreur ? tr("ENVOI IMPOSSIBLE", "SEND FAILED") : tr("CONFIRMATION", "CONFIRMATION"),
           640, NOTIF_Y + 43, &fonts::FreeSansBold18pt7b,
           ui::WHITE, couleur, middle_center);

  ui::text(notification, 640, NOTIF_Y + 172,
           &fonts::FreeSansBold18pt7b,
           ui::INK, ui::PANEL, middle_center);

  M5.Display.fillRoundRect(FERMER_X, FERMER_Y,
                            FERMER_W, FERMER_H, 10, ui::BLUE);
  ui::text(tr("Fermer", "Close"), FERMER_X + FERMER_W / 2,
           FERMER_Y + FERMER_H / 2,
           &fonts::FreeSansBold18pt7b,
           ui::WHITE, ui::BLUE, middle_center);
}

void nouvelleNotification(const String& message, bool erreur) {
  notification = message;
  notificationErreur = erreur;
  Serial.println(message);
  cp::requestRedraw = true;
}

bool fermerNotificationSiTouche(int x, int y) {
  if (notification.length() == 0) return false;
  if (x >= FERMER_X && x < FERMER_X + FERMER_W &&
      y >= FERMER_Y && y < FERMER_Y + FERMER_H) {
    notification = "";
    cp::requestRedraw = true;
  }
  // Quand la fenetre est ouverte, ne pas actionner les boutons en dessous.
  return true;
}

// ============================================================
// SURVEILLANCE AUTOMATIQUE WIP
// ============================================================

void verifierWip() {
  if (!limiteWipRecue || wipMax <= 0) return;
  for (int i = 0; i < 3; ++i) {
    if (!st[i].known || !st[i + 1].known) {
      wipDepasse[i] = false;
      continue;
    }
    int64_t ecart = (int64_t)st[i].count - (int64_t)st[i + 1].count;
    bool depasse = ecart > wipMax;
    if (depasse && !wipDepasse[i]) {
      String nom = "WIP P" + String(i + 1) + "-P" + String(i + 2);
      ajouterHistorique(nom.c_str(), true);
      Serial.printf("ALERTE WIP postes %d-%d : %lld / limite %d\n",
                    i + 1, i + 2, (long long)ecart, wipMax);
      if (sonActif) M5.Speaker.tone(900, 350);
      // Ne pas remplacer une fenetre deja ouverte.
      if (notification.length() == 0 && !confirmationQualite && !historiqueOuvert) {
        nouvelleNotification(tr("WIP trop eleve P", "WIP too high S") + String(i + 1) + (anglais ? "-S" : "-P") +
                            String(i + 2) + " : " + String((int)ecart), true);
      }
    } else if (!depasse && wipDepasse[i]) {
      Serial.printf("WIP postes %d-%d revenu a la normale\n", i + 1, i + 2);
    }
    wipDepasse[i] = depasse;
  }
}

// ============================================================
// RECEPTION MQTT
// ============================================================

void onMsg(const String& t, const String& p) {
  String base = cp::topic("");

  if (!t.startsWith(base)) return;

  String rel = t.substring(base.length());

  if (rel.startsWith("status/")) {
    String id = rel.substring(7);

    for (int i = 0; i < 4; i++) {
      if (id == DEV_OF[i]) {
        st[i].online = (p == "online");
        cp::requestRedraw = true;
      }
    }
    return;
  }

  JsonDocument d;

  if (deserializeJson(d, p)) return;

  if (rel.startsWith("prod/st") &&
      rel.endsWith("/count")) {

    int n = rel.charAt(7) - '1';

    if (n < 0 || n > 3) return;

    st[n].known = true;
    st[n].count = d["count"] | 0;
    st[n].cycle = d["cycle_ms"] | 0;
    st[n].cadence = d["cadence"] | 0.0f;
    st[n].name = (const char*)(d["name"] | "");
    st[n].kanban =
      (const char*)(d["kanban"] | "UNKNOWN");
    st[n].state = (const char*)(d["state"] | "");
    verifierWip();

  } else if (rel == "prod/color/count") {

    for (int i = 0; i < 5; i++) {
      colCnt[i] = d[COL_NAME[i]] | 0;
    }

  } else if (rel == "prod/order") {

    ofName = (const char*)(d["of"] | "--");
    taktS = d["takt_s"] | 0.0f;
    wipMax = d["wip_max"] | WIP_MAX_DEFAULT;
    limiteWipRecue = true;

    for (int i = 0; i < 4; i++) {
      target[i] = d["qty"][COL_NAME[i]] | 0;
    }

    verifierWip();
    cp::requestRedraw = true;
  }
}

void onSub() {
  cp::subscribe("prod/+/count");
  cp::subscribe("prod/color/count");
  cp::subscribe("prod/order");
  cp::subscribe("status/+");
}

// ============================================================
// DIMENSIONS DE L'INTERFACE
// ============================================================

const int SY = 92;
const int SH = 230;
const int SW = 236;
const int GAP = 92;
const int SX0 = 24;

// ============================================================
// BOUTONS
// ============================================================

ui::Button bAndonSup = {
  24, 612, 260, 88,
  "Appel superviseur", ui::AMBER
};

ui::Button bAndonQual = {
  294, 612, 260, 88,
  "Alerte qualite", ui::RED
};

ui::Button bHistorique = {
  564, 612, 110, 88,
  "Mode", ui::BLUE
};

ui::Button bPlus = {
  684, 612, 100, 88,
  "A+", ui::GREEN
};

ui::Button bMoins = {
  794, 612, 100, 88,
  "A-", ui::AMBER
};

ui::Button bContraste = {
  904, 612, 170, 88,
  "Contraste", ui::BLUE
};

ui::Button bSon = {
  1084, 612, 172, 88,
  "Son ON", ui::GREEN
};

void dessinerBoutonSon() {
  bSon.label = sonActif ? tr("Son ON", "Sound ON") : tr("Son OFF", "Sound OFF");
  bSon.color = sonActif ? ui::GREEN : ui::GREY;
  bSon.draw();
}

// Mode tactile simplifie : grandes cibles, pages distinctes.
bool modeSimple = false;
bool reglagesSimples = false;
bool pageLuminosite = false;
bool pageLangue = false;
bool pageProfils = false;
ui::Button sProfils = {40, 105, 380, 48, "Profils", ui::BLUE};
ui::Button profils[6] = {
 {40,160,580,120,"Standard",ui::BLUE}, {660,160,580,120,"Malvoyant",ui::BLUE},
 {40,300,580,120,"Daltonien",ui::BLUE}, {660,300,580,120,"Malentendant",ui::BLUE},
 {40,440,580,120,"Motricite reduite",ui::BLUE}, {660,440,580,120,"Personnalise",ui::BLUE}
};
void appliquerProfil(int i) {
 if (i == 5) return;
 niveauTexte = (i == 1 || i == 4) ? 2 : 1;
 contrasteFort = (i == 1 || i == 2 || i == 3);
 sonActif = i != 3;
 reglerLuminosite(i == 1 ? 255 : 150);
 sauvegarderAccessibilite();
}

ui::Button sSup = {40, 160, 580, 165, "Appel superviseur", ui::AMBER};
ui::Button sQual = {660, 160, 580, 165, "Alerte qualite", ui::RED};
ui::Button sHist = {40, 355, 580, 165, "Historique", ui::BLUE};
ui::Button sRegl = {660, 355, 580, 165, "Accessibilite", ui::GREEN};
ui::Button sRetour = {390, 570, 500, 115, "Retour interface", ui::BLUE};
ui::Button sPlus = {40, 160, 580, 165, "Texte A+", ui::GREEN};
ui::Button sMoins = {660, 160, 580, 165, "Texte A-", ui::AMBER};
ui::Button sContraste = {40, 355, 580, 165, "Contraste", ui::BLUE};
ui::Button sSon = {660, 355, 580, 165, "Son ON", ui::GREEN};
ui::Button sRetourRegl = {860, 570, 380, 115, "Retour menu", ui::BLUE};
ui::Button sOuvrirLum = {40, 570, 380, 115, "Luminosite", ui::AMBER};
ui::Button sOuvrirLangue = {450, 570, 380, 115, "Langue", ui::GREEN};
ui::Button sFrancais = {40, 260, 580, 190, "Francais", ui::BLUE};
ui::Button sAnglais = {660, 260, 580, 190, "English", ui::BLUE};
ui::Button sRetourLangue = {390, 570, 500, 115, "Retour reglages", ui::BLUE};
ui::Button sLumFaible = {40, 260, 380, 190, "Faible 10%", ui::BLUE};
ui::Button sLumMoyen = {450, 260, 380, 190, "Moyen 59%", ui::BLUE};
ui::Button sLumFort = {860, 260, 380, 190, "Fort 100%", ui::BLUE};
ui::Button sRetourLum = {390, 570, 500, 115, "Retour reglages", ui::BLUE};

void afficherModeSimple() {
  M5.Display.fillScreen(fond());
  cp::drawHeader(LINE_NAME, pageProfils ? tr("PROFILS", "PROFILES") : pageLangue ? tr("LANGUE", "LANGUAGE") :
                 pageLuminosite ? tr("LUMINOSITE", "BRIGHTNESS") :
                 reglagesSimples ? tr("ACCESSIBILITE", "ACCESSIBILITY") :
                 tr("MODE GANTS / SIMPLIFIE", "GLOVE / SIMPLE MODE"));
  if (pageProfils) {
    const char* labels[] = {tr("Standard","Standard"),tr("Malvoyant","Low vision"),tr("Daltonien","Color vision"),tr("Malentendant","Hearing support"),tr("Mode gants","Glove mode"),tr("Personnalise","Custom")};
    for(int i=0;i<6;i++){ profils[i].label=labels[i]; profils[i].draw(); }
    sRetourLangue.label=tr("Retour reglages","Back to settings"); sRetourLangue.draw();
  } else if (pageLangue) {
    sFrancais.color = !anglais ? ui::GREEN : ui::BLUE;
    sAnglais.color = anglais ? ui::GREEN : ui::BLUE;
    sRetourLangue.label = tr("Retour reglages", "Back to settings");
    sFrancais.draw(); sAnglais.draw(); sRetourLangue.draw();
    ui::text(tr("Langue choisie : Francais", "Selected language: English"),
             640, 505, &fonts::FreeSansBold18pt7b,
             encre(), fond(), middle_center);
  } else if (pageLuminosite) {
    sLumFaible.color = luminosite == 25 ? ui::GREEN : ui::BLUE;
    sLumMoyen.color = luminosite == 150 ? ui::GREEN : ui::BLUE;
    sLumFort.color = luminosite == 255 ? ui::GREEN : ui::BLUE;
    sLumFaible.label = tr("Faible 10%", "Low 10%");
    sLumMoyen.label = tr("Moyen 59%", "Medium 59%");
    sLumFort.label = tr("Fort 100%", "High 100%");
    sLumFaible.draw(); sLumMoyen.draw(); sLumFort.draw();
    sRetourLum.label = tr("Retour reglages", "Back to settings");
    sRetourLum.draw();
    ui::text(String(tr("Niveau choisi : ", "Selected level: ")) +
             (luminosite == 25 ? tr("FAIBLE", "LOW") :
              luminosite == 150 ? tr("MOYEN", "MEDIUM") : tr("FORT", "HIGH")),
             640, 505, &fonts::FreeSansBold18pt7b,
             encre(), fond(), middle_center);
  } else if (reglagesSimples) {
    sSon.label = sonActif ? tr("Son ON", "Sound ON") : tr("Son OFF", "Sound OFF");
    sSon.color = sonActif ? ui::GREEN : ui::GREY;
    sPlus.label = tr("Texte A+", "Text A+");
    sMoins.label = tr("Texte A-", "Text A-");
    sContraste.label = tr("Contraste", "Contrast");
    sOuvrirLum.label = tr("Luminosite", "Brightness");
    sOuvrirLangue.label = tr("Langue", "Language");
    sRetourRegl.label = tr("Retour menu", "Back to menu");
    sPlus.draw(); sMoins.draw(); sContraste.draw(); sSon.draw();
    sOuvrirLum.draw(); sOuvrirLangue.draw(); sRetourRegl.draw();
    sProfils.label=tr("Profils","Profiles"); sProfils.draw();
  } else {
    sSup.label = tr("Appel superviseur", "Call supervisor");
    sQual.label = tr("Alerte qualite", "Quality alert");
    sHist.label = tr("Historique", "History");
    sRegl.label = tr("Accessibilite", "Accessibility");
    sRetour.label = tr("Retour interface", "Back to dashboard");
    sSup.draw(); sQual.draw(); sHist.draw(); sRegl.draw(); sRetour.draw();
  }
  if (!reglagesSimples && !pageProfils) ui::text(tr("Grandes zones tactiles - une action par appui",
              "Large touch targets - one action per tap"),
           640, 117, &fonts::FreeSansBold12pt7b, encre(), fond(), middle_center);
}

String sigLine, sigOf, sigKpi;

// ============================================================
// COULEURS KANBAN
// ============================================================

uint16_t kanbanColor(int wip) {
  if (wip < 0) return ui::AMBER;
  if (wip > wipMax) return ui::RED;
  if (wip == wipMax) return ui::AMBER;
  return ui::GREEN;
}

// ============================================================
// PANNEAUX
// ============================================================

void panneauAccessible(
  int x, int y, int w, int h,
  const char* titre
) {
  M5.Display.fillRoundRect(
    x, y, w, h, 8, panneau()
  );

  M5.Display.drawRoundRect(
    x, y, w, h, 8, contour()
  );

  ui::text(
    titre,
    x + 16,
    y + 12,
    &fonts::FreeSans12pt7b,
    secondaire(),
    panneau(),
    top_left,
    echelle()
  );
}

// ============================================================
// AFFICHAGE PRINCIPAL
// ============================================================

void drawStatic() {
  M5.Display.fillScreen(fond());

  cp::drawHeader(
    LINE_NAME,
    "OF " + ofName
  );

  panneauAccessible(
    24, 342, 760, 250,
    tr("Avancement OF par couleur", "Order progress by color")
  );

  panneauAccessible(
    804, 342, 452, 250,
    tr("Indicateurs ligne", "Line indicators")
  );

  bAndonSup.label = tr("Appel superviseur", "Call supervisor");
  bAndonQual.label = tr("Alerte qualite", "Quality alert");
  bHistorique.label = tr("Mode", "Mode");
  bContraste.label = tr("Contraste", "Contrast");
  bAndonSup.draw();
  bAndonQual.draw();
  bHistorique.draw();
  bPlus.draw();
  bMoins.draw();
  bContraste.draw();
  dessinerBoutonSon();

  sigLine = "";
  sigOf = "";
  sigKpi = "";
}

// ============================================================
// AFFICHAGE DES QUATRE POSTES
// ============================================================

void drawLine() {
  String sig = String(wipMax)
             + String(niveauTexte)
             + String(contrasteFort);

  for (int i = 0; i < 4; i++) {
    sig += String(st[i].count);
    sig += String(st[i].cycle);
    sig += String(st[i].cadence, 2);
    sig += String(st[i].online);
    sig += String(st[i].known);
    sig += st[i].name;
    sig += st[i].state;
    sig += st[i].kanban;
  }

  if (sig == sigLine) return;
  sigLine = sig;

  M5.Display.fillRect(
    0, SY, ui::W, SH + 10, fond()
  );

  M5.Display.fillRect(
    SX0,
    SY + SH / 2 - 6,
    4 * SW + 3 * GAP,
    12,
    contour()
  );

  for (int i = 0; i < 4; i++) {

    int x = SX0 + i * (SW + GAP);

    uint16_t edge =
      !st[i].online ? ui::GREY :
      st[i].state == "RUN" ? ui::GREEN :
      ui::AMBER;

    M5.Display.fillRoundRect(
      x, SY, SW, SH, 10, panneau()
    );

    M5.Display.fillRoundRect(
      x, SY, SW, 12, 6, edge
    );

    M5.Display.drawRoundRect(
      x, SY, SW, SH, 10, contour()
    );

    ui::text(
      tr("Poste ", "Station ") + String(i + 1),
      x + 14, SY + 18,
      &fonts::FreeSansBold12pt7b,
      encre(), panneau(),
      top_left, echelle()
    );

    String nom = st[i].name;

    if (nom.length() > 19) {
      nom = nom.substring(0, 16) + "...";
    }

    ui::text(
      nom,
      x + 14, SY + 54,
      &fonts::FreeSans9pt7b,
      secondaire(), panneau(),
      top_left
    );

    float eNombre =
      niveauTexte == 0 ? 1.0f :
      niveauTexte == 1 ? 1.2f : 1.4f;

    ui::text(
      st[i].known
        ? String(st[i].count)
        : String("--"),
      x + SW / 2,
      SY + 125,
      &fonts::Font7,
      encre(), panneau(),
      middle_center,
      eNombre
    );

    char c[24];

    snprintf(
      c, sizeof(c),
      "%.1f pcs/min",
      st[i].cadence
    );

    ui::text(
      c,
      x + SW / 2,
      SY + 187,
      &fonts::FreeSans12pt7b,
      encre(), panneau(),
      middle_center,
      echelle()
    );

    if (!st[i].online) {
      ui::text(
        tr("hors ligne", "offline"),
        x + SW / 2,
        SY + 213,
        &fonts::FreeSans9pt7b,
        ui::RED, panneau(),
        middle_center,
        echelle()
      );
    }

    if (i < 3) {
      int bx = x + SW + GAP / 2;
      int by = SY + SH / 2;

      if (st[i].known && st[i + 1].known) {

        int wip =
          (int)st[i].count -
          (int)st[i + 1].count;

        uint16_t kc = kanbanColor(wip);
        // Accessibilite daltonisme : la couleur n'est jamais le seul signal.
        String etatWip = wip < 0 ? tr("ERREUR", "ERROR") :
                         wip > wipMax ? tr("DEPASSE", "EXCEEDED") :
                         wip == wipMax ? tr("LIMITE", "LIMIT") : "OK";

        M5.Display.fillCircle(
          bx, by, 36, kc
        );

        ui::text(
          String(wip),
          bx, by + 2,
          &fonts::FreeSansBold18pt7b,
          ui::WHITE, kc,
          middle_center
        );

        // Etat lisible en toutes circonstances, sous le cercle WIP.
        ui::text(etatWip, bx, by + 76,
                 &fonts::FreeSans9pt7b,
                 encre(), fond(), middle_center);

      } else {

        M5.Display.fillCircle(
          bx, by, 36, ui::GREY
        );

        ui::text(
          "?",
          bx, by + 2,
          &fonts::FreeSansBold18pt7b,
          ui::WHITE, ui::GREY,
          middle_center
        );
      }

      ui::text(
        "WIP",
        bx, by + 47,
        &fonts::FreeSans9pt7b,
        secondaire(), fond(),
        middle_center
      );
    }
  }
}

// ============================================================
// AVANCEMENT DE L'ORDRE DE FABRICATION
// ============================================================

void drawOf() {
  String sig = String(niveauTexte)
             + String(contrasteFort);

  for (int i = 0; i < 5; i++) {
    sig += String(colCnt[i]) + ",";
  }

  for (int i = 0; i < 4; i++) {
    sig += String(target[i]) + ",";
  }

  if (sig == sigOf) return;
  sigOf = sig;

  M5.Display.fillRect(
    34, 380, 740, 205, panneau()
  );

  for (int i = 0; i < 4; i++) {

    int y = 386 + i * 48;

    M5.Display.fillRoundRect(
      44, y + 6, 30, 30, 5, COL_UI[i]
    );

    ui::text(
      anglais ? (i == 0 ? "Red" : i == 1 ? "Green" : i == 2 ? "Blue" : "Black") : COL_FR[i],
      86, y + 21,
      &fonts::FreeSansBold12pt7b,
      encre(), panneau(),
      middle_left,
      echelle()
    );

    int bx = 200;
    int bw = 420;

    M5.Display.fillRoundRect(
      bx, y + 13, bw, 16, 4, fond()
    );

    uint32_t den =
      target[i] ? target[i] : 1;

    int fw =
      (int)((uint64_t)bw * colCnt[i] / den);

    if (fw > bw) fw = bw;

    if (target[i] && fw > 0) {
      M5.Display.fillRoundRect(
        bx, y + 13, fw, 16, 4,
        colCnt[i] > target[i]
          ? ui::AMBER : COL_UI[i]
      );
    }

    String v = String(colCnt[i]);

    if (target[i]) {
      v += " / " + String(target[i]);
    }

    ui::text(
      v,
      760, y + 21,
      &fonts::FreeSansBold12pt7b,
      encre(), panneau(),
      middle_right,
      echelle()
    );
  }

  if (colCnt[4]) {
    ui::text(
      tr("Inconnues: ", "Unknown: ") + String(colCnt[4]),
      44, 578,
      &fonts::FreeSans9pt7b,
      ui::RED, panneau(),
      bottom_left
    );
  }
}

// ============================================================
// INDICATEURS DE PRODUCTION
// ============================================================

void drawKpi() {
  int wipTot = 0;
  int bott = -1;
  uint32_t maxCyc = 0;

  for (int i = 0; i < 3; i++) {
    if (st[i].known && st[i + 1].known) {
      wipTot +=
        (int)st[i].count -
        (int)st[i + 1].count;
    }
  }

  for (int i = 0; i < 4; i++) {
    if (st[i].cycle > maxCyc) {
      maxCyc = st[i].cycle;
      bott = i;
    }
  }

  uint32_t tq =
    target[0] + target[1] +
    target[2] + target[3];

  String sig =
    String(niveauTexte) +
    String(contrasteFort) +
    String(wipTot) +
    String(bott) +
    String(maxCyc) +
    String(st[3].count) +
    String(tq) +
    String(taktS);

  if (sig == sigKpi) return;
  sigKpi = sig;

  M5.Display.fillRect(
    814, 380, 432, 205, panneau()
  );

  int x = 824;

  String sorties =
    tr("Sorties ligne: ", "Line output: ") + String(st[3].count);

  if (tq) {
    sorties += " / " + String(tq);
  }

  ui::text(
    sorties,
    x, 392,
    &fonts::FreeSansBold12pt7b,
    encre(), panneau(),
    top_left, echelle()
  );

  ui::text(
    tr("En-cours total: ", "Total WIP: ") + String(wipTot),
    x, 432,
    &fonts::FreeSansBold12pt7b,
    encre(), panneau(),
    top_left, echelle()
  );

  char b[48];

  if (bott >= 0) {
    snprintf(
      b, sizeof(b),
      anglais ? "Bottleneck: station %d (%.1f s)" : "Goulot: poste %d (%.1f s)",
      bott + 1,
      maxCyc / 1000.0f
    );
  } else {
    snprintf(b, sizeof(b), anglais ? "Bottleneck: --" : "Goulot: --");
  }

  bool over =
    taktS > 0 &&
    maxCyc > taktS * 1000;

  ui::text(
    b,
    x, 472,
    &fonts::FreeSansBold12pt7b,
    over ? ui::RED : encre(),
    panneau(),
    top_left,
    echelle()
  );

  snprintf(
    b, sizeof(b),
    "Takt: %.0f s",
    taktS
  );

  ui::text(
    taktS > 0
      ? String(b)
      : String("Takt: --"),
    x, 512,
    &fonts::FreeSans12pt7b,
    secondaire(), panneau(),
    top_left,
    echelle()
  );
}

// ============================================================
// REDESSIN COMPLET
// ============================================================

void drawAll() {
  if (modeSimple) afficherModeSimple();
  else { drawStatic(); drawLine(); drawOf(); drawKpi(); }

  if (!cp::ov.visible) {
    if (historiqueOuvert) afficherHistorique();
    else if (confirmationQualite) afficherConfirmationQualite();
    else if (notification.length() > 0) afficherNotification();
  }
}

// ============================================================
// APPEL SUPERVISEUR / ALERTE QUALITE
// ============================================================

void andon(const char* type) {
  JsonDocument d;

  d["from"] = "prod-hmi";
  d["type"] = type;

  bool envoye =
    cp::publishJson("prod/andon", d);
  ajouterHistorique(type, envoye);

  if (envoye) {

    if (sonActif) M5.Speaker.tone(1500, 200);

    if (strcmp(type, "supervisor") == 0) {
      nouvelleNotification(
        tr("Appel superviseur envoye", "Supervisor call sent"),
        false
      );
    } else {
      nouvelleNotification(
        tr("Alerte qualite envoyee", "Quality alert sent"),
        false
      );
    }

  } else {

    if (sonActif) M5.Speaker.tone(500, 500);

    nouvelleNotification(
      tr("Echec envoi - verifier MQTT", "Send failed - check MQTT"),
      true
    );
  }

  andonUntil = millis() + 1500;
}

// ============================================================
// INITIALISATION
// ============================================================

void setup() {
  
  Serial.begin(115200);
  delay(2000);

  Serial.println("DEMARRAGE CPLAB");

  prefs.begin("cplab-a11y", false);
  niveauTexte = prefs.getUChar("texte", 1);
  if (niveauTexte > 2) niveauTexte = 1;
  contrasteFort = prefs.getBool("contraste", false);
  sonActif = prefs.getBool("son", true);
  anglais = prefs.getBool("anglais", false);

  cp::initDisplay();
  luminosite = prefs.getUChar("lum", 255);
  if (luminosite != 25 && luminosite != 150 && luminosite != 255) luminosite = 255;
  M5.Display.setBrightness(luminosite);
  cp::onMessage = onMsg;
  cp::onSubscribe = onSub;

  if (ENABLE_NETWORK) cp::begin(
    "prod-hmi",
    "prod-hmi",
    "prod",
    "IHM ligne"
  );

  drawAll();

  Serial.println("INTERFACE PRETE");
}

// ============================================================
// BOUCLE PRINCIPALE
// ============================================================

void loop() {
  M5.update();

  // ----------------------------------------------------------
  // Diagnostic reseau
  // ----------------------------------------------------------

  static unsigned long dernierTest = 0;

  if (millis() - dernierTest > 5000) {
    dernierTest = millis();

    Serial.print("WiFi : ");
    Serial.println(
      WiFi.status() == WL_CONNECTED
        ? "Connecte" : "Deconnecte"
    );

    Serial.print("MQTT : ");
    Serial.println(
      cp::mqtt.connected()
        ? "Connecte" : "Deconnecte"
    );
  }

  // ----------------------------------------------------------
  // Gestion tactile
  // ----------------------------------------------------------

  auto t = M5.Touch.getDetail();

  if (t.wasPressed()) {
    if (sonActif) M5.Speaker.tone(1400, 35);
    Serial.printf("TACTILE x=%d y=%d\n", (int)t.x, (int)t.y);

    if (cp::ov.visible && cp::overlayTouch()) {
      // Fermeture d'un message superviseur

    } else if (historiqueOuvert) {
      // Fermer uniquement avec le bouton : pas d'action en arriere-plan.
      if (t.x >= HIST_CLOSE_X && t.x < HIST_CLOSE_X + HIST_CLOSE_W &&
          t.y >= HIST_CLOSE_Y && t.y < HIST_CLOSE_Y + HIST_CLOSE_H) {
        historiqueOuvert = false;
        cp::requestRedraw = true;
      }

    } else if (confirmationQualite) {
      // La boite de confirmation bloque tous les boutons de fond.
      if (t.y >= CONFIRM_Y && t.y < CONFIRM_Y + CONFIRM_H) {
        if (t.x >= ANNULER_X && t.x < ANNULER_X + CONFIRM_W) {
          confirmationQualite = false;
          cp::requestRedraw = true;
        } else if (t.x >= CONFIRMER_X && t.x < CONFIRMER_X + CONFIRM_W) {
          confirmationQualite = false;
          andon("quality");
        }
      }

    } else if (notification.length() > 0) {
      fermerNotificationSiTouche(t.x, t.y);

    } else if (modeSimple) {
      if (pageProfils) {
        if(sRetourLangue.contains(t.x,t.y)) pageProfils=false;
        else for(int i=0;i<6;i++) if(profils[i].contains(t.x,t.y)) { appliquerProfil(i); pageProfils=false; if(i==4) reglagesSimples=false; break; }
      } else if (pageLangue) {
        if (sRetourLangue.contains(t.x, t.y)) {
          pageLangue = false;
        } else if (sFrancais.contains(t.x, t.y)) {
          anglais = false; sauvegarderAccessibilite();
        } else if (sAnglais.contains(t.x, t.y)) {
          anglais = true; sauvegarderAccessibilite();
        }
      } else if (pageLuminosite) {
        if (sRetourLum.contains(t.x, t.y)) {
          pageLuminosite = false;
        } else if (sLumFaible.contains(t.x, t.y)) {
          reglerLuminosite(25);
        } else if (sLumMoyen.contains(t.x, t.y)) {
          reglerLuminosite(150);
        } else if (sLumFort.contains(t.x, t.y)) {
          reglerLuminosite(255);
        }
      } else if (reglagesSimples) {
        if (sProfils.contains(t.x,t.y)) { pageProfils=true; } else if (sRetourRegl.contains(t.x, t.y)) {
          reglagesSimples = false;
        } else if (sOuvrirLum.contains(t.x, t.y)) {
          pageLuminosite = true;
        } else if (sOuvrirLangue.contains(t.x, t.y)) {
          pageLangue = true;
        } else if (sPlus.contains(t.x, t.y)) {
          if (niveauTexte < 2) ++niveauTexte;
          sauvegarderAccessibilite();
        } else if (sMoins.contains(t.x, t.y)) {
          if (niveauTexte > 0) --niveauTexte;
          sauvegarderAccessibilite();
        } else if (sContraste.contains(t.x, t.y)) {
          contrasteFort = !contrasteFort;
          sauvegarderAccessibilite();
        } else if (sSon.contains(t.x, t.y)) {
          sonActif = !sonActif;
          sauvegarderAccessibilite();
        }
      } else if (sRetour.contains(t.x, t.y)) {
        modeSimple = false;
      } else if (sRegl.contains(t.x, t.y)) {
        reglagesSimples = true;
      } else if (sHist.contains(t.x, t.y)) {
        historiqueOuvert = true;
      } else if (sSup.contains(t.x, t.y)) {
        andon("supervisor");
      } else if (sQual.contains(t.x, t.y)) {
        confirmationQualite = true;
      }
      cp::requestRedraw = true;

    } else if (bHistorique.contains(t.x, t.y)) {
      modeSimple = true;
      reglagesSimples = false;
      cp::requestRedraw = true;

    } else if (bPlus.contains(t.x, t.y)) {

      if (niveauTexte < 2) {
        niveauTexte++;
        sauvegarderAccessibilite();
        cp::requestRedraw = true;
      }

    } else if (bMoins.contains(t.x, t.y)) {

      if (niveauTexte > 0) {
        niveauTexte--;
        sauvegarderAccessibilite();
        cp::requestRedraw = true;
      }

    } else if (bContraste.contains(t.x, t.y)) {

      contrasteFort = !contrasteFort;
      sauvegarderAccessibilite();
      cp::requestRedraw = true;

    } else if (bSon.contains(t.x, t.y)) {

      sonActif = !sonActif;
      sauvegarderAccessibilite();
      cp::requestRedraw = true;

    } else if (bAndonSup.contains(t.x, t.y)) {

      andon("supervisor");
      cp::requestRedraw = true;

    } else if (bAndonQual.contains(t.x, t.y)) {

      confirmationQualite = true;
      cp::requestRedraw = true;
    }
  }

  // ----------------------------------------------------------
  // Fin du retour visuel des boutons
  // ----------------------------------------------------------

  if (andonUntil &&
      millis() > andonUntil &&
      cp::canDraw()) {

    andonUntil = 0;

    if (!modeSimple && !historiqueOuvert && !confirmationQualite && notification.length()==0) { bAndonSup.draw(); bAndonQual.draw(); }
  }

  // ----------------------------------------------------------
  // Service des messages superviseur
  // ----------------------------------------------------------

  cp::service();

  // ----------------------------------------------------------
  // Redessin
  // ----------------------------------------------------------

  if (cp::requestRedraw && cp::canDraw()) {

    cp::requestRedraw = false;

    Serial.println("REDRAW debut");
    drawAll();
    Serial.println("REDRAW fin");
  }

  // ----------------------------------------------------------
  // Actualisation des valeurs de production
  // ----------------------------------------------------------

  static uint32_t lastUi = 0;

  if (cp::canDraw() &&
      millis() - lastUi > 300) {

    lastUi = millis();

    if (!modeSimple && !historiqueOuvert && !confirmationQualite && notification.length()==0) { drawLine(); drawOf(); drawKpi(); }

    if (!cp::ov.visible) {
      if (historiqueOuvert) afficherHistorique();
    else if (confirmationQualite) afficherConfirmationQualite();
      else if (notification.length() > 0) afficherNotification();
    }
  }
  // Traiter le tactile et le dessin avant les tentatives reseau.
  enregistrerSiNecessaire();
  if (ENABLE_NETWORK) cp::loop();
  delay(10);

}
