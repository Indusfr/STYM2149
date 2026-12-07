# Contrôleurs de STYM2149 : controller.json et l'API Lua

*Version 0.9.0. English version: [CONTROLLERS.md](CONTROLLERS.md).*

STYM2149 pilote les contrôleurs MIDI à partir de fichiers : un dossier par contrôleur, avec un `controller.json`
(obligatoire) et un `controller.lua` (facultatif). Le JSON décrit ce qui est fixe : les ports auxquels on reconnaît le
contrôleur, les messages envoyés à l'ouverture et à la fermeture, sa MIDI Map, sa grille de pads pour la vue Session et
leurs couleurs. Le script s'occupe de ce qu'un tableau ne sait pas faire : modes, pages, écrans, boutons qui ont leurs
propres lumières.

Un contrôleur qui n'a que son JSON fonctionne. La plupart des contrôleurs d'usine n'ont pas de script.

## 1. Où sont les fichiers

- **Les contrôleurs d'usine** sont intégrés à STYM2149 (application et plugins), en lecture seule.
- **Vos contrôleurs** vont dans le dossier `Controllers`, à côté des réglages de STYM2149 :
  - Windows : `%APPDATA%\STYM2149\Controllers\`
  - macOS : `~/Library/Application Support/STYM2149/Controllers/`
  - Linux : `~/.config/STYM2149/Controllers/`

  (`STYM2149 Synth` et `STYM2149 Player` pour les autres applications.)
- Un dossier par contrôleur, de nom libre : `Controllers/mon-pad/controller.json`.
- Un de vos dossiers qui porte l'`id` d'un contrôleur d'usine le remplace.
- STYM2149 relit le dossier tout seul quand un fichier change (toutes les 2 secondes), ou tout de suite avec
  **Reload controller files**.

Tout se trouve dans la fenêtre Session, sous le bouton du contrôleur (le menu du port) :

| Entrée | Effet |
|---|---|
| Controller file | Le fichier utilisé pour le port ouvert : *Automatic* (le fichier dont les ports correspondent), *None*, ou n'importe quel fichier. Les vôtres finissent par `*`. |
| Reload controller files | Relit le dossier maintenant. |
| Open the controllers folder | Montre le dossier dans le gestionnaire de fichiers du système. |
| Copy this file to my folder | Copie le fichier d'usine utilisé (et son script) dans `Controllers/<id>/`, pour partir de lui. |
| Script: ... | L'état du script ; ouvre ses derniers messages (`print`, `stym.log`), son erreur, et les fichiers illisibles. |

Le menu **Presets** de la fenêtre MIDI Map liste les maps de tous les contrôleurs, d'usine et les vôtres.

## 2. controller.json

```json
{
  "format": 1,
  "id": "launchpad-x",
  "name": "Launchpad X",
  "vendor": "Novation",
  "ports": { "in": ["LPX MIDI", "Launchpad X"], "out": ["LPX MIDI"] },
  "init": ["F0 00 20 29 02 0C 0E 01 F7"],
  "exit": ["F0 00 20 29 02 0C 0E 00 F7"],
  "map": [
    { "key": "CC16", "id": "mixFad0", "range": true, "encoder": "twos" },
    { "key": "Note51", "id": "cmd:playStop" }
  ],
  "grid": {
    "rows": 8, "cols": 8, "channel": 1,
    "notes": { "first": 11, "rowStep": 10 },
    "colors": { "off": 0, "clip": 13, "playing": 21, "queued": 21, "stopping": 5 },
    "trackColors": [5, 9, 8, 13, 17, 21, 29, 33, 37, 41, 45, 49, 53, 57, 11, 2],
    "pulseChannel": 3,
    "rgb": { "message": "F0 00 20 29 02 0C 03 03 {note} {r} {g} {b} F7", "max": 127 },
    "scenes": false,
    "navigation": false
  },
  "script": "controller.lua"
}
```

### Premier niveau

| Champ | Obligatoire | Sens |
|---|---|---|
| `format` | non (1) | Version du format. Cette version lit le 1. |
| `id` | oui | Nom unique, par exemple `marque-modele`. Un de vos dossiers avec l'`id` d'un contrôleur d'usine le remplace. |
| `name` | oui | Nom affiché dans les menus et au-dessus des pads. |
| `vendor` | non | Affiché avant le nom dans les menus. |
| `ports` | non | `in` et `out` : des morceaux de noms de ports, sans tenir compte de la casse. Le fichier dont un `in` est contenu dans le nom du port (la plus longue correspondance) est choisi automatiquement. Un texte ou une liste de textes. |
| `init` | non | Messages envoyés à l'ouverture du port : un SysEx ou des messages courts, en hexadécimal (`"F0 ... F7"`, `"B0 00 7F"`). |
| `exit` | non | Messages envoyés avant la fermeture du port. |
| `map` | non | La MIDI Map du contrôleur (ci-dessous). |
| `grid` | non | Les pads de la vue Session (ci-dessous). Sans elle, le contrôleur ne dessine pas de pads. |
| `script` | non | Nom du script Lua, dans le même dossier. |

### map

Chaque entrée associe une touche MIDI à un contrôle, avec les champs de la fenêtre MIDI Map :

| Champ | Sens |
|---|---|
| `key` | `CC74`, `Note36`, `PB` (pitch bend), `AT` (pression), `PC` (program change, sa valeur), `PC5` (ce programme), `CC14_1` (CC 14 bits : CC 1 et 33), `NRPN1234`. |
| `id` | Le contrôle : l'identifiant d'un contrôle (`vol`, `ef`, `mixFad0`, `mixPan3`, `mixMute2`...), une entrée de menu `menu:<titre>/<entrée>`, ou une commande : `cmd:playStop`, `cmd:stop`, `cmd:record`, `cmd:nextPattern`, `cmd:prevPattern`, `cmd:nextTrack`, `cmd:prevTrack`, `cmd:undo`, `cmd:redo`, `cmd:panic`. La fenêtre MIDI Map montre l'identifiant de chaque contrôle. |
| `range` | `true` pour un curseur (la valeur le déplace), sinon un bouton (appuyé). |
| `channel` | 1 à 16, 0 pour tous (par défaut). |
| `lo`, `hi` | La partie de la course du curseur que couvre le contrôleur, de 0 à 1. |
| `invert` | Inverse le sens. |
| `takeover` | `jump` (par défaut), `pickup`, `scale`. |
| `encoder` | `absolute` (par défaut), `offset` (64 +/-), `twos` (complément à deux : 1 monte, 127 descend), `sign`. |
| `momentary` | Un bouton agit à l'appui et de nouveau au relâchement. |
| `feedback` | Renvoie la valeur quand un port de retour est choisi (`true` par défaut). |

La map du fichier agit sur les messages du port du contrôleur (le port de la Session). Votre propre MIDI Map (MIDI
learn) continue d'agir sur l'entrée MIDI principale.

### grid

| Champ | Sens |
|---|---|
| `rows`, `cols` | Taille de la grille en pads, de 1 à 16 chacun. |
| `channel` | Canal sur lequel partent les lumières (1-16). Les pads sont lus sur tous les canaux. |
| `notes` | `{ "first": n, "rowStep": s }` : le pad en bas à gauche est `first`, chaque rangée au-dessus `s` plus haut (par défaut `cols`). Ou la liste complète, une liste par rangée **depuis le haut** : `[[54, 55, ...], [70, ...]]`. |
| `colors` | La vélocité envoyée pour chaque lumière : `off`, `clip` (un clip), `playing`, `queued` (clignote en attendant de démarrer), `stopping` (clignote en attendant de s'arrêter). |
| `trackColors` | 16 vélocités, une par couleur de piste (Red, Orange, Amber, Yellow, Lime, Green, Teal, Cyan, Sky, Blue, Indigo, Violet, Magenta, Pink, Brown, Grey), `-1` pour aucune. Un clip s'allume alors dans la couleur de sa piste. |
| `pulseChannel` | Le canal sur lequel un clip qui joue est envoyé dans sa couleur (0 : aucun, `colors.playing` à la place). Les Launchpad pulsent sur le canal 3, les Push 2/3 et APC mk2 sur les canaux 7 à 11. |
| `rgb` | Lumières RVB par un message propre au contrôleur : `message` avec `{note}`, `{index}` (le pad depuis le haut à gauche, rangée par rangée, à partir de 0), `{r}`, `{g}`, `{b}` ; `max` la valeur la plus haute d'une couleur (127 par défaut). Avec lui, un clip montre la couleur de sa piste atténuée, un clip qui joue en plein, les clips en attente clignotent. |
| `scenes` | La dernière colonne lance les scènes (les rangées). |
| `navigation` | Les six premiers pads de la rangée du haut : banque -, banque +, pistes -, pistes +, tout arrêter, arrangement. |
| `patterns` | Les pads sur des motifs entiers (**Pads: patterns**, plus bas) tant que l'utilisateur n'a rien choisi. |

Un pad représente une case de la Session : sa colonne une piste, sa rangée un pattern de la banque affichée.

## 3. controller.lua

Le script est en Lua 5.4. Il définit des fonctions que STYM2149 appelle ; toutes sont facultatives.

| Fonction | Appelée |
|---|---|
| `init()` | À l'ouverture du port, après les messages `init`. |
| `exit()` | Avant la fermeture du port, avant les messages `exit`. |
| `on_midi(m)` | Pour chaque message lu sur le port. Renvoyer `true` quand le script l'a traité : la map du JSON et les pads ne le voient alors pas. |
| `on_tick()` | Environ 30 fois par seconde. |
| `on_state()` | Quand le transport, le pattern, la piste active ou les cases de la Session changent. |
| `on_lights(l)` | À la place des lumières du JSON : le script allume lui-même les pads. |

`m` (on_midi) : `m.kind` (`"note_on"`, `"note_off"`, `"cc"`, `"pb"`, `"at"`, `"poly_at"`, `"pc"`, `"sysex"`,
`"other"`), `m.channel` (1-16), `m.number` (note ou CC), `m.value` (vélocité, valeur du CC, 0-16383 pour le pitch
bend), `m.bytes` (les octets, à partir de 1).

`l` (on_lights) : `l.rows`, `l.cols`, `l.blink` (la phase du clignotement), et `l[i]` pour chaque pad, rangée par
rangée depuis le haut à gauche, à partir de 1 : `l[i].state` (`"off"`, `"clip"`, `"playing"`, `"queued"`,
`"stopping"`) et `l[i].color` (couleur de piste 1-16, 0 pour aucune).

### L'API `stym`

Les pistes, patterns, rangées et colonnes comptent à partir de 0 ; les valeurs vont de 0 à 1.

| Fonction | Effet |
|---|---|
| `stym.send(o1, o2, ...)` | Envoie un message sur le port du contrôleur. Aussi `stym.send("90 3C 7F")` ou une table d'octets. |
| `stym.send_sysex(...)` | Pareil, pour un SysEx (`"F0 ... F7"`). |
| `stym.get(id)` | La valeur d'un contrôle (0-1 ; un bouton 0 ou 1), `nil` s'il n'existe pas. |
| `stym.set(id, v)` | Place un curseur à `v`. |
| `stym.press(id)` | Appuie sur un bouton, une entrée `menu:` ou une commande `cmd:`. |
| `stym.log(...)`, `print(...)` | Écrit dans les messages du script (menu *Script*). |
| `stym.time()` | L'heure en millisecondes. |
| `stym.store(clé, texte)`, `stym.load(clé)` | Garde un texte dans les réglages de STYM2149, pour ce contrôleur. |
| `stym.track_rgb(c)` | Le RVB (0-255 chacun) de la couleur de piste `c` (1-16). |
| `stym.transport.play()`, `.stop()`, `.record()` | Le transport. |
| `stym.transport.playing()`, `.recording()` | Son état. |
| `stym.transport.position()` | Mesure et pas. |
| `stym.song.pattern()`, `.set_pattern(n)` | Le pattern édité (0-255). |
| `stym.song.track()`, `.set_track(t)`, `.tracks()` | La piste active, le nombre de pistes. |
| `stym.session.launch(t, p)` | Lance le pattern `p` sur la piste `t` (l'arrête si la case est vide). |
| `stym.session.stop(t)`, `.scene(p)` | Arrête une piste ; lance une scène. |
| `stym.session.state(t, p)` | `"empty"`, `"clip"`, `"playing"`, `"queued"`, `"stopping"`. |
| `stym.session.bank()`, `.set_bank(b)` | La banque affichée. |
| `stym.session.rows()`, `.cols()` | Patterns et pistes affichés dans la fenêtre. |
| `stym.grid.rows()`, `.cols()` | La grille du contrôleur. |
| `stym.grid.note(c, r)` | La note d'un pad. |
| `stym.grid.press(c, r)`, `.release(c, r)` | Agit comme ce pad (une case, une scène, la navigation). |
| `stym.grid.rgb(c, r, rouge, vert, bleu)` | Allume un pad en RVB (0-255) avec le message `grid.rgb` du JSON. |
| `stym.grid.refresh()` | Renvoie la lumière de chaque pad après la lecture des messages (le contrôleur les a perdues, par exemple en quittant sa propre page de réglages). |
| `stym.mixer.volume(t)`, `.set_volume(t, v)` | Le fader d'une piste. |
| `stym.mixer.mute(t)`, `.set_mute(t, on)`, `.solo(t)`, `.set_solo(t, on)` | Mute et solo. |

### Limites

- Seules les bibliothèques `string`, `table`, `math`, `utf8` et `coroutine` de Lua et les fonctions de base sont
  là. Il n'y a ni `io`, ni `os`, ni `package`, ni `debug`, ni `require`, `load`, `loadfile`, `dofile`, `pcall` ou
  `xpcall` : un script ne peut ni lire ni écrire de fichier, ni lancer de programme, ni rattraper l'erreur qui l'arrête.
  `setmetatable` refuse une métatable avec `__gc`.
- Chaque appel peut exécuter 5 millions d'instructions, et le script peut occuper 32 Mo. Au-delà, ou à la moindre
  erreur, le script s'arrête : son erreur s'affiche sur le bureau et dans *Script: error...*, et le JSON (map, pads,
  lumières) continue seul. Corrigez le fichier : il est relu tout seul.
- Le script tourne avec l'interface, jamais avec l'audio : un script lent ralentit l'interface, pas le son.

## 4. Exemples

### Une grille de notes, JSON seul

```json
{
  "id": "ma-grille", "name": "Ma grille",
  "ports": { "in": ["My Grid"] },
  "grid": { "rows": 4, "cols": 4, "notes": { "first": 36 },
            "colors": { "off": 0, "clip": 13, "playing": 21, "queued": 21, "stopping": 5 } }
}
```

### Des pads en RVB par SysEx (Akai Fire)

```json
"grid": {
  "rows": 4, "cols": 16,
  "notes": [[54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69],
            [70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85],
            [86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101],
            [102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117]],
  "rgb": { "message": "F0 47 7F 43 65 00 04 {index} {r} {g} {b} F7", "max": 127 }
}
```

### Un script : un bouton pour la banque suivante, des lumières qui suivent le transport

```lua
local lit = {}

local function light(cc, value)
  if lit[cc] ~= value then      -- n'envoyer que ce qui change
    lit[cc] = value
    stym.send(0xB0, cc, value)
  end
end

function on_midi(m)
  if m.kind == "cc" and m.number == 118 and m.value > 0 then
    stym.session.set_bank(stym.session.bank() + 1)
    return true                 -- traité
  end
  return false                  -- la map du JSON et les pads s'en chargent
end

function on_state()
  light(51, stym.transport.playing() and 3 or 1)
  light(53, stym.transport.recording() and 4 or 1)
end

function exit()
  for _, cc in ipairs({51, 53}) do stym.send(0xB0, cc, 0) end
end
```

## 5. Tester un fichier

1. Copiez un fichier d'usine avec *Copy this file to my folder*, ou créez `Controllers/<nom>/controller.json`.
2. Ouvrez la fenêtre Session, choisissez le port du contrôleur, puis *Controller file* : le vôtre finit par `*`.
3. Enregistrez le fichier : STYM2149 le relit en moins de 2 secondes et rouvre le port avec lui.
4. Un fichier illisible est listé dans *Script: ...* avec la raison (le champ et la valeur attendue). Une erreur de
   script donne sa ligne : `controller.lua:12: attempt to index a nil value`.
5. `print(...)` dans le script écrit dans la même liste : servez-vous-en pour voir les messages que le contrôleur
   envoie.

Une grille peut aussi lancer des motifs entiers au lieu des clips : **Pads: patterns**, dans le menu du contrôleur de la Session, met chaque pad sur un motif, rangée par rangée depuis le premier de la banque affichée. **Pads: drums** met 16 pads depuis le bas à gauche sur les 8 Chipdrums et les 8 Digidrums, comme le canal Drum pads. La grille marche aussi fenêtre Session fermée.

## 6. Contrôleurs d'usine

| Fichier | Map | Pads | Couleurs |
|---|---|---|---|
| Ableton Push 1 (User mode) | encodeurs, transport | 8 x 8 | palette |
| Ableton Push 2 / 3 (User mode) | encodeurs, transport | 8 x 8 | les 16 couleurs de piste écrites dans sa palette à l'ouverture, pulsation |
| Akai APC mini | faders | 8 x 8 | vert, rouge, jaune |
| Akai APC mini mk2 | faders | 8 x 8 | palette, pulsation |
| Akai APC40 mkII | faders, transport | 5 x 8 | palette, pulsation |
| Akai Fire | potentiomètres, mutes, transport | 4 x 16 | RVB par SysEx ; script pour les lumières du transport |
| Arturia BeatStep (relative) | 8 encodeurs sur le son | - | - |
| Intuitive Instruments Exquis (Developer Mode) | 4 encodeurs sur le son, transport, annuler/rétablir | 11 x 6 pads hexagonaux (6 pistes) | les 16 couleurs de piste écrites dans sa palette à l'ouverture ; script pour les boutons et au retour de ses réglages |
| KORG nanoKONTROL2 | faders, potentiomètres, transport | - | - |
| Native Instruments Maschine MK3 / + (MIDI mode) | 8 potentiomètres sur le son | 4 x 4 | vélocité |
| Native Instruments Maschine Studio (MIDI mode) | 8 potentiomètres sur le son | 4 x 4 | vélocité |
| Native Instruments Komplete Kontrol S49 / S61 / S88 MK2 (MIDI mode) | 8 potentiomètres sur le son (CC 14-21) | - | - |
| Novation Launch Control XL | faders, panoramiques | - | - |
| Novation FLkey 37 / 49 / 61 | 8 potentiomètres sur le son (CC 21-28) | - | - |
| Novation Launchkey Mini MK4, Launchkey MK4 (25 à 88) | 8 potentiomètres sur le son (CC 21-28) | - | - |
| Novation Launchpad, Launchpad S, Launchpad Mini (MK1, MK2 ; disposition X-Y) | flèches : banque et piste - / + | 8 x 8 | rouge, ambre, vert |
| Novation Launchpad MK2 (disposition Session) | flèches : banque et piste - / + | 8 x 8 | palette, pulsation |
| Novation Launchpad Pro (mode Programmer) | flèches, Record | 8 x 8 | palette |
| Novation Launchpad Mini MK3, X | flèches : banque et piste - / + ; X : Capture MIDI sur Record | 8 x 8 | palette, pulsation, RVB par script |
| Novation Launchpad Pro MK3 | flèches, Play, Record, Stop Clip ; boutons de piste 1-8 sur les mutes | 8 x 8 | palette, pulsation, RVB par script |
| Yamaha RS7000 (clavier sur les motifs) | CC 7 et 10 des canaux 1-16 : faders et panoramiques des pistes | ses 16 touches blanches (mi 3 à fa 4) sur 16 motifs ; fa# 3 et sol# 3 la banque ; script | aucun (un voyant jouerait ses sons) |

Les vélocités des palettes et les pads des Maschine (qui dépendent du gabarit du Controller Editor de NI) sont à
vérifier sur chaque appareil : une correction, c'est une copie du fichier dans votre dossier.
