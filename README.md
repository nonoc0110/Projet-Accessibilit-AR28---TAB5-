# CP Lab 400 : des IHM accessibles à tous

Projet école SNPI5 / AR4. Sur la ligne **Festo CP Lab 400**, la supervision repose sur des tablettes **M5Stack Tab5**, un broker MQTT **Mosquitto**, **Node-RED** et un site web.
Notre défi : rendre ces écrans utilisables par des opérateurs **malvoyants**, **malentendants** et **daltoniens**.

Équipe :

| | Nom | Rôle |
|---|---|---|
| **A** | Anis ATIK | Accessibilité embarquée (Tab5 / firmware) |
| **B** | Keerthanan UMAKANTHAN | Accessibilité du site web de supervision |
| **C** | Noah CANIPEL | Intégration : réseau, Mosquitto, Node-RED, tests |

Projet construit à partir du dépôt du formateur : [invethic/WirelessIoT-LAB2](https://github.com/invethic/WirelessIoT-LAB2).

![Architecture et nouvelles fonctions](docs/architecture_fonctions.png)

## Le réseau

Notre propre routeur diffuse le Wi-Fi. Le PC qui fait tourner Mosquitto et Node-RED y est branché en RJ45, avec une IP fixe (`192.168.1.42`). Les Tab5 et le PC de supervision sont en Wi-Fi.

![Schéma du réseau](docs/reseau.png)

| Qui | Protocole | Port |
|---|---|---|
| Tab5 production et maintenance | MQTT sur TCP | 1883 |
| Node-RED (même PC que le broker) | MQTT sur TCP | 1883 |
| Site web (navigateur) | MQTT sur WebSocket | 9001 |

Tous les messages passent par le broker, sous `cplab/#`. Personne ne se parle directement.

## Ce que nous avons ajouté

**Tab5 production**
- Texte A+ / A- (3 tailles), contraste fort, luminosité
- Un mot sur chaque état (OK, LIMITE, DÉPASSÉ) en plus de la couleur
- Mode simple : 4 gros boutons, une action par appui, alerte qualité confirmée
- Son : un bip différent selon le résultat
- Historique des alertes
- Langue français / anglais
- Réglages gardés en mémoire (NVS) après un redémarrage

**Tab5 maintenance**
- Alarme visuelle clignotante + bip tant que la panne n'est pas acquittée
- Acquittement en 1 appui : il arrête l'alarme, pas la panne (« défaut présent » reste affiché)
- « DÉFAUT DISPARU » au retour à la normale
- Alerte vibration courte (choc bref)
- Page OPTIONS : langue, contraste, son, luminosité, taille du texte, mode simple

**Site web**
- Mode daltonien (palette Okabe-Ito + hachures), mode sombre, texte agrandi, son
- Bannière d'alarme qui clignote, annoncée par les lecteurs d'écran (`role="alert"`)
- Navigation entière au clavier
- Pas de clignotement si l'utilisateur demande de réduire les animations

| Tab5 production | Tab5 maintenance |
|---|---|
| ![Tab5 production](docs/tab5_prod.jpg) | ![Tab5 maintenance](docs/tab5_maint.jpg) |

![Site web en mode sombre](docs/site_prod.png)

## Contenu du dépôt

```
tab5/CPLab_Production_Accessibilite_V2/    IHM de production (Tab5)
tab5/CPLab_Maintenance_Accessibilite_V2/   IHM de maintenance + capteur de vibration (Tab5)
web/index.html                             site de supervision accessible
web/mqtt.min.js                            bibliothèque MQTT.js (pour fonctionner sans Internet)
mosquitto/mosquitto.conf                   configuration du broker (ports 1883 et 9001)
docs/                                      schémas et photos
```

## Lancer le projet

1. **Broker** : installer Mosquitto, puis le lancer avec notre configuration :
   ```
   mosquitto -c mosquitto/mosquitto.conf -v
   ```
   Sous Windows, si la commande n'est pas reconnue : `& "C:\Program Files\mosquitto\mosquitto.exe" -c mosquitto.conf -v`.
   Ouvrir les ports **1883** et **9001** dans le pare-feu.
2. **Node-RED** : lancer `node-red`, importer `cplab_flows.json` (dépôt du formateur) et déployer. Éditeur sur `http://localhost:1880`, tableau de bord sur `/dashboard`.
3. **Tab5** : dans chaque `config.h`, renseigner le Wi-Fi (`WIFI_SSID`, `WIFI_PASS`) et l'IP du broker (`BROKER_HOST`), puis téléverser avec l'IDE Arduino (bibliothèques M5Unified, M5GFX, PubSubClient, ArduinoJson).
4. **Site** : ouvrir `web/index.html` dans un navigateur, entrer `ws://192.168.1.42:9001` et cliquer sur « Connecter ».

> Le mot de passe Wi-Fi n'est pas publié : `config.h` contient des valeurs à remplacer.

## Ce qui n'est pas fait

- **Profil d'accessibilité partagé** (topics `cplab/a11y/*`) : commencé, pas terminé. Les réglages se font appareil par appareil.
- **Tests avec de vrais opérateurs** : nos tests ont été faits entre nous, en simulant chaque handicap.
- **Traduction du site** : seules les Tab5 sont en français et en anglais.
- **Sécurité MQTT** (mot de passe, TLS) : volontairement laissée de côté sur notre réseau fermé.

## Licence

MIT, comme le dépôt d'origine. Voir [LICENSE](LICENSE).
