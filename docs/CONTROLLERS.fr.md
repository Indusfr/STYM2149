# Manuel des contrôleurs MIDI de STYM2149

*Version 0.9.0. English version: [CONTROLLERS.md](CONTROLLERS.md). Le manuel principal est [MANUAL.fr.md](MANUAL.fr.md).*

Ce manuel traite des contrôleurs MIDI dans STYM2149 : les brancher, ce qu'ils font dans chaque fenêtre, le MIDI
learn, les contrôleurs d'usine un par un, et l'écriture d'un fichier pour un contrôleur que STYM2149 ne connaît pas
encore (chapitres 5 et 6). Il vaut pour l'application STYM2149, STYM2149 Synth et les plugins.

STYM2149 connaît les contrôleurs par des fichiers : un dossier par contrôleur, avec un `controller.json` (obligatoire)
et un `controller.lua` (facultatif). Le JSON décrit ce qui est fixe : les ports auxquels on reconnaît le contrôleur,
les messages envoyés à l'ouverture et à la fermeture, sa map MIDI, sa grille de pads et leurs couleurs, les boutons
autour de la grille. Le script fait ce qu'une table ne sait pas faire : modes, pages, écrans, boutons avec leurs
propres voyants. La plupart des contrôleurs d'usine n'ont pas de script.

## 1. Prise en main

### 1.1 Brancher un contrôleur

1. Branchez le contrôleur puis, dans l'application autonome, ouvrez **Options > Audio/MIDI settings** et cochez son
   entrée MIDI (et sa sortie, pour ses voyants). Dans un DAW, activez le port du contrôleur pour la piste de STYM2149
   comme pour n'importe quel instrument ; les ports qu'un plugin ouvre lui-même (grille, surface, retour) sont ceux
   du système.
2. Donnez-lui un rôle, dans **Settings > Controllers** (Options > Controllers..., ou Controllers... sous le
   bouton du contrôleur de la Session). Son cadre **PORTS** liste chaque entrée MIDI avec son rôle : Keyboard,
   Controller, Mackie surface, Mackie extender, Screen (4.9) ou Off. Une entrée désactivée dans Options > Audio/MIDI settings n'y figure
   pas ; Off la désactive là-bas. Un contrôleur peut en tenir trois à la fois, chacun sur son port :

| Rôle | Où on le choisit | Pour |
|---|---|---|
| **Notes et map MIDI** | l'entrée MIDI principale (Audio/MIDI settings, ou la piste du DAW) | claviers, potentiomètres appris par MIDI learn (chapitre 3) |
| **Contrôleur à grille** | Settings > Controllers > PORTS, rôle Controller | pads : les clips de la Session, les pas du Piano Roll, le Song du Sequencer, un clavier (chapitre 2) |
| **Surface de contrôle** | Settings > Controllers > Mackie surface | une surface Mackie Control sur le Mixer (section 2.6) |

3. STYM2149 trouve le fichier du contrôleur par le nom de son port (`ports.in` de son `controller.json`). Tant
   qu'aucun port de grille n'est choisi, le premier port dont le fichier a une grille s'ouvre de lui-même, au
   démarrage ou au branchement ; choisir *None* l'arrête. **Controller
   file** (Brand et Model, sous Settings of) montre le fichier utilisé et permet d'en choisir un autre. Pour un
   contrôleur sans grille, sa map est aussi dans **Options > MIDI map > Presets**.
4. **Plusieurs contrôleurs à la fois** : donnez le rôle **Controller** à chacun de leurs ports dans PORTS. Le
   premier est le contrôleur principal ; chacun des autres s'ouvre à côté avec tout ce qui lui est propre : son
   fichier, sa map, ses voyants, son script et son cadre sur la Session (en bleu, celui du premier en rouge). Un Fire et
   un Launchpad, ou un Launch Control XL et un nanoKONTROL2, marchent alors ensemble. Un contrôleur dont le fichier n'a
   pas de grille (Launch Control XL, nanoKONTROL, Launchkey) joue comme un clavier sur son port : sa map appliquée, ses
   touches et ses autres messages (pitch bend, pression, les contrôles qu'il ne mappe pas) vers l'instrument, ses LED
   allumées sur sa propre sortie d'après les valeurs de sa map, sans les Presets de la MIDI map ni le port de retour.
5. **Dans un DAW, fenêtre du plugin fermée** : les contrôleurs continuent de marcher (pads, maps, voyants,
   scripts, surface Mackie) jusqu'à la réouverture de la fenêtre, tant que **Window closed: on** est cochée dans
   Settings > Controllers (par défaut). L'application autonome les garde tant qu'elle tourne.
6. **Avec le projet** : **File > Save** garde dans le projet les rôles du cadre PORTS et le fichier choisi pour
   chaque port (les ports non branchés à ce moment gardent ce que le projet avait) ; rouvert, le projet les rend aux
   ports présents. **From the project**, une case sous PORTS, coupe cela (activé par
   défaut) : les ports gardent alors les rôles de Settings quel que soit le projet.

### 1.2 Les voyants et le port de retour

Les pads de la grille et ses boutons s'allument sur la sortie du port de la grille, directement ; ceux de chaque autre
contrôleur sur son propre port, LED de sa map comprises. Les autres voyants
(la LED d'un fader, un bouton mute, un fader motorisé) reviennent par le **port de retour** : **LED feedback** dans
Settings > Controllers (*None* tant qu'il n'est pas choisi) le choisit, en général la sortie du contrôleur lui-même.
**Check > Test the lights** (cadre DEVELOPER, 1.3) allume tous les pads et boutons de la grille 2 secondes, une couleur de piste par
colonne, pour vérifier ses couleurs. La case **Back** de chaque liaison
renvoie sa valeur ou non.

### 1.3 Settings of, et le cadre DEVELOPER

Indus, 26/12/2026. **Settings of**, en haut de GRID, liste les ports qui ont le rôle **Controller** dans
PORTS : les rangées en dessous (Brand, Model, Rows, Columns, First note, Session, Tracker, Scale...) montrent et
changent les réglages du contrôleur choisi là, chaque contrôleur gardant les siens ; sans aucun, son menu dit de donner
le rôle Controller à un port, et **Detect: press a pad...** donne ce rôle au port du pad frappé. Le cadre PORTS montre
le rôle seul ; les fenêtres sur lesquelles travaille un contrôleur sont dans le cadre WINDOWS.

Ce dont seuls ceux qui écrivent ou testent des fichiers de contrôleurs ont besoin est dans le cadre **DEVELOPER**, dont
les rangées s'affichent une fois **Developer options** cochée (décochée par défaut) : **Status** (jusqu'où le fichier a
été testé ; le tableau de 4.1 le donne pour chaque contrôleur d'usine), **Script** (son état ; son menu : **Script
log...**, les lignes que le script écrit avec `stym.log()` et `print()` et ses erreurs, chaque contrôleur les siennes ;
les notes et les pads reçus s'affichent dans le MIDI monitor), **Files** (Reload controller files, Open the
controllers folder, Copy this file to my folder, Export controller..., Import controller..., 5.5) et **Check** (Test the lights, Check pad by pad..., Learn a new grid..., Learn a keyboard..., 2.9).

**Les voyants des clips sur les contrôleurs sans RVB ni canal de pulsation qui ont des couleurs de pistes** (Exquis,
Push 1, APC mini, FLkey, FLkey 2 ; Indus, 26/12/2026) : un clip joué est la couleur de sa piste puis éteint au
tempo, un clip en attente sa couleur puis vert ; la ligne ou le pas joué dans le Tracker, le Sequencer et le Piano
Roll, et un clip sans couleur, vert puis éteint. En Session, l'Exquis les fait pulser lui-même au tempo : un clip joué
dans sa couleur, en attente en vert, en arrêt en rouge.

### 1.4 Quand rien ne se passe

- **Options > MIDI monitor** montre chaque message reçu par l'entrée principale, et ceux des ports tenus par une grille,
  un contrôleur ou une surface Mackie : appuyez sur un bouton et lisez son CC ou sa note.
- Un port dont le nom ne dit rien (un contrôleur branché sur une interface MIDI) : **Detect: press a pad...** dans le
  menu de Settings of, ou **Detect: move a fader...** dans celui de Mackie surface, puis frappez un pad ou bougez
  un fader dans les 10 secondes : son port prend le rôle.
- **Script** dans le cadre DEVELOPER de Settings > Controllers (son menu : **Script log...**, 1.3) montre les erreurs du fichier (le champ et ce qui était
  attendu) et les messages du script.
- Beaucoup de contrôleurs ont plusieurs modes ou templates : un fichier d'usine attend celui écrit dans sa fiche
  (chapitre 4), par exemple le template d'usine 1 du Launch Control XL ou le mode LED *External* du nanoKONTROL2.
- Un port qu'un seul programme peut ouvrir (Windows) : fermez l'autre programme, ou l'usage de ce port par le DAW.

## 2. Les contrôleurs dans chaque fenêtre

### 2.1 Quelle fenêtre la grille suit

Le contrôleur à grille suit la fenêtre devant : la plus en avant de la **Session**, du **Tracker**, du
**Sequencer** et du **Piano Roll** choisit ce que font les pads ; une autre fenêtre devant (le Mixer, Instruments...)
ne change rien. Dans la vue **Synth**, la grille est toujours un clavier. Dans le Tracker, le Sequencer et le Piano
Roll, le bouton **Session** (ou le 8e pad de la navigation sur une grille sans boutons) fait passer la grille en
clavier et l'en fait revenir ; il est allumé, vert tant que le clavier est actif, et le choix est gardé.

| Fenêtre devant | Les pads | Les flèches |
|---|---|---|
| Session | les clips : une colonne par piste, une rangée par pattern ; un pad lance ou arrête | le cadre, de la moitié des pads |
| Tracker (sa colonne Session) | les clips des pistes affichées, les scènes de son ordre | pistes et scènes |
| Tracker (sinon) | **Lignes**, comme le Channel Rack de FL Studio : une rangée par piste, une colonne par ligne | lignes et pistes |
| Piano Roll | **Pas à pas** : une colonne par pas, une rangée par note ; un pad n'écrit que si son **Step** est allumé | pas et notes |
| Sequencer | **Arrangement**, comme à l'écran : une colonne par entrée du Song, une rangée par piste | entrées (gauche, droite) et pistes (haut, bas) |
| Synth, ou le clavier activé | **Clavier** par quartes : rien n'est écrit sans Step ni Rec (Indus, 23/12/2026) | l'octave |

Avec un contrôleur à grille, le Piano Roll et le Sequencer dessinent le cadre du contrôleur comme
la Session (toujours) : autour des pas et des notes couverts par ses pads, ou des entrées du Song et des pistes ; la
fenêtre défile pour le montrer quand les flèches le déplacent. Une flèche est allumée là où le cadre peut aller,
éteinte en butée, dans chaque fenêtre et sur le clavier (une octave de plus).

**Un contrôleur dédié à une fenêtre** (Indus, 16/12/2026). Avec plusieurs contrôleurs, chacun peut
s'en tenir à une fenêtre : le cadre **WINDOWS** de **Settings > Controllers** a une ligne par fenêtre, **Main window**,
**Session**, **Tracker**, **Sequencer**, **Piano Roll** et **Mixer**, et son contrôleur :

- *Any controller* (par défaut) : les contrôleurs dédiés à aucune fenêtre suivent la fenêtre devant, comme ci-dessus ;
- *None* : aucun contrôleur sur cette fenêtre ; quand elle est devant, les contrôleurs qui suivent la fenêtre devant
  restent sur la plus en avant des autres ;
- l'un des ports de rôle **Controller** : ce contrôleur travaille sur cette fenêtre, quelle que soit la fenêtre devant,
  avec son propre cadre. Un contrôleur par fenêtre, mais un contrôleur peut avoir plusieurs fenêtres : donné
  à une autre fenêtre, il garde la première. Il travaille alors sur la plus en avant de ses fenêtres ouvertes (sur la
  fenêtre principale quand aucune des autres ne l'est), et un pad met celle-ci devant, ou la première d'entre elles
  quand aucune n'est ouverte. Le cadre WINDOWS les affiche ; PORTS montre le rôle seul.
- l'un des ports de rôle **Keyboard** (Indus, 23/12/2026) : ce clavier joue et écrit dans cette fenêtre,
  quelle que soit la fenêtre devant : dans le Tracker, à son curseur avec Edit allumé ; dans le Piano Roll, à son pas
  avec Step allumé ; sur la fenêtre principale, la Session ou le Sequencer il joue seulement. Ses messages passent par
  la map MIDI (3) à la place de cette fenêtre : une commande apprise sur l'un de ses potentiomètres ou boutons agit sur
  sa fenêtre. Son rôle reste *Keyboard (Tracker)* ; **Comes in front** est éteint par défaut pour un clavier.
  *Any controller* sur sa dernière fenêtre en refait un clavier ordinaire. Dans l'application autonome seulement:
  dans un DAW le clavier joue déjà sur la piste, son entrée est grisée. Ses touches sur le canal 1 jouent
  tout de suite ; sur un autre canal (MPE, routage par canal) elles gardent leur canal.

Avec **Comes in front on a pad or button** (dans le menu de la ligne, coché par défaut), un pad ou un bouton du
contrôleur dédié ouvre sa fenêtre et la met devant ; un potentiomètre ou un fader jamais (un bouton qui envoie des CC
est reconnu à son premier relâchement, qui met la fenêtre devant). Tant que sa fenêtre est
fermée, il suit la fenêtre devant jusqu'à ce qu'un pad l'ouvre. *Main window* : ses pads sont le clavier en quartes
(comme dans la vue Synth) et ses potentiomètres tournent la page Sound (2.7), sauf si le contrôleur a sa propre page ;
la fenêtre principale reste sous les autres fenêtres, rien ne passe donc devant. *Mixer* : ses faders et
potentiomètres suivent déjà la banque du Mixer (2.6) ; les pads mettent le Mixer devant. Les choix sont gardés avec les
ports du projet, les fenêtres réglées sur None aussi ; un port qui prend un autre rôle que
Controller perd sa fenêtre. Par exemple : le Launchkey sur la fenêtre principale, le Launchpad Pro MK3 sur la Session, le
Launch Control XL 3 sur le Mixer, le Fire sur le Sequencer.

**Centered** : avec le **Centered** du Piano Roll (son bouton Follow), pendant la lecture le pas (Piano Roll,
Tracker) ou la colonne du Song (Sequencer) joué reste au milieu de la grille (sur 8 colonnes la 4e), le reste défilant dessous,
comme dans la fenêtre ; un pad appuyé agit sur le pas qu'il montre à ce moment. À l'arrêt, les pages des flèches reviennent.
Avec le Tracker devant, c'est son propre bouton Follow (Centered ou Paged) qui compte. En Centered pendant
la lecture d'un Song, les pads avant la première ligne du pattern et après sa dernière montrent le pattern joué avant et
celui joué après, comme le Tracker. **Paged** :
pendant la lecture, la grille passe à la page de pads suivante quand le pas joué sort des pads, comme la fenêtre tourne
ses pages (Piano Roll et Tracker).

### 2.2 Session

Ses colonnes sont les pistes affichées, ses rangées les patterns de la banque. Un pad lance son clip ou arrête sa
piste ; il s'allume selon l'état du clip : un clip à 100 % (la couleur de sa piste sur un contrôleur RVB), vert
pulsant au tempo pendant la lecture (de 100 % au temps jusqu'à 25 %), vert clignotant en attente de démarrer (le clip
qu'il remplace continue de pulser), rouge clignotant en attente de s'arrêter. Sur la piste armée, quand Rec enregistre
les clips, un clip qui enregistre pulse entre le rouge et sa couleur, un clip en attente d'enregistrement est rouge.

- **Le cadre.** La fenêtre Session dessine les pads du contrôleur en cadre rouge sur sa grille (toujours). Les flèches déplacent le cadre sur la grille de la moitié des pads du contrôleur (4 et 4 sur une grille de
  8 x 8, 8 et 2 sur une 16 x 4) ; la grille ne défile sous lui qu'à ses bords.
- **Boutons autour de la grille** (Launchpad Pro MK3, X, Mini MK3, MK2, Pro, S, Push, APC, Fire), comme dans Ableton
  Live : les boutons de scène lancent les rangées ; les boutons de piste arrêtent, coupent, mettent en solo ou arment
  leur piste selon le mode choisi (Stop Clip, Mute, Solo, Record Arm) ; Volume, Pan et Sends font des colonnes de la
  grille des faders ; Session tenu montre la vue d'ensemble (un pad par bloc de la taille du cadre) ; Shift + pad
  édite un clip, Delete + pad le vide, Duplicate + pad le copie en dessous, Quantize + pad retire les retards de ses
  notes ; Record activé, un pad vide de la piste armée y démarre un clip. Une nouvelle scène : **Duplicate +
  bouton de scène** copie les clips de la scène, **Shift + bouton de scène** capture les clips qui jouent (le Capture
  and Insert Scene de Live ; à l'arrêt, ceux de cette scène), dans le premier motif en dessous sans clip, sélectionné.
  **Mixer** (Launchpad MK2, S) : les boutons de scène choisissent Volume, Pan, Sends, Sends, Stop, Mute, Solo
  et Arm, allumés dans leurs couleurs ; pour les quatre derniers, la rangée du bas des pads devient les boutons de
  piste ; Mixer à nouveau rend les scènes. Tous les boutons sont à 100 % : blancs quand
  ils ne sont pas actifs, dans leur couleur quand ils le sont.
- **Sans boutons** : **Last column: scenes** et **Top row: navigation** (banque -, banque +, pistes -, pistes +, tout
  arrêter, arrangement) dans Settings > Controllers.
- **Pads: patterns** met un pattern entier sur chaque pad ; **Pads: drums** met 16 pads sur les 8 Chipdrums et les 8
  Digidrums ; **Pads: drums 4 x 4** les met sur un carré de 4 x 4 en bas à gauche, comme sur une MPC, les
  pads à sa droite choisissant la cadence de la répétition de notes (2.5).
- **Longueur fixe** (clic droit sur le Rec de la Session) : Off, 1, 2, 4 ou 8 mesures. Un clip enregistré
  depuis un pad vide prend cette longueur, et Rec s'arrête de lui-même à sa fin, le clip continuant en boucle.
- **Deux grilles réunies** : deux contrôleurs du même fichier (deux Launchpad, deux APC mini) ouverts sur
  deux ports font une grille deux fois plus large : le cadre du second est à côté de celui du premier et le suit.
  **Settings > Controllers > Two grids: one** (activé par défaut) les sépare.
- **Vertical ou horizontal** (Indus, 20/12/2026) : **Settings > Controllers > Session** fait tourner les pads
  d'un quart : **Horizontal**, une rangée par piste et une colonne par pattern (les 4 rangées du Fire portent alors 4
  pistes et ses 16 colonnes 16 patterns) ; ses flèches, ses boutons PATTERN et GRID et ses boutons de scène tournent
  avec eux (les 4 boutons Mute/Solo du Fire deviennent les boutons de piste : les boutons à droite de la grille arrêtent
  alors la piste de leur rangée, ceux du dessous lancent le pattern de leur colonne). **As the window** (comme la
  fenêtre) par défaut (Indus, 22/12/2026) : les pads tournent avec le **Layout** de la fenêtre Session (5.14 du
  manuel) ; **Vertical** ou **Horizontal** les garde ainsi quoi que montre la fenêtre. Pas sur une grille dont la rangée du haut est la
  navigation, ni sur les pages batterie, patterns, gammes ou projets, ni pendant la vérification ou l'apprentissage
  des pads.

### 2.3 Piano Roll : le pas à pas

Une colonne est un pas de la piste courante du pattern courant, une rangée une note : la rangée du bas le do de la
piste, un demi-ton par rangée vers le haut (une piste de percussions : les rangées de ses pads). Une note s'allume dans
la couleur de la piste, le pas joué en vert. Un pad écrit une note (à la longueur de la figure de saisie) ou retire la
note qu'il montre, en une étape d'annulation, et la joue. Les flèches avancent de la moitié des pads : haut et bas de
quelques demi-tons, gauche et droite de quelques pas.

Le premier pas d'une note est allumé à 100 %, les pas qu'elle tient ensuite atténués (un quart de la couleur en RVB,
jaune pâle par vélocité ; `colors.held` dans un fichier) : plusieurs notes frappées à la suite se distinguent d'une note
tenue. Le pas joué est vert, jamais dans la couleur de la piste. Les boutons de scène (Mute/Solo du
Fire) coupent la piste courante, avec Shift la mettent en solo, allumés tant qu'on l'entend, bleus en solo.

### 2.4b Tracker : les lignes

Quand le Tracker est devant (et que sa colonne Session ne pilote pas la grille), la grille est son pattern comme le
Channel Rack de FL Studio : une rangée par piste, une colonne par ligne, la première ligne d'une note allumée,
les lignes qu'elle tient atténuées, la ligne jouée en vert. Un pad pose une note sur sa ligne (le do de la piste, ou
son premier son de batterie, à la longueur de la figure de saisie) ou retire la note qui y commence ; sa piste devient
la piste courante. Les flèches avancent de la moitié des pads (lignes à gauche et à droite, pistes en haut et en bas) ;
les boutons de scène coupent et mettent en solo la piste de la rangée.

**Vertical** (Indus, 20/12/2026 ; **Settings > Controllers > Tracker**) : la grille tournée d'un quart, comme
la fenêtre du Tracker la montre : une colonne par piste et les lignes vers le bas, les flèches et les boutons tournés
avec elle (les boutons de piste coupent et mettent alors en solo la piste de la colonne). Vertical par défaut sur une
grille de 8 rangées ou plus (Launchpad, Push, APC), horizontal sur les 4 rangées du Fire et les grilles plus petites.
Les lignes d'une piste (le FLkey) ne tournent pas.

**Le cadre** (Indus, 21/12/2026) : le Tracker entoure en rouge les lignes et les pistes couvertes par les pads
(en pointillés en monochrome), les seules lignes de la piste courante sur un FLkey ; quand les flèches le sortent de la
vue, la fenêtre défile pour le montrer (ses lignes, sauf en Centered, qui suit la ligne jouée). Le cadre est fermé
après la dernière colonne, piste Digidrum fusionnée dans la colonne de sa voix YM comprise ; en Centered pendant la
lecture, dans le Tracker comme dans le Piano Roll, il garde toutes ses lignes ou tous ses pas sur le pattern ou le clip
d'avant ou d'après (Indus, 23/12/2026).

**Toutes les lignes** (Indus, 22/12/2026) : les pads montrent autant de lignes qu'ils ont de colonnes (16 sur le
Fire), les autres atteintes par les flèches. En lecture, les pads suivent la ligne jouée page par page même sans le
Follow du Tracker ; à l'arrêt, ils vont à la page du curseur du Tracker quand il les quitte.

### 2.4 Sequencer : l'arrangement

Comme à l'écran, une colonne est une entrée du Song, une rangée une piste ; gauche et droite parcourent les
entrées, haut et bas les pistes. Une case est allumée là où la piste joue des notes dans l'entrée, l'entrée jouée en
vert. Un pad joue le Song depuis son entrée ; **Shift** + pad rend la piste muette dans cette entrée, ou la fait
rejouer ; un bouton de piste (sous une colonne) boucle son entrée.

Un **Back** du Song est déroulé : sa colonne disparaît, et les entrées qu'il rejoue le suivent autant de fois
qu'elles sont jouées, comme si le Song était écrit en entier ; un pad d'un passage rejoué joue depuis ce passage. Les
boutons de scène coupent la piste de leur rangée, avec Shift la mettent en solo.

### 2.5 Le clavier (vue Synth, ou activé)

Les pads jouent le son courant en clavier par quartes, comme sur un Push : un demi-ton par pad vers la droite, une
quarte par rangée vers le haut, depuis le do de l'octave du clavier en bas à gauche. Les do sont allumés, une note
tenue est verte ; une piste de percussions joue ses 8 pads. Haut et bas changent d'octave. Les notes s'enregistrent
comme celles d'un clavier MIDI pendant l'enregistrement. Ces pads, et ceux de la batterie (**Pads: drums**), sont joués
dès la frappe par le port lui-même : leurs notes partent vers le moteur avec l'heure de la frappe,
l'interface ne faisant que les allumer et les enregistrer ; un script qui lit les messages (`on_midi`), le Latch, ou
un pad pris par un bouton ou par la map du fichier les laissent à l'interface, à ses 30 images par seconde.

- **Gamme** (Settings > Controllers > Scale) : Chromatic (les quartes ci-dessus), ou une gamme (majeure,
  mineure, dorien, phrygien, lydien, mixolydien, locrien, mineure harmonique et mélodique, pentatoniques majeure et
  mineure, blues) et sa **tonique** (Root) : seules ses notes, un degré par pad vers la droite, la rangée suivante
  trois degrés plus haut ; les toniques sont allumées.
- **Répétition de notes** (Note repeat) : un pad tenu est refrappé à la cadence choisie, sur le tempo : 1/4,
  1/4T, 1/8, 1/8T, 1/16, 1/16T, 1/32, 1/32T. Settings > Controllers > **Note repeat**, les commandes `cmd:noteRepeat`
  (marche ou arrêt) et `cmd:noteRepeatRate` (cadence suivante), ou les pads à côté de la batterie 4 x 4. Le port les
  frappe lui-même, à la milliseconde, à la vélocité de la dernière frappe ou de la pression.
- **Pression** : l'aftertouch d'un pad tenu (polyphonique, ou celui du canal) va à sa note, comme celui d'un
  clavier MIDI : ce que la modulation du son lit de l'aftertouch suit le doigt.

### 2.6 Mixer

Trois façons, qui peuvent marcher ensemble :

- **Mackie Control** (Behringer X-Touch, iCON, Mackie MCU, Motif XS/XF/MOX/MOXF et Motif ES dans leur mode Remote...)
  : **Settings > Controllers > Mackie surface**. 8 tranches sur 8 pistes depuis la première de la banque (Bank < > par 8, Channel
  < > par 1) : fader, V-Pot, M, S, Select ; le 9e fader le Master ; transport ; faders motorisés, LED,
  couronnes, vumètres et écran suivent STYM2149.
  - **Modes des V-Pot**, par les boutons Assign, allumés selon le mode : **Pan** les panoramiques, **Send**
    les envois, **Plug-In** les Track FX de la piste courante, **Track** le son courant, **EQ** l'enveloppe,
    **Instrument** la page de potentiomètres propre à la surface (appuyé de nouveau : la page suivante). Hors Pan, la
    première ligne de l'écran montre les noms des 8 paramètres, la seconde leurs valeurs ; **Name/Value** inverse les
    lignes.
  - **Extension** : une Mackie XT (ou X-Touch Extender, iCON Platform X+) sur **Settings > Controllers >
    Mackie extender** porte les 8 pistes après celles de la surface ; Bank < > avance alors de 16. *Automatic
    (Extender)* prend le port dont le nom parle d'extender ou de XT.
- **Contrôleurs par banque** : le Launch Control XL, les nanoKONTROL, les sliders du Motif ES, les faders des
  Launchkey MK4 et FLkey. Leurs tranches suivent la **même banque** que la surface Mackie ; Track < > la déplace de 8
  et le Mixer défile pour la montrer. Leurs boutons de piste coupent, mettent en solo, arment ou sélectionnent selon
  le mode choisi.
- **Liaisons fixes** : tout contrôle appris par MIDI learn (`mixFad3` est toujours le fader de la piste 4).

Les voyants d'une piste qui ne joue rien restent éteints : une tranche sans piste du projet, une piste
éteinte (On) ou sans note dans aucun de ses patterns. Son fader, ses potentiomètres et ses boutons agissent toujours
sur elle.

### 2.7 Le son et le transport

Les 8 potentiomètres des claviers (Launchkey, FLkey, Komplete Kontrol, Maschine, BeatStep) tournent la **page de
potentiomètres** : `knob@0` à `knob@7` dans leurs fichiers. **Settings > Controllers > Knobs** choisit la
page, et les commandes `cmd:knobPage` et `cmd:knobPagePrev` la font avancer depuis un bouton. Le bouton d'un
contrôleur ne change que sa propre page : deux claviers peuvent tourner deux pages ; Settings les remet
toutes à une seule. **Follow the window** (dernière entrée de Knobs) choisit la page selon la fenêtre devant :
Mixer et Session le Mixer, Track FX sa page, Modulation sa page, les autres Sound.

| Page | Les 8 potentiomètres |
|---|---|
| Sound (par défaut) | volume, fréquence d'enveloppe, période de bruit, profondeur et vitesse du vibrato, niveau, attaque de bruit, glide |
| Envelope | attaque, déclin, maintien, relâchement, balayage, durée du balayage, retard du vibrato, volume sub |
| Mixer | les volumes de la banque de 8 du Mixer |
| Pan | les panoramiques de la banque de 8 du Mixer |
| Track FX | le Send, le Cutoff, la Resonance, l'enveloppe du filtre, le Drive, le temps, la réinjection et le mixage du délai de la piste courante |
| Modulation | la vitesse et la profondeur des LFO 1 et 2, la longueur de la table, la profondeur, la vitesse et le retard du vibrato |

Un potentiomètre d'une page, ou une tranche de la banque (`@n`), montre ce qu'il règle et sa valeur une seconde dans
une bulle en bas du bureau (« Pan 3: -20 »), et sur l'écran des contrôleurs qui en ont un (`display`, 5.2). Un
potentiomètre reprend la nouvelle valeur au changement de page (Pickup). Leurs boutons de transport pilotent celui de
STYM2149. Les numéros de CC de la norme MIDI (modulation, CC 70 à 84...) sont dans le manuel principal, section 7.3.

**Enregistrer les mouvements** : **Rec** activé et le Song en lecture, un potentiomètre, un fader ou un V-Pot
bougé écrit la courbe d'automation de son paramètre aux pas joués, comme une main qui la dessine : les points qu'il
recouvre sont remplacés, le premier mouvement d'une prise fait une étape d'annulation, et la courbe s'affiche sous sa
piste dans le Sequencer. En Authentic 3ch et Multi-PSG, seuls les paramètres que joue la routine de replay 68000
s'enregistrent.

### 2.8 Éditer sans la souris

Indus, 12/12/2026 (lot 3) : les commandes ci-dessous s'apprennent dans la MIDI map (*Command*), ou s'écrivent
dans la `map` d'un contrôleur. Le mode DAW du Launchkey les a sur ses propres boutons.

| Commande | Ce qu'elle fait |
|---|---|
| `cmd:cursorUp`, `cmd:cursorDown`, `cmd:cursorLeft`, `cmd:cursorRight` | le curseur de la fenêtre devant, comme ses flèches (Tracker, Piano Roll, Sequencer, Session) |
| `cmd:cursorPageUp`, `cmd:cursorPageDown` | une page vers le haut ou le bas, comme Page Up et Page Down |
| `cmd:stepRecord` | Step du Piano Roll et Edit du Tracker : les notes jouées écrites au curseur |
| `cmd:capture` | Capture MIDI : les notes jouées sur la piste courante sans Rec s'écrivent dans le pattern courant. En lecture : celles de sa dernière boucle, aux pas où elles ont été jouées. À l'arrêt : un pas chacune, les notes jouées ensemble sur un même pas |
| `cmd:nextWindow`, `cmd:prevWindow` | la fenêtre suivante ou précédente, comme Tab et Shift+Tab |
| `cmd:metronome`, `cmd:loop` | le métronome, la boucle |
| `cmd:tapTempo`, `cmd:tempoUp`, `cmd:tempoDown` | le tempo tapé, ou 1 BPM de plus ou de moins (montré dans la bulle) |
| `cmd:pause`, `cmd:bankPrev`, `cmd:bankNext` | Pause, et reprise de là ; la banque précédente ou suivante |
| `cmd:quantize` | les retards (`Dxx`) retirés des notes du clip courant |
| `cmd:duplicate` | la Session devant : le clip courant copié dans la première case vide en dessous ; une autre fenêtre : Ctrl+D dans celle-ci |

### 2.9 Vérifier un contrôleur, apprendre une grille inconnue

Indus, 12/12/2026 (lot 3). Dans **Settings > Controllers**, le menu de **Check** (cadre DEVELOPER, 1.3) :

- **Check pad by pad...** allume en vert chaque pad du port de la grille, puis chaque bouton de son fichier, l'un
  après l'autre. Appuyez sur celui qui est allumé : STYM2149 note ce qui est arrivé (son message, son canal et sa
  vélocité) et allume le suivant. **Espace** : celui qui est allumé n'existe pas ou ne s'allume pas ; **Échap**
  arrête. Le rapport est écrit à côté de vos contrôleurs (`check-<id>.txt`) et son total affiché : envoyez-le pour
  corriger un fichier d'usine.
- **Learn a new grid...** fait le fichier d'une grille que STYM2149 ne connaît pas. Réglez d'abord **Rows** et
  **Columns**, puis appuyez sur ses pads l'un après l'autre depuis le haut à gauche, rangée par rangée (**Espace** :
  pas de pad là). Le fichier `learned-<port>/controller.json` est écrit dans votre dossier de contrôleurs et lu
  aussitôt : sa grille, ses notes, son port. Après les pads, il demande les boutons autour de la grille :
  les boutons de scène, les boutons de piste, les boutons nommés (Shift, Session, Volume...), les quatre flèches et
  Play, une note ou un CC chacun (**Espace** : aucun ; **Échap** écrit le fichier avec ceux déjà appuyés). Ses
  couleurs restent à ajouter à la main (5.2).
- **Learn a keyboard...** fait le fichier d'un clavier dont les potentiomètres ou les boutons envoient
  d'autres numéros que ceux du clavier générique (4.15) : tournez ses 8 potentiomètres, bougez ses 9 faders (le 9e le
  Master), puis appuyez sur Play, Stop, Record, Loop, piste précédente et piste suivante, l'un après l'autre
  (**Espace** : aucun ; une commande déjà apprise est ignorée ; **Échap** écrit le fichier avec celles déjà apprises).
  Le fichier `learned-<port>/controller.json` (une table, sans grille) est écrit dans votre dossier de contrôleurs et
  lu aussitôt.

## 3. Le MIDI learn et la map MIDI

Chaque curseur et chaque bouton de STYM2149 peut être appris (manuel principal, section 7.6) :

1. **Options > MIDI learn**, cliquez sur un contrôle (ou choisissez une entrée de menu), tournez un potentiomètre ou
   appuyez sur un pad.
2. **Options > MIDI map** liste les liaisons : message, canal, contrôle, plage, inversion, reprise (Jump, Pickup,
   Scale), encodeur (absolu ou relatif), bouton (Toggle, Held), Back.
3. **Map** : la vôtre (**Global**, tous les projets) ou celle du projet (**Project**) ; **First** : celle qui l'emporte.
4. **Presets** : les maps de tous les contrôleurs, d'usine et les vôtres, chargées dans la map affichée ; **Keep the map
   shown as a preset...** garde la vôtre.
5. **Command** : apprend une commande plutôt qu'un contrôle : Play/Stop, Stop, Record, pattern suivant/précédent,
   piste suivante/précédente, annuler, rétablir, Panic, cadre Session à gauche/droite/haut/bas, banque du Mixer à
   gauche/droite, boutons de piste : mute/solo/armement/sélection.

Chaque contrôle a un **identifiant** : la colonne Control de la map MIDI le montre, et le fichier d'un contrôleur
l'utilise (annexe A). Un contrôle du Mixer suivi de `@n` est la tranche n de la banque de 8 pistes (`mixFad@0` le
premier fader de la banque) ; suivi de `@fn`, la colonne n du cadre rouge de la grille (`mixFad@f0` la première
piste du cadre) : les faders, potentiomètres et mutes des grilles (Push, APC40, APC mini, Fire, Launchpad Pro
MK3) suivent le cadre, comme dans Live. Un fader ou un potentiomètre d'une telle tranche reprend la valeur de la
nouvelle piste quand la banque ou le cadre bouge (*Pickup*) : il n'agit qu'une fois la valeur atteinte, au
lieu de la faire sauter.

Ce que vous apprenez passe avant le script et le fichier d'un contrôleur : un potentiomètre que son script
utilise (les pans, envois et page de potentiomètres du Launch Control XL 3) pilote le contrôle sur lequel vous l'avez
appris, et tant qu'un contrôle est armé, chaque message des contrôleurs va au MIDI learn.

**Par fenêtre ou par contrôleur ** : **Map by** dans la MIDI map liste les contrôles d'une fenêtre avec le
port de chaque liaison, ou ce que fait un contrôleur avec la fenêtre de chaque contrôle. Une liaison garde le port où
elle a été apprise et n'est écoutée que là (Any : tous les ports). Les lignes du fichier d'un contrôleur sont grises
et en lecture seule : un double-clic en copie une dans votre carte pour la modifier, et elle remplace alors la ligne
du fichier, affichée dessous en rouge (encadrée en monochrome) avec « Replaced by ... » ; **Copy to Global** copie
tout le fichier. Un clic sur le texte d'un contrôle l'encadre en vert ; **Show all** encadre tous les contrôles listés.

## 4. Les contrôleurs d'usine

Les numéros des fichiers d'usine viennent des documents et des réglages d'usine des fabricants. Les vélocités des
palettes, les pads des Maschine (qui dépendent du gabarit du Controller Editor de NI) et les contrôleurs marqués *à
vérifier* sont à vérifier sur chaque appareil : une correction, c'est une copie du fichier dans votre dossier (**Copy
this file to my folder**), et un retour à Indus / PRISM aide tout le monde.

### 4.1 Récapitulatif

| Fichier | Map | Pads | Couleurs |
|---|---|---|---|
| Ableton Push 1 (User mode) | encodeurs, transport | 8 x 8 | palette |
| Ableton Push 2 / 3 (User mode, comme dans Live) | encodeurs Mix (volume, pan, send) ou Device, Master, tempo, Accent, Repeat, Note, Layout, Clip, Browse, rangée du haut, touch strip | 8 x 8 | les 16 couleurs de piste écrites dans sa palette à l'ouverture, pulsation |
| Akai APC mini | faders | 8 x 8 | vert, rouge, jaune |
| Akai APC mini mk2 | faders | 8 x 8 | palette, pulsation |
| Akai APC40 mkII | faders, transport | 5 x 8 | palette, pulsation |
| Akai Fire | comme dans FL Studio : STEP, NOTE, DRUM, PERFORM, PATTERN/SONG, BROWSER, fonctions Shift, potentiomètres sur la page de potentiomètres, écran OLED ; la molette Select déplace le cadre rouge d'une colonne par cran, avec Shift d'une rangée ; Mute/Solo 1-4 = boutons de scène sur la grille | 4 x 16 | RVB par SysEx ; script pour les lumières du transport |
| Arturia BeatStep (relative) | 8 encodeurs sur la page de potentiomètres | - | - |
| Intuitive Instruments Exquis (Developer Mode, comme dans Ableton Live) | Notes (son propre clavier), Pistes, Session ; encodeurs sur les potentiomètres ou le mixer ; transport, annuler/rétablir, tempo | 4 x 7 clips, scènes, rangées Stop/Mute/Solo/Select | les 16 couleurs de piste écrites dans sa palette à l'ouverture ; script pour les boutons et au retour de ses réglages |
| KORG nanoKONTROL (scène 1) | faders, potentiomètres, mutes et solos par banque, le 9e fader le Master, transport | - | - |
| KORG nanoKONTROL2 | faders, potentiomètres, S/M/R par banque, allumés (mode LED External), transport, Track ◀ ▶ la banque | - | - |
| KORG nanoKONTROL Studio | faders, potentiomètres, Mute/Solo/Rec/Select par banque, allumés (transport à relever sur le matériel) | - | - |
| Native Instruments Maschine MK3 / + (MIDI mode) | gabarit STYM2149 : groupes = pistes, Pad Mode / Keyboard / Pattern / Scene / Arranger, Fixed Vel, Note Repeat, transport, pages de potentiomètres, encodeur 4 directions | 4 x 4 | vélocité |
| Native Instruments Maschine Studio (MIDI mode) | gabarit STYM2149, comme la MK3 | 4 x 4 | vélocité |
| Native Instruments Komplete Kontrol S49 / S61 / S88 MK2 (MIDI mode) | gabarit STYM2149 : 8 potentiomètres sur la page, transport, Undo/Redo, Quantize, encodeur 4 directions | - | LED du transport |
| Novation Launch Control XL, MK2 (template d'usine 1) | faders, panoramiques, sends par banque ; boutons de piste selon le mode (Mute, Solo, Record Arm, Device), allumés ; ◀ ▶ la banque | - | - |
| Novation Launch Control XL 3 (port DAW) | comme dans Live : faders, panoramiques, sends, Inserts par banque, page de potentiomètres ; rangées Solo/Arm et Mute/Select, allumées ; Page, Track, Play, Record ; écran : le potentiomètre tourné | - | palette |
| Novation FLkey 37 / 49 / 61 | 8 potentiomètres sur la page de potentiomètres (CC 21-28) ; faders (port DAW : CC 5-13) sur la banque du Mixer et le Master | - | - |
| Novation FLkey (port DAW) | potentiomètres, faders, flèches, transport, Capture, Quantize, Click, Undo | 2 x 8 | palette, pulsation |
| Novation Launchkey Mini MK4, Launchkey MK4 (25 à 88) | 8 potentiomètres sur la page de potentiomètres (CC 21-28) ; les faders du MK4 (port DAW : CC 5-13) sur la banque du Mixer et le Master | - | - |
| Novation Launchkey Mini MK4, Launchkey MK4 (port DAW) | potentiomètres, faders (MK4), flèches, transport, Capture, Quantize, Click, Undo ; écran : le potentiomètre tourné | 2 x 8, bouton de scène | palette, pulsation |
| Novation Launchpad, Launchpad S, Launchpad Mini (MK1, MK2 ; disposition X-Y) | flèches : banque et piste - / + | 8 x 8 | rouge, ambre, vert |
| Novation Launchpad MK2 (disposition Session) | flèches : banque et piste - / + | 8 x 8 | palette, pulsation |
| Novation Launchpad Pro (mode Programmer) | flèches, Record | 8 x 8 | palette |
| Autres contrôleurs de la liste : Launchkey MK3 / Mini MK3, Launch Control, APC Key 25 mk2, MPD218 / 226, MiniLab 3, Maschine Mikro MK3, Komplete Kontrol S MK3 / A / M, X-Touch Mini, BCF2000, BCR2000, nanoPAD2 | voir 4.17 | voir 4.17 | voir 4.17 |
| Novation Launchpad Mini MK3, X | flèches : banque et piste - / + ; X : Capture MIDI sur Record | 8 x 8 | palette, pulsation, RVB par script |
| Novation Launchpad Pro MK3 | flèches, Play, Record, Stop Clip ; boutons de piste 1-8 sur les mutes (hors grille de la Session) ; SETUP le métronome (script) | 8 x 8 | palette, pulsation, RVB par script |
| Yamaha MOTIF ES (sliders sur le Mixer) | CC 7 et 10 des canaux 1-16 sur les faders et panoramiques de la banque (hors de son mode Remote) | - | - |
| Clavier générique (port sans fichier sur le rôle Controller) | potentiomètres CC 70-77 et 21-28 sur la page des potentiomètres, CC 7 le volume de la piste courante, CC 115-118 et MMC le transport | - | - |
| Yamaha RS7000 (clavier sur les motifs) | CC 7 et 10 des canaux 1-16 : faders et panoramiques des pistes | ses 16 touches blanches (mi 3 à fa 4) sur 16 motifs ; fa# 3 et sol# 3 la banque ; script | aucun (un voyant jouerait ses sons) |

Les vélocités des palettes et les pads des Maschine (qui dépendent du gabarit du Controller Editor de NI) sont à
vérifier sur chaque appareil : une correction, c'est une copie du fichier dans votre dossier.

**État de chaque fichier**. Rien n'est garanti : STYM2149 est un logiciel libre et gratuit, fourni tel quel,
sans aucune garantie (articles 15 et 16 de la GNU AGPLv3), et cela vaut aussi pour les contrôleurs, même ceux marqués
*Testé*. *D'après la documentation* : le fichier a été écrit d'après le guide de programmation du constructeur, sans
avoir été essayé sur l'appareil ; *À tester* : un appareil est là pour l'essayer ; *Testé en partie*, *Testé* :
essayé, avec la date, le testeur et le firmware. **Settings > Controllers > Status** montre l'état du contrôleur en
service. Un rapport de test (2.9) aide à faire monter un fichier. Les noms de produits sont des marques de leurs
propriétaires ; STYM2149 n'a aucun lien avec eux. Ce tableau est fait depuis les fichiers
(`tools/docs/controller_status.py`).

<!-- controller-status:begin -->
| Contrôleur | Fichier | État | Détails |
|---|---|---|---|
| Ableton Push 1 (User mode) | `ableton-push-1` | D'après la documentation | - |
| Ableton Push 2 / 3 (User mode) | `ableton-push-2-3` | D'après la documentation | - |
| Akai APC Key 25 mk2 | `akai-apc-key-25-mk2` | D'après la documentation | - |
| Akai APC mini | `akai-apc-mini` | D'après la documentation | - |
| Akai APC mini mk2 | `akai-apc-mini-mk2` | D'après la documentation | - |
| Akai APC40 mkII | `akai-apc40-mk2` | D'après la documentation | - |
| Akai Fire | `akai-fire` | Testé | le 2026-12-23, par Indus |
| Akai MPD218 (preset 1) | `akai-mpd218` | D'après la documentation | - |
| Akai MPD226 (preset 1, pads only) | `akai-mpd226` | D'après la documentation | - |
| Arturia BeatStep (relative) | `arturia-beatstep` | D'après la documentation | - |
| Arturia MiniLab 3 | `arturia-minilab-3` | D'après la documentation | - |
| Behringer BCF2000 (preset 1) | `behringer-bcf2000` | D'après la documentation | - |
| Behringer BCR2000 (preset 1) | `behringer-bcr2000` | D'après la documentation | - |
| Behringer X-Touch Mini (standard mode, layer A) | `behringer-x-touch-mini` | D'après la documentation | - |
| Generic keyboard | `generic-keyboard` | D'après la documentation | - |
| Intuitive Instruments Exquis | `intuitive-exquis` | À tester | par Indus |
| KORG nanoKONTROL | `korg-nanokontrol` | D'après la documentation | - |
| KORG nanoKONTROL Studio | `korg-nanokontrol-studio` | D'après la documentation | - |
| KORG nanoKONTROL2 | `korg-nanokontrol2` | D'après la documentation | - |
| KORG nanoPAD2 (scene 1) | `korg-nanopad2` | D'après la documentation | - |
| Native Instruments Komplete Kontrol A and M (MIDI mode) | `ni-komplete-kontrol-a-m` | D'après la documentation | Controller Editor template STYM2149 |
| Native Instruments Komplete Kontrol S MK2 / MK3, A, M (DAW mode) | `ni-komplete-kontrol-daw` | À tester | par Indus, Kontrol S49 MK2; NI's Host Integration must run |
| Native Instruments Komplete Kontrol S49 / S61 / S88 MK2 (MIDI mode) | `ni-komplete-kontrol-s-mk2` | À tester | par Indus, Kontrol S49 MK2; Controller Editor template STYM2149 |
| Native Instruments Komplete Kontrol S49 / S61 / S88 MK3 (MIDI mode) | `ni-komplete-kontrol-s-mk3` | D'après la documentation | Controller Editor template STYM2149 |
| Native Instruments Maschine Mikro MK3 (MIDI mode) | `ni-maschine-mikro-mk3` | D'après la documentation | Controller Editor template STYM2149 |
| Native Instruments Maschine MK3 / + (MIDI mode) | `ni-maschine-mk3` | À tester | par Indus, Maschine+ in controller mode; Controller Editor template STYM2149 |
| Native Instruments Maschine Studio (MIDI mode) | `ni-maschine-studio` | À tester | par Indus, for sale: test first; Controller Editor template STYM2149 |
| Novation FLkey 37 / 49 / 61 | `novation-flkey` | À tester | par Indus, FLkey 37, for sale: test first |
| Novation FLkey 2 (DAW mode) | `novation-flkey-2-daw` | D'après la documentation | after the facts of FL Studio's script |
| Novation FLkey 37 / 49 / 61 (DAW mode) | `novation-flkey-daw` | À tester | par Indus, FLkey 37, for sale: test first |
| Novation Launch Control (factory template 1) | `novation-launch-control` | D'après la documentation | - |
| Novation Launch Control XL (MK1, MK2) | `novation-launch-control-xl` | D'après la documentation | - |
| Novation Launch Control XL 3 (DAW mode) | `novation-launch-control-xl-3` | À tester | par Indus, Launch Control XL 3 |
| Novation Launchkey Mini MK3 (DAW mode) | `novation-launchkey-mini-mk3-daw` | D'après la documentation | - |
| Novation Launchkey Mini MK4 | `novation-launchkey-mini-mk4` | À tester | par Indus, Launchkey Mini 25 MK4 |
| Novation Launchkey Mini MK4 (DAW mode) | `novation-launchkey-mini-mk4-daw` | À tester | par Indus, Launchkey Mini 25 MK4 |
| Novation Launchkey MK3 (DAW mode) | `novation-launchkey-mk3-daw` | D'après la documentation | - |
| Novation Launchkey MK4 (25 to 88) | `novation-launchkey-mk4` | À tester | par Indus, Launchkey 49 MK4 |
| Novation Launchkey MK4 (DAW mode) | `novation-launchkey-mk4-daw` | À tester | par Indus, Launchkey 49 MK4 |
| Novation Launchpad Mini MK3 | `novation-launchpad-mini-mk3` | D'après la documentation | - |
| Novation Launchpad MK2 | `novation-launchpad-mk2` | D'après la documentation | - |
| Novation Launchpad Pro | `novation-launchpad-pro` | D'après la documentation | - |
| Novation Launchpad Pro MK3 | `novation-launchpad-pro-mk3` | Testé | le 2026-12-23, par Indus |
| Novation Launchpad, Launchpad S, Launchpad Mini | `novation-launchpad-s` | D'après la documentation | - |
| Novation Launchpad X | `novation-launchpad-x` | D'après la documentation | - |
| Yamaha MOTIF ES (sliders on the Mixer) | `yamaha-motif-es` | À tester | par Indus, Motif ES6 |
| Yamaha RS7000 (keyboard on patterns) | `yamaha-rs7000` | À tester | par Indus |
<!-- controller-status:end -->

### 4.2 Novation Launchpad Pro MK3

Grille 8 x 8, RVB (STYM2149 le met en mode Programmer à l'ouverture du port), des boutons tout autour :

| Bouton | Dans STYM2149 |
|---|---|
| les 8 **>** à droite | les scènes des rangées du cadre |
| les 8 boutons de piste sous la grille | arrêtent, coupent, mettent en solo ou arment leur piste, selon le mode choisi ; éteints sous une piste qui ne joue rien |
| Stop Clip, Mute, Solo, Record Arm | le mode des boutons de piste ; Shift + Record Arm : Undo, Shift + Mute : Redo |
| Volume, Pan, Sends | les colonnes de la grille en faders des pistes du cadre, Mixer ouvert ou fermé ; un pad règle le paramètre de la piste lui-même, le Mixer suit s'il est ouvert. Dans toutes les fenêtres : le Volume du Piano Roll une colonne par note, les pads son VOL (0 à 15) ; le Sequencer et les Lignes du Tracker une rangée par piste, les pads depuis la gauche ; le clavier, les accords et la batterie les pistes du cadre ; une autre fenêtre devant ramène les clips. Shift + pad : à mi-chemin du pad du dessous. Shift + Volume : le Master sur la dernière colonne. Chaque pad un pas d'annulation, écrit dans l'automation du Song pendant Rec ; les deux côtés d'une piste stéréo non liée |
| Device | les colonnes de la grille en faders des 8 réglages de la page de potentiomètres (Settings > Controllers > Knobs : Sound, Envelope, Mixer, Pan, Track FX, Modulation) sur la piste courante ; Device à nouveau : la page suivante ; Shift + Device (Tempo) : tap tempo |
| Fixed Length | allume ou éteint la longueur fixe des clips enregistrés (Rec > Fixed length de la Session, la dernière longueur) ; Shift + Fixed Length : la longueur suivante, 1, 2, 4 ou 8 mesures ; allumé tant qu'elle est active |
| flèches | le cadre (Session), pas et notes (Piano Roll), entrées (Sequencer), octave (clavier) |
| Session | la Session devant et ses clips sur la grille, depuis le clavier, le Piano Roll ou le Sequencer ; tenu là : la vue d'ensemble |
| Note | le Piano Roll devant, ses pas sur la grille ; Note à nouveau : le clavier (dans la gamme de Settings > Controllers) et retour |
| Chord | le clavier d'accords : une colonne par degré de la gamme de Settings > Controllers (la gamme majeure si chromatique) depuis la fondamentale de l'octave du clavier ; la moitié basse des rangées les triades, la moitié haute les accords de septième, chaque rangée d'une moitié le renversement suivant ; les flèches changent d'octave ; Chord à nouveau ou Session : la grille de la fenêtre |
| Custom | le Tracker devant, ses lignes sur la grille (une rangée par piste, une colonne par ligne), comme le bouton Tracker du Fire |
| Sequencer | le Sequencer devant, ses entrées sur la grille |
| Projects | le projet ouvert suivant (menu Projects) ; Shift + Projects (Save) : enregistre le projet courant, comme ^S ; tenu : les projets ouverts sur la grille, un pad passe à l'un d'eux |
| Shift, Clear, Duplicate, Quantize | avec un pad : éditer, vider, dupliquer, quantifier un clip |
| Record, Play, Stop | le transport, allumé (Play vert pendant la lecture) ; Record arme le Rec de la fenêtre devant, Shift + Record le Rec des clips |
| Shift + Note | la page des gammes : la rangée du haut les 12 toniques, les rangées suivantes les gammes de Settings > Controllers ; celles en cours allumées |
| SETUP (en bas à gauche) | allume ou coupe le métronome (il envoie un changement d'écran, et le Launchpad est remis en mode Programmer juste après) |
| le logo | vert pendant la lecture, rouge pendant l'enregistrement, blanc quand le métronome s'entend, faible sinon |

Les notes sur la grille (pas du Piano Roll, lignes du Tracker) : un pad écrit sa note avec la vélocité du pad en
VOL (0 à 15 ; avec l'accent du Fire, 15 ou 12) ; tenir un pad et en presser un autre à sa droite sur la même rangée donne
cette longueur à la note ; un pad sur une note l'efface au relâchement (sauf s'il a donné une longueur). Delete + pad
efface une note, Duplicate + pad la copie juste après elle, Quantize + pad retire son retard ; dans l'arrangement du
Sequencer, Delete + pad retire l'entrée et Duplicate + pad la duplique. Une ligne du Tracker prend la dernière note jouée
au clavier (ou sur la grille), par rapport à l'octave de la piste. Le clavier allume les notes que joue la piste
courante. Les faders de la page de potentiomètres qui vont sous et au-dessus de 0 (panoramique, désaccord) partent du
milieu.

### 4.3 Les autres Launchpad

| Modèle | Mode à utiliser | Ce qui change |
|---|---|---|
| Launchpad X, Mini MK3 | Programmer (réglé par STYM2149) | rangée du haut : flèches, Session ; colonne de droite : scènes ; X : Note = le clavier (mode Note de Live), Capture MIDI = capture ; Mini MK3 : Drums = la batterie 4 x 4, Keys = le clavier |
| Launchpad MK2 | disposition Session | flèches et Session en haut ; scènes à droite ; palette, pulsation ; User 1 = la batterie 4 x 4, User 2 = le clavier, comme dans Live ; Mixer = les modes du mixeur sur les boutons de scène |
| Launchpad Pro (premier) | Programmer | comme le Pro MK3, sans Play ; palette ; Note = le clavier |
| Launchpad, S, Mini MK1/MK2 | disposition X-Y | rouge, ambre et vert seulement ; flèches banque et pistes ; User 1 = la batterie, User 2 = le clavier ; Mixer comme sur le MK2 |

### 4.4 Ableton Push 1, Push 2 / 3

Mode **User** (appuyer sur User). Grille 8 x 8 ; les encodeurs au-dessus sur les faders des pistes 1 à 8 ; boutons de
scène à droite, les deux rangées de boutons sous l'écran comme boutons de piste ; Stop, Mute, Solo, Volume, Pan
(Push 1), Shift, Session, Delete, Duplicate, Quantize, Record comme sur le Launchpad Pro MK3 ; Play, Undo, les flèches.
Les Push 2/3 reçoivent les 16 couleurs de piste dans leur palette à l'ouverture du port. L'écran n'est pas écrit.

**Push 2 / 3 comme dans Live.** La grille, les boutons de scène et de piste, Stop Clip, Mute, Solo, Shift,
Session, Delete, Duplicate, Quantize, Record, Play, Undo et les flèches comme ci-dessus ; les pads en aftertouch
polyphonique (réglé à l'ouverture, pour la modulation ; la sensibilité des pads reste celle du Push). Les
encodeurs 1-8 tournent les pistes du cadre rouge : **Mix** leurs volumes, puis panoramiques, puis sends à chaque appui
(Push 3 : **Volume** et **Pan/Send**), **Device** la page de potentiomètres (2.7) ; en toucher un écrit sa valeur dans
le journal. Encodeur Master : le Master ; encodeur de tempo : le tempo (Shift : le pattern) ; l'encodeur de swing
(Push 2) ou le bouton de position (Push 3) et **Page ◀ ▶** : la page de potentiomètres. La rangée de boutons du haut :
la piste du cadre devient la piste courante (allumée) ; celle du bas : les boutons de piste. **Tap Tempo**,
**Metronome**, **Repeat** (note repeat), **Accent** (les pads à 127), **Note** (le clavier), **Layout** (la batterie),
**Clip** (le Piano Roll), **Browse** (la fenêtre Instruments), **Octave - / +** (les rangées de la Session), Shift +
Undo : Redo ; la touch strip courbe la hauteur de l'instrument. Mix ne change plus les pads en faders. Les écrans
viendront après la 0.9.0.

### 4.5 Akai APC mini, APC mini mk2, APC40 mkII

| Modèle | Grille | Autour |
|---|---|---|
| APC mini | 8 x 8, vert / rouge / jaune | faders sur les volumes des pistes 1 à 8, boutons de piste (arrêtent leur clip), boutons de scène, Shift |
| APC mini mk2 | 8 x 8, palette RVB, pulsation | les mêmes |
| APC40 mkII | 5 x 8, palette, pulsation | faders, lancement de scène, Stop All Clips, Shift, Play, Record |

**Comme avec Ableton Live (Indus, 13/12/2026).**

APC mini et APC mini mk2 (les fonctions imprimées sous leurs boutons) :

| Contrôle | Dans STYM2149 |
|---|---|
| les 8 boutons de piste | **Clip Stop** (par défaut), **Solo**, **Mute**, **Rec Arm** ou **Select** des 8 pistes du cadre ; allumés : les pistes qui jouent, en solo, entendues, la courante |
| Shift + boutons de scène 1 à 5 | le mode des boutons de piste (allumé tant que Shift est tenu) |
| Shift + bouton de scène 8 | Stop All Clips |
| Shift + boutons de piste 1 à 4 | haut, bas, gauche, droite : le cadre |
| Shift + boutons de piste 5 à 8 | les faders sur **Volume** (par défaut), **Pan**, **Send** ou **Device** (la page de potentiomètres) |
| le 9e fader | le Master |

Sur le mk2, Shift + boutons de scène 6 et 7 (Drum, Note) restent les modes propres de l'APC.

APC40 mkII (son mode Ableton Live, réglé à l'ouverture) :

| Contrôle | Dans STYM2149 |
|---|---|
| Clip Stop, Track Select, Activator, Solo, Record Arm de chaque tranche | des 8 pistes du cadre : arrêter son clip, la rendre courante, la couper (allumé tant qu'elle s'entend), la mettre en solo, la rendre courante (armée) ; allumés selon leur état |
| les 8 potentiomètres de piste | **Pan** (par défaut), **Sends** ou **User** (la page de potentiomètres), choisis par PAN, SENDS, USER ; leurs anneaux suivent |
| les 8 potentiomètres Device | la page de potentiomètres ; Device ◀ ▶ et Bank ◀ ▶ la page précédente et suivante |
| le fader Master | le Master |
| le potentiomètre Tempo, Tap Tempo, Metronome | le tempo, tap tempo, le métronome |
| les flèches | le cadre (Shift : deux fois plus loin) |

Les numéros viennent des protocoles Akai de l'APC40 mkII et de l'APC mini (à vérifier sur le matériel).

### 4.6 Akai Fire

Grille 4 x 16, RVB par SysEx ; un script allume le transport. Il fonctionne comme dans FL Studio : **STEP**
met le Tracker devant (la grille ses lignes, 2.4b), **NOTE** le Piano Roll (de nouveau : le clavier), **DRUM** la
batterie 4 x 4 (de nouveau : retour), **PERFORM** la Session ; leurs voyants montrent le mode. **PATTERN/SONG** bascule
le mode Song, **BROWSER** montre ou cache la fenêtre Instruments. Avec **SHIFT** tenu, comme sérigraphié sous les
touches : PERFORM (OVERVIEW) le Sequencer, PATTERN/SONG (METRONOME) le métronome, DRUM (TAP) le tap tempo, REC (LOOP
REC) la boucle. Ses 4 potentiomètres tournent la page de potentiomètres (`knob@0` à `knob@3`), son bouton de mode des
potentiomètres change de page. Son **écran OLED** montre le mode, la piste, le pattern (et Song), le dernier
potentiomètre tourné avec sa valeur, le tempo et Play (8 lignes de 16 caractères dans la police GEM 8 x 8). Sur la
grille, Mute/Solo 1-4 lancent les scènes des quatre rangées dans la Session, et coupent (Shift : solo) les pistes
ailleurs ; Play, Stop, Record (orange pâle au repos, rouge en enregistrement) ; les flèches déplacent le cadre,
éteintes en butée. À vérifier sur le Fire : les vélocités des voyants et l'ordre des bits de l'écran.

, d'après les faits du script de FL Studio : **PATTERN ▲ ▼** choisissent le pattern précédent et suivant (dans la
Session : les rangées du cadre), Alt + ▼ le prochain pattern vide ; **ALT + GRID ◀ ▶** la fenêtre suivante et
précédente ; la **molette** change la tonique quand la page des gammes est affichée, les instruments (écoutés) quand la
fenêtre Instruments est ouverte, sinon le cadre ; un **appui** sur la molette charge l'instrument choisi dans la piste,
lance la scène du cadre dans la Session (Shift : Stop all clips), montre la page des gammes sur le clavier. Le bouton
de **mode des potentiomètres** : Shift passe des pages du son (Sound, Envelope, Modulation) à celles du mixeur (Mixer,
Pan, Track FX), Alt la page suivante du groupe ; ses quatre LED montrent la page. Toucher un potentiomètre montre sa
valeur sur l'écran. Avec **SHIFT** : STEP (ACCENT) l'accent (un pad à vélocité 64 ou plus s'écrit à 15, sinon 12),
NOTE (SNAP) l'aimantation du Piano Roll, PLAY (WAIT) Rec attend la première note pour lancer la lecture, STOP
(COUNTDOWN) une mesure de décompte, BROWSER (UNDO) Annuler. Les LED de rangée à gauche montrent les clips joués
(Session) ou la piste courante (Tracker, Sequencer). L'écran est envoyé au plus toutes les 50 ms.

, après les tests d'Indus sur son Fire : le Fire éteint son écran au bout d'environ 10 s sans message, STYM2149
le renvoie donc toutes les 5 s, et l'efface à la fermeture du port. **ALT** tenu fait des quatre potentiomètres les
potentiomètres 5 à 8 de la page (`knob@4` à `knob@7`), leurs noms à l'écran tant qu'il est tenu. La valeur d'un
potentiomètre tourné s'efface 1 s après son dernier changement, sauf si un potentiomètre est encore touché ; le tempo
montre ses décimales comme la bulle Tempo (`125.25 BPM`). **SHIFT** et **ALT** sont éteints au repos, orange tenus (`"heldOnly"`). Les couleurs
des 64 pads partent en un seul SysEx (`"batch": 7, "batchLength": 5`). En **DRUM**, les 8 colonnes de droite (9 à 16)
montrent les pas du pad de batterie touché en dernier, 4 rangées de 8 depuis le haut (32 pas) : un appui écrit ou
efface sa frappe (une étape d'annulation), le pas joué allumé ; **GRID ◀ ▶** changent de page par 32 pas (retour à la dernière page qui existe quand le pattern raccourcit) ; l'écran
nomme l'instrument du pad (`DRUM  Kick`). Les pas d'un
pad Chipdrum s'affichent sur une piste Chipdrum, ceux d'un pad Digidrum sur une piste Digidrum. Le Fire est reconnu à
son `"screen": "fire"`, quel que soit le nom du port.

### 4.7 Intuitive Instruments Exquis

Il fonctionne comme avec Ableton Live. Son mode Developer est réglé par le script ; sa palette reçoit les 16
couleurs de piste à l'ouverture.

| Bouton | Effet |
|---|---|
| **Loop** (clic) | **Notes** : l'Exquis joue son propre clavier (sa gamme, son octave, les bends et pressions MPE) sur la piste courante ; ses 4 encodeurs tournent la page de potentiomètres, un appui passe à la page suivante. Notes est le mode à l'ouverture. |
| **Loop** (maintenu 0,3 s) | **Pistes** : chaque pad au-dessus de la rangée du bas est une piste ; un pad choisit la piste courante. Les trois premiers encodeurs tournent son volume, son panoramique et son envoi ; haut : le métronome, bas : tap tempo. |
| **Session** | La Session comme dans Live : 4 pistes x 7 rangées de clips, le pad de droite de chaque rangée sa scène ; dessous, les rangées **Stop** (Stop all à leur droite), **Mute**, **Solo** et **Select** des 4 pistes du cadre, et **Duplicate**. Le curseur déplace le cadre de 4 pistes, haut et bas de rangées. Les encodeurs tournent le volume, le panoramique ou l'envoi des 4 pistes ; un appui sur l'un des trois premiers encodeurs choisit lequel. |
| **Session** (maintenu) | Haut : le métronome ; bas : tap tempo. |
| **Play**, **Rec** | Lecture/arrêt, enregistrement. |
| **Gauche**, **droite** | Annuler, rétablir, allumés quand il y a quelque chose à annuler ou rétablir. |
| **Haut**, **bas** (Notes) | L'octave, -4 à +4 ; leurs voyants montrent dans quel sens elle est décalée. |
| **Curseur** (Session) | Place le cadre d'un quart des pistes par pad, comme les banques du Mixer. |
| **Pads du bord** (Session) | Aux places du script de Live : Select gauche Quantize et droite Delete (tenus, avec un clip) ; Mute gauche Stop all et droite nouvelle scène (tenus une demi-seconde). |
| **Settings**, **Sound** | Ses propres menus, laissés à l'Exquis tant qu'ils sont ouverts ; dans Settings, l'appui sur le tempo tape le tempo. |

En Notes et en Session, l'appui sur le quatrième encodeur choisit le Send B ; en Pistes, le quatrième encodeur règle le
tempo. En Session, l'Exquis suit la fenêtre devant, comme toutes les grilles.

L'Exquis et STYM2149 partagent le tempo, dans les deux sens, ainsi que la tonique et la gamme de Settings > Controllers
(Chromatic laisse à l'Exquis sa propre gamme). Ses encodeurs sont d'autant plus sombres que ce qu'ils règlent est bas,
et leurs CC en Notes sont lus sur l'Exquis, tels que réglés dans son application.

Les flèches haut et bas sont maintenant dans le bon sens (elles étaient inversées).

### 4.8 Native Instruments Maschine, Komplete Kontrol

**Mode MIDI avec le gabarit « STYM2149 »** (Shift + Channel sur la Maschine, le mode MIDI du contrôleur sur
le Kontrol). Faites une fois, dans le Controller Editor de NI, un gabarit nommé STYM2149 avec ces affectations (un
pilote natif, écrans compris, viendra après la 0.9.0). Une Maschine envoie son mode MIDI sur son port **Virtual**
(« MASCHINE Plus Virtual », « Maschine Studio Virtual »...), celui que STYM2149 reconnaît : son autre port est celui de
ses prises MIDI DIN :

| Contrôle | Message |
|---|---|
| Pads 1-16 (1 en bas à gauche) | notes 36-51, canal 1, aftertouch polyphonique actif |
| Potentiomètres 1-8 | CC 14-21, canal 1, absolus |
| Chaque bouton | CC sur le canal 16, *Gate* (127 appuyé, 0 relâché), LED *for MIDI in* |
| Maschine : Group A-H | CC 20-27 |
| Maschine : Play, Rec, Stop, Restart, Erase, Tap, Follow, Shift | CC 40-47 |
| Maschine : Pad Mode, Keyboard, Chords, Step, Fixed Vel, Note Repeat | CC 48-53 |
| Maschine : Scene, Pattern, Events, Variation, Duplicate, Select, Solo, Mute | CC 54-61 |
| Maschine : Mixer, Plug-in, Browser, Arranger, Volume, Swing, Tempo, Auto | CC 62-69 |
| Page ◀ ▶ | CC 70, 71 |
| Encodeur 4 directions (Maschine Studio : la molette) | rotation CC 72 relatif (64 immobile), appui 73, gauche 74, droite 75, haut 76, bas 77 |
| Kontrol : Play, Rec, Stop, Loop, Metro, Tempo, Undo, Quantize, Shift | CC 40-48 |
| Kontrol : Mixer, Plug-in, Browse | CC 62-64 |

**Maschine Studio, MK3, Maschine+** (comme dans Maschine) : Group A-H la piste de la banque du Mixer (Shift + Group :
la banque, A = pistes 1-8, B = 9-16… ; Mute ou Solo tenu + Group : son mute ou son solo), allumés (la piste courante
plus vive) ; Pad Mode les pads de batterie, Keyboard le clavier, Arranger les clips, Pattern le Piano Roll, Scene le
Sequencer, Step l'enregistrement pas à pas ; Fixed Vel les pads à 127 ; Note Repeat ; Shift + pad 1, 2, 5 Undo, Redo,
Quantize ; Duplicate ; Play, Stop, Rec, Restart, Tap (Shift + Tap : le métronome) ; Plug-in la page de potentiomètres
Sound, Mixer et Volume la page Mixer, Browser la fenêtre Instruments, Page ◀ ▶ la page de potentiomètres ; l'encodeur
le tempo (Shift : le pattern), gauche / droite la piste, haut / bas les rangées de la Session. Pads 4 x 4 allumés par
la vélocité.

**Komplete Kontrol S MK2 / S MK3, A, M en mode DAW** (d'après la Host Integration de NI telle que FL Studio
l'utilise ; à tester sur le S49 MK2) : donner au port « Komplete Kontrol DAW - 1 » (ou « KONTROL S49 MK3 DAW »...) le
rôle **Controller**. La Host Integration de NI (NIHIA, installée avec Komplete Kontrol) doit tourner. À l'ouverture
STYM2149 dit bonjour (`BF 01 03`), à la fermeture au revoir (`BF 02 01`). Play, Restart, Rec, Count-in, Stop, Clear
(Delete tenu pour les pads), Loop, Metronome, Tempo (tap), Undo, Redo, Quantize, Auto (enregistrer les clips) ; Mute et
Solo de la piste courante ; l'encodeur 4 directions : gauche / droite la piste, haut / bas le pattern, tourné le
cadre, les boutons Bank la banque, appuyé l'action de la molette (Shift : la fenêtre Instruments). Les 8 potentiomètres :
les volumes de la banque du Mixer, Shift les panoramiques. L'écran et les voyants sous les potentiomètres : nom,
volume, panoramique, mute, solo de chaque piste et la piste courante.

**Komplete Kontrol S49 / S61 / S88 MK2 (gabarit MIDI)** : les touches jouent, 8 potentiomètres sur la page de potentiomètres (2.7) ;
Play, Rec, Stop, Loop, Metro, Tempo (tap), Undo (Shift : Redo), Quantize ; Mixer et Plug-in les pages Mixer et Sound,
Browse la fenêtre Instruments ; l'encodeur le tempo (Shift : le pattern), gauche / droite la piste, haut / bas la page
de potentiomètres.

### 4.9 Novation Launchkey MK4, Launchkey Mini MK4, FLkey, FLkey 2

Claviers : les touches jouent la piste courante sur leur port MIDI (rôle **Keyboard**) ; le reste passe par leur second
port, le **port DAW** (« Launchkey 49 MK4 DAW », « MIDIIN2 (Launchkey 49 MK4) » sous Windows), qui a un fichier d'usine :
lui donner le rôle **Controller** dans Settings > Controllers (reconnu, il s'ouvre tout seul). À l'ouverture le clavier
passe en mode DAW (`9F 0C 7F`) ; il en sort à la fermeture. Le Launchkey et le FLkey sont le même clavier (Indus) : les
mêmes messages, les fonctions sérigraphiées sur chacun.

**Le rôle Screen** (Indus, 23/12/2026 ; dans l'application autonome). Le port des touches en rôle **Keyboard** et le port DAW sans rôle
donné, le port DAW du Launchkey MK4 et du Mini MK4 s'ouvre tout seul avec le rôle **Screen**, son entrée activée ou non
dans Audio/MIDI settings : le clavier passe en mode DAW pour son seul écran (la piste, le pattern, le potentiomètre
tourné), ses pads sur la disposition Drum autonome et ses encodeurs (et les faders du MK4) sur le Custom Mode 1, pour
qu'ils continuent d'envoyer leur MIDI standard sur le port des touches ; ses boutons de transport et ses flèches, que
le mode DAW envoie sur le port DAW, marchent comme ci-dessous. **Off** sur cette ligne du cadre PORTS le garde fermé ;
**Controller** donne tout le tableau ci-dessous. Un fichier le dit par `"screen": true` (5.1), son script lisant
`stym.role()`. L'écran nomme le pattern comme STYM2149, *Pattern B1*.

**Launchkey MK4 et Mini MK4, comme avec Ableton Live** (d'après le *Programmer's Reference Guide* v2
de Novation et le script de Live) :

| Contrôle | Dans STYM2149 |
|---|---|
| les 16 pads (DAW) | 2 rangées x 8 pistes de clips aux couleurs des pistes, pulsant pendant la lecture, sous le cadre rouge |
| les pads en mode **Drum** | les Chipdrums et Digidrums de la piste courante, éclairés à sa couleur, la note jouée en blanc |
| **>** | la scène de la rangée du haut ; allumé en vert quand un clip de cette rangée joue, faiblement s'il y a des clips |
| **...** / **Func** (CC 105), seul | la rangée du bas en **Stop**, puis **Solo**, puis **Mute** des 8 pistes du cadre, puis de nouveau les clips |
| **Func** maintenu + un pad | rangée du haut : Undo, Redo, Duplicate, Quantize, Capture, Metronome, Tap tempo, Loop ; rangée du bas : Tempo -, Tempo +, Save, fenêtre suivante, Step, Song / Pattern, Stop all, Pause ; les pads allumés de leurs couleurs tant que Func est tenu, le nom de la commande sur l'écran |
| **Func** maintenu + un encodeur (Plugin) | la page de potentiomètres suivante tant que Func est tenu, retour au relâcher |
| haut / bas | le cadre, une banque plus haut ou plus bas |
| Track ◀ ▶ | la piste courante ; le cadre la suit. Shift : la piste sans déplacer le cadre |
| encodeurs (relatifs), **Plugin** | la page de potentiomètres (2.7) ; les boutons de page : la page précédente ou suivante |
| encodeurs, **Mixer** / **Sends** | les volumes ou panoramiques / les envois de la banque du Mixer |
| encodeurs, **Transport** | le tempo, le pattern, la page de potentiomètres |
| faders (49, 61, 88) | la banque du Mixer et le Master (CC 5-13) |
| les boutons sous les faders | Mute des 8 pistes de la banque (allumés quand on les entend), ou Select après **Arm/Select** (la piste courante vive) |
| Play, Stop, Record, Loop, Capture MIDI, Quantise, Click, Undo | ceux de STYM2149 (2.8) ; Shift + Undo : Redo |
| Shift + Play / Record / haut / bas | Pause (et reprise de là), Capture, la banque précédente / suivante ; Shift + un encodeur : réglage fin, au huitième du pas. Sur le Mini, dont le Stop est Shift + Play, la Pause est sur Func + le dernier pad |
| l'écran | la piste et le pattern ; le potentiomètre tourné et sa valeur, le mode des encodeurs choisi (Plugin nommé Knobs) ; le tempo avec ses décimales ; les accents retirés (é devient e), l'écran propre au Launchkey et ses valeurs brutes coupé |

Les encodeurs sont relatifs : ils ne sautent jamais. Shift est lu sur son propre canal (canal 7, CC 63). Les modes Arp,
Scale et Chord restent ceux du clavier.

**FLkey 37 / 49 / 61 (1re génération), comme avec FL Studio** (d'après le script de FL Studio) :

| Contrôle | Dans STYM2149 |
|---|---|
| les 16 pads, **Channel Rack** | un pad une piste : elle devient la piste courante et on l'entend ; éclairés aux couleurs des pistes |
| les pads, **Instrument** | les Chipdrums et Digidrums de la piste courante |
| les pads, **Sequencer** | les pas de la piste courante dans le pattern (les lignes du Tracker), le pas joué en vert |
| les pads, **Patterns** | les 16 patterns de la banque : un pad en choisit un ; le courant en blanc, ceux qui contiennent des notes en jaune |
| Channel Rack ▲ ▼ | la piste courante |
| Preset ▲ ▼ | l'instrument précédent / suivant de la piste ; en Patterns, la banque (Shift : un nouveau pattern vide / le pattern cloné) |
| Page ◀ ▶ | la page des pads (pistes, pas) |
| Mixer ◀ ▶ | la banque du Mixer (Shift : la piste) |
| potentiomètres | Plugin : la page de potentiomètres ; Mixer volume / pan : volumes / panoramiques de la banque ; Channel volume / pan : ceux de la piste courante ; en pickup : un potentiomètre agit dès qu'il atteint la valeur |
| faders (49, 61) | la banque du Mixer et le Master ; les boutons dessous Solo ou Mute (bouton Solo/Mute) |
| Play, Stop, Record, Score Log, Quantise, Metronome, Undo, Redo, Tap | ceux de STYM2149 |
| Scale (Scale, Root) | la gamme de la grille (2.5) suit celle du clavier |
| l'écran | la piste, le pattern, le potentiomètre tourné ; le tempo envoyé au clavier |

**FLkey 2 (37 / 49 / 61 / Mini)**, proche du Launchkey, comme avec FL Studio : les mêmes fonctions avec les messages du
FLkey 2 (encodeurs relatifs ; pads Channel Rack, Drum, Sequencer, Patterns ; modes des encodeurs Plugin, Mixer, Inserts,
Channel mixer, Transport ; Pattern/Song bascule le mode Song). D'après la documentation seulement.

### 4.10 Novation Launch Control XL 3

**Mode DAW** (comme dans Ableton Live) : donnez à son port **DAW** (macOS et Linux « LCXL3 1 DAW », Windows la
deuxième interface « MIDIIN2 (LCXL3 1 MIDI) ») le rôle **Controller** ; STYM2149 le met en mode DAW à l'ouverture et
lui rend son propre mode à la fermeture. Il démarre en DAW Mixer ; son bouton *Mode* passe de DAW Mixer à DAW Control
et inversement, jamais à ses modes Custom, et l'écran nomme le mode choisi.

```
 rangée 1 ( )( )( )( )( )( )( )( )   Mixer : les panoramiques          Control : la page de potentiomètres
 rangée 2 ( )( )( )( )( )( )( )( )   Mixer : les sends (Shift : Send B) Control : tempo, pattern, page, piste
 rangée 3 ( )( )( )( )( )( )( )( )   Mixer : les Inserts               Control : les panoramiques
 Faders    |  |  |  |  |  |  |  |    les volumes de la banque ; le plus à droite le Master (les deux : L et R)
 [Solo/Arm] [1]...[8]                solo ou armement des pistes de la banque (le bouton choisit, bleu ou rouge)
 [Mute/Sel] [1]...[8]                mute ou sélection (jaune tant qu'elle s'entend, blanc sur la piste courante)
 Page ▲ ▼   le cadre d'une piste         Track ◀ ▶  le cadre de sa largeur (Shift : la piste courante)
 Shift + Page ▲ ▼   la page de potentiomètres
 Play       Play / Stop (Shift : Stop)           Record  Record
 [logo Novation] (entre Solo/Arm et la rangée 1)   le métronome, allumé quand il s'entend (Shift : tap tempo)
```

Sans fader de Master à lui, son fader le plus à droite règle le Master, les deux plus à droite le L et le R du Master
quand il est stéréo, celui de gauche seul quand ils sont liés (Link) : sa banque compte alors 7 pistes (6), et les boutons sous le Master ne font rien. Le
Mixer entoure d'un cadre rouge les pistes qu'il règle, et le Master ; Page ▲ ▼ le déplace d'une piste.
Les LED des encodeurs disent le rôle de la rangée (sends orange, Inserts violet, potentiomètres vert, panoramiques
bleu), plus vives quand la valeur monte (un panoramique en s'éloignant du centre), éteintes sous les colonnes
sans piste ; leurs
positions leur sont renvoyées pour qu'ils les reprennent, sauf 300 ms après qu'un encodeur a tourné. L'écran
montre le contrôle tourné ou seulement touché, son nom dans STYM2149 et sa valeur (accents retirés, é devient
e), le tempo tourné en Control, puis la piste (numéro et nom), le pattern et la page de potentiomètres ; il
montre un instant la nouvelle page ou piste quand elles changent. : la rangée Solo/Arm en mode Arm arrête le clip
de la piste (rouge tant qu'il joue) ; Shift + Solo met la piste seule en solo, Shift + Mute rend toutes les pistes
audibles ; Shift + un encodeur de la rangée 2 règle le Send B ; Shift + Record le Rec des clips. Écrit d'après le *Launch Control XL 3 Programmer's Reference Guide* v1.0 de Novation ; à essayer
sur celui d'Indus.

### 4.10b Novation Launch Control XL (MK1, MK2)

Le MK2 a les mêmes templates d'usine et les mêmes messages ; son port « Launch Control XL HUI » (un firmware plus récent) n'est pas celui-ci : donnez le rôle à « Launch Control XL ».


**Template d'usine 1** (canal MIDI 9 : tenir *Factory* et appuyer sur le premier bouton Track Focus).

```
 Send A   ( )( )( )( )( )( )( )( )   -> le send des pistes             [ ▲ ][ ▼ ]  piste précédente / suivante
 Send B   ( )( )( )( )( )( )( )( )   (libre)                           [ ◀ ][ ▶ ]  la banque, par 8
 Pan      ( )( )( )( )( )( )( )( )   -> panoramiques
 Faders    |  |  |  |  |  |  |  |    -> volumes                        [Device]  mode : sélection ; rangée Send A = page de potentiomètres
 Focus    [1][2][3][4][5][6][7][8]   -> la piste courante (allumée)    [ Mute ]  mode : mute
 Control  [1][2][3][4][5][6][7][8]   -> mute, solo ou sélection        [ Solo ]  mode : solo
                                        selon le mode                  [RecArm]  mode : armement
```

Les tranches suivent la banque du Mixer, partagée avec la surface Mackie. En mode Mute, un bouton Control est allumé
tant que sa piste s'entend ; en mode Solo, tant qu'elle est en solo ; en modes Arm et Device, sur la piste courante.
Pour les LED, choisissez la sortie du Launch Control XL comme port de retour (1.2).

**Device** (comme dans Live) : la rangée Send A tourne la page de potentiomètres (2.7), le potentiomètre tourné
montré comme par les autres contrôleurs, Device allumé en vert ; de nouveau Device, les envois.

### 4.11 KORG nanoKONTROL2, nanoKONTROL Studio, nanoKONTROL

**nanoKONTROL2** : mode CC, et dans KORG KONTROL Editor le **mode LED External** (pour que STYM2149 les allume).

```
 [Track ◀][Track ▶]   [Cycle]        ( )  ( )  ( )  ( )  ( )  ( )  ( )  ( )   potentiomètres : panoramiques
 [Set][Marker ◀][▶]               [S][M][S][M] ...                            S solo, M mute,
 [◀◀][▶▶][■][▶][●]                [R] |  [R] |  ...                           R piste courante
                                       fader ...                              faders : volumes
```

Track ◀ ▶ : la banque ; Marker ◀ ▶ : piste précédente / suivante ; ◀◀ ▶▶ : pattern précédent / suivant ; ■ ▶ ● :
Stop, Play/Stop, Record.

**nanoKONTROL Studio** : par tranche fader, potentiomètre, Mute, Solo, Rec (piste courante) et Select ; son transport,
sa molette et ses touches Scene / Marker ne sont pas encore dans le fichier (à relever sur l'appareil).
**nanoKONTROL** (le premier) : scène 1 ; faders, potentiomètres, boutons du haut solo et du bas mute ; sa 9e tranche
est le Master ; il n'a pas de LED à allumer.

### 4.12 Arturia BeatStep

Ses 16 encodeurs en mode relatif : les 8 premiers sur la page de potentiomètres (2.7).

### 4.13 Yamaha Motif ES, Motif XS / XF, MOX / MOXF, RS7000

- **Motif XS, XF, MOX, MOXF** en mode DAW Remote : surfaces Mackie Control sur leur port USB 2, trouvées par
  **Settings > Controllers > Mackie surface > Automatic**.
- **Motif ES** en mode Remote *Cubase* ou *SONAR* : une surface Mackie Control sur son port USB 4 : 4 sliders et 4
  potentiomètres sur les tranches ([SF5] : 1-4 ou 5-8), [1]-[8] Mute, [9]-[16] Select, le transport. **Hors du mode
  Remote** (Voice, Performance, Song, Pattern), le fichier *MOTIF ES (sliders on the Mixer)* met les CC 7 et CC 10 des
  canaux 1 à 16 sur les faders et panoramiques de la banque du Mixer (nom du port à vérifier).
- **RS7000** : ses 16 touches blanches ([KEYBOARD] allumé, sans transposition d'octave) lancent 16 patterns de la
  banque affichée, fa# 3 et sol# 3 changent de banque ; les CC 7 et 10 sur le canal d'une piste règlent son fader et
  son panoramique.

### 4.14 Surfaces Mackie Control

Toute surface qui parle Mackie Control (section 2.6) : rien à choisir que son port dans **Settings > Controllers >
Mackie surface**. *Automatic* prend le premier port dont le nom ressemble à une surface (les ports virtuels comme
Daw2Mackie sont écartés) ; sans aucun, il envoie la question du Mackie Control (`F0 00 00 66 14 00 F7`) sur les autres
ports activés et ouvre celui qui répond, quel que soit son nom (une Yamaha 01X sur un port d'une interface MIDI).
Une surface qui ne répond pas : **Detect: move a fader...**, ou son port mis sur *Mackie surface* dans le
cadre PORTS. Une extension : **Mackie extender**, ou son port mis sur *Mackie extender* dans le cadre PORTS (2.6).

**Tout le MCU** (d'après le protocole Mackie Control) : **Flip** échange les faders et les V-Pots ;
l'**afficheur de temps** montre le pattern, la mesure, le temps et le pas (**SMPTE/Beats** : minutes, secondes,
images), l'**afficheur d'assignation** le mode des V-Pots (PN, SE, FX, SN, EN, KN ; FL en Flip) ; **Shift**,
**Option**, **Control** et **Alt** se tiennent : Option + Mute / Solo tout éteint, Control + Solo exclusif, Shift +
Undo Redo, Shift + Rewind / Fast Fwd le premier / dernier pattern utilisé de la banque ; Rewind et Fast Fwd tenus se
répètent. **Rec** d'une tranche arme sa piste (focalisée). **F1-F8** et les boutons **Global View** ouvrent les
fenêtres et les modes ; **Cycle** la boucle, **Click** le métronome, **Save**, **Marker** une nouvelle scène,
**Nudge** Quantize, **Read / Write / Touch / Latch** l'enregistrement d'automation, **Enter** l'appui de la molette,
**Cancel** Stop. **Zoom** + flèches déplacent le curseur ; **Scrub** + la molette se déplace dans le Song. Les voyants
suivent (Flip, Zoom, Scrub, SMPTE/Beats, Cycle, Click, Rude Solo, les modificateurs). Le rétroéclairage reste allumé 15
minutes.

### 4.15 Clavier générique

Indus, 13/12/2026. Un port qu'aucun fichier ne reconnaît, mis sur le rôle *Controller* dans le cadre PORTS
de **Settings > Controllers** (sans taille de grille choisie pour lui), s'ouvre comme un clavier générique ; le port de
grille lui-même reste une grille de **Rows** x **Columns** (les Akai MPK, les claviers Nektar et M-Audio, tout clavier USB) :

| Message | Action |
|---|---|
| Notes, pitch bend, modulation, sustain, aftertouch | joués comme un clavier (2.5) |
| CC 70-77 (Akai, Arturia) et CC 21-28 (Novation) | les 8 potentiomètres de la page des potentiomètres |
| CC 7 | le volume de la piste courante |
| CC 115, 116, 117, 118 | Play / Stop, Stop, Record, Loop |
| MIDI Machine Control (`F0 7F <appareil> 06 <commande> F7`) | Play, Pause, Stop, Record oui/non, Rewind et Fast forward (motif précédent et suivant) |

Un clavier qui envoie d'autres numéros : **Learn a keyboard...** (2.9) écrit son propre fichier, ou **MIDI learn** (3).

### 4.16 Écrans

Indus, 13/12/2026. Les écrans sur lesquels STYM2149 écrit : les Launchkey MK4 et Mini MK4 (le potentiomètre
tourné, sa valeur), le Launch Control XL 3 (le potentiomètre tourné, la piste et le pattern), l'OLED de l'Akai Fire (mode, piste, motif, potentiomètre, tempo), l'écran LCD des surfaces Mackie
Control (noms et valeurs des pistes) et tout écran qu'un fichier de contrôleur décrit avec `display` (5.2). Hors de
portée pour l'instant, parce que leurs écrans ne se pilotent pas en MIDI : les **Ableton Push 2 et 3** (une image
envoyée en USB ; le Push 2 documenté par Ableton), les **Native Instruments Maschine MK3, Maschine+, Maschine Studio**
et **Komplete Kontrol S MK2 / MK3** (le protocole propre de NI en USB ; en mode MIDI, leurs écrans montrent les noms
du gabarit du Controller Editor). Un pilote natif, qui dessine les pages de STYM2149 sur leurs écrans, est prévu
après la version 0.9.0 ; il demandera d'arrêter les services de NI pendant que STYM2149 tient l'appareil, sous Windows
et macOS.

### 4.17 Autres contrôleurs de la liste

Indus, 13/12/2026. Écrits d'après les documents et les réglages d'usine des fabricants, aucun essayé sur le
matériel (statut *D'après la documentation*, 4.1) : ce qui ne répond pas comme décrit relève du **MIDI learn** (3) ou
de **Learn a keyboard...** (2.9).

| Contrôleur | Port, mode | Ce qu'il fait |
|---|---|---|
| Novation Launchkey MK3 (25 à 88) | port DAW (« LKMK3 DAW », sous Windows la deuxième interface), comme dans Live | les 2 x 8 pads sur les clips, > la scène, Stop/Solo/Mute la rangée du bas (comme le MK4, 4.9) ; potentiomètres selon le mode choisi sur le clavier : Volume, Device (page de potentiomètres), Pan, Send-A ; faders (49 à 88) Volume, Device ou Send-A, le 9e le Master, leurs boutons sélectionnent ; Track - / +, Scene haut / bas, Play, Stop, Record, Loop, Capture, Quantise, Click, Undo (Shift : Redo) |
| Novation Launchkey Mini MK3 | port DAW, comme dans Live | la même chose sans faders ni boutons Track |
| Novation Launch Control | template d'usine 1 (canal 9) | potentiomètres du haut les sends de la banque, du bas ses panoramiques, les 8 pads mute / solo / sélection selon le mode de la banque (allumés), ▲ ▼ la piste, ◀ ▶ la banque |
| Novation Launchpad Pro (2015, parfois appelé MK2) | le fichier du Launchpad Pro (4.3) | |
| Akai APC Key 25 mk2 | son premier port | 5 x 8 clips, les 5 boutons de scène, les 8 boutons de piste (Stop, Mute, Solo, Arm selon le mode), Stop All Clips, Shift, Play, Record, les 8 potentiomètres sur les volumes du cadre |
| Akai MPD218 | preset 1 | pads 4 x 4 (canal 10) sur la batterie ou les clips, les 6 potentiomètres de la banque A sur la page de potentiomètres |
| Akai MPD226 | preset 1 | pads 4 x 4 ; potentiomètres, faders et interrupteurs par MIDI learn |
| Arturia MiniLab 3 | réglages d'usine | pads 2 x 4 (canal 10), 8 potentiomètres sur la page de potentiomètres, 4 faders sur les premiers volumes de la banque |
| Arturia KeyLab mk2, KeyLab Essential mk3 | mode DAW *Mackie Control* (MIDI Control Center), les touches sur le port MIDI | faders, potentiomètres et transport comme une surface Mackie Control (4.14), les touches comme un clavier (rôle *Keyboard*) |
| Native Instruments Maschine Mikro MK3 | mode MIDI, gabarit STYM2149 (4.8) | comme la Maschine MK3 |
| Native Instruments Komplete Kontrol S MK3, A25 / A49 / A61, M32 | mode MIDI, gabarit STYM2149 (4.8) | comme le S MK2 |
| Behringer X-Touch Mini | mode standard, couche A | potentiomètres les panoramiques de la banque, boutons du haut mute / solo / sélection selon le mode de la banque, boutons du bas la sélection, fader le Master ; en mode MC : une surface Mackie Control (4.14) |
| Behringer X-Touch, X-Touch Extender, X-Touch Compact (mode MC), BCF2000 (mode MC), Motor 49 / 61 (mode Mackie) | Mackie Control | une surface Mackie Control et son extender (4.14) |
| Behringer BCF2000 | preset 1 | faders les volumes de la banque, encodeurs du haut ses panoramiques, les deux rangées de boutons mute / solo selon le mode et sélection |
| Behringer BCR2000 | preset 1 | encodeurs du haut la page de potentiomètres, les trois rangées d'encodeurs les sends, panoramiques et volumes de la banque, les deux rangées de boutons mute / solo selon le mode et sélection |
| Behringer BCR32 | - | un séquenceur de batterie (firmware Zaquencer) : les contrôles MIDI de ses pistes par MIDI learn, rien à piloter |
| Behringer AQ64L | - | aucun protocole publié par Behringer ; annoncé compatible avec les logiciels du Launchpad : essayer les fichiers des Launchpad (4.3), sinon **Learn a keyboard...** |
| Behringer JAM, JAM Play | - | aucune documentation trouvée : le clavier générique (4.15) et le MIDI learn |
| KORG nanoPAD2 | scène 1 | pads 2 x 8 sur la batterie ou les clips (le pad X-Y par MIDI learn) |
| KORG microKEY, Nektar, M-Audio, autres claviers | - | le clavier générique (4.15) |

### 4.18 Elgato Stream Deck

Indus, 28/12/2026. Le Stream Deck n'est pas un appareil MIDI : STYM2149 ne le pilote pas encore (prévu pour
la 1.0, un plugin STYM2149 pour l'application d'Elgato, ROADMAP). D'ici là, ses touches peuvent envoyer du MIDI :

1. Installer un port MIDI virtuel : loopMIDI sous Windows (créer un port, par exemple « Stream Deck »), le pilote IAC
   sous macOS (Configuration audio et MIDI > Studio MIDI > Gestionnaire IAC > Le périphérique est en ligne),
   `snd-virmidi` sous Linux.
2. Dans l'application Stream Deck d'Elgato, installer un plugin MIDI de son Marketplace (chercher « MIDI ») et donner
   à chaque touche une note ou un CC sur ce port, différents pour chacune.
3. Dans STYM2149, Settings > Controllers > PORTS : le rôle du port **Keyboard**. Puis **MIDI learn**
   (3) : cliquer un contrôle (Play, Stop, un pattern, une entrée de menu d'une fenêtre, une commande des Commands de
   la MIDI map), appuyer sur la touche.

Ce que font les touches est celui de la MIDI map ; elles ne montrent rien de l'état de STYM2149 (Play reste comme le
plugin le dessine).

## 5. Programmer un contrôleur

Un contrôleur avec son seul JSON fonctionne ; un script ajoute ce qu'une table ne sait pas faire.

### 5.1 Où sont les fichiers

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

Tout se trouve dans **Settings > Controllers**, dans les menus de Brand, Model et Script :

| Entrée | Effet |
|---|---|
| Brand | La marque du fichier utilisé pour le port ouvert : *Automatic* (le fichier dont les ports correspondent), *None*, ou une marque ; une marque d'un seul modèle le prend aussitôt. Son menu relit aussi les fichiers, ouvre votre dossier, y copie le fichier d'usine utilisé, exporte et importe un fichier. |
| Model | Le fichier parmi les modèles de cette marque. Les vôtres finissent par `*`. |
| Reload controller files | Relit le dossier maintenant. |
| Open the controllers folder | Montre le dossier dans le gestionnaire de fichiers du système. |
| Copy this file to my folder | Copie le fichier d'usine utilisé (et son script) dans `Controllers/<id>/`, pour partir de lui. |
| Script > Script log... | L'état du script ; ouvre ses derniers messages (`print`, `stym.log`), son erreur, et les fichiers illisibles. |

Le menu **Presets** de la fenêtre MIDI Map liste les maps de tous les contrôleurs, d'usine et les vôtres.

### 5.2 controller.json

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

#### Premier niveau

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
| `display` | non | L'écran du contrôleur : `name` et `value`, le message de chacune de ses deux lignes avec `{text}` pour ses caractères (`"F0 00 20 29 02 14 06 20 00 {text} F7"`), `width` leur nombre (16 par défaut ; ASCII, les autres en `?`, complétés par des espaces). Envoyé avec le nom et la valeur d'un potentiomètre tourné, ou la page choisie (2.7). `"screen": "fire"` : l'écran OLED de l'Akai Fire, dessiné par STYM2149 (4.6). |
| `screen` | non | `true` : le port de l'écran d'un clavier, ouvert tout seul avec le rôle Screen quand aucun autre rôle ne lui est donné (4.9) : sa grille laissée de côté, son script lisant `stym.role() == "screen"`. |

#### map

Chaque entrée associe une touche MIDI à un contrôle, avec les champs de la fenêtre MIDI Map :

| Champ | Sens |
|---|---|
| `key` | `CC74`, `Note36`, `PB` (pitch bend), `AT` (pression), `PC` (program change, sa valeur), `PC5` (ce programme), `CC14_1` (CC 14 bits : CC 1 et 33), `NRPN1234`. |
| `id` | Le contrôle : l'identifiant d'un contrôle (`vol`, `ef`, `mixFad0`, `mixPan3`, `mixMute2`...), une entrée de menu `menu:<titre>/<entrée>`, ou une commande : `cmd:playStop`, `cmd:stop`, `cmd:record`, `cmd:nextPattern`, `cmd:prevPattern`, `cmd:nextTrack`, `cmd:prevTrack`, `cmd:undo`, `cmd:redo`, `cmd:panic`, `cmd:mixTrackLeft`, `cmd:mixTrackRight` (la banque du Mixer d'une piste), `cmd:mixBankLeft`, `cmd:mixBankRight` (la banque du Mixer, par 8), `cmd:mixModeMute`, `cmd:mixModeSolo`, `cmd:mixModeArm`, `cmd:mixModeSelect` (le mode des boutons de piste, allumé quand il est choisi), les commandes d'édition de 2.8, `cmd:knobPage`, `cmd:knobPagePrev`, `cmd:frameWheel` (un encodeur qui déplace le cadre rouge : une colonne par cran, une rangée avec Shift). `knob@0` à `knob@7` : les potentiomètres de la page de potentiomètres (2.7). Un contrôle du Mixer suivi de `@n` est la tranche n de la banque de 8 pistes partagée avec la surface Mackie Control (`mixFad@0`, `mixPan@3`, `mixSend@1`, `mixMute@2`, `mixSolo@5`) ; `mixTrk@n` coupe, met en solo ou sélectionne sa piste selon le mode, `mixArm@n` et `mixSel@n` en font la piste courante ; chacun allumé selon son état. La fenêtre MIDI Map montre l'identifiant de chaque contrôle. |
| `range` | `true` pour un curseur (la valeur le déplace), sinon un bouton (appuyé). |
| `channel` | 1 à 16, 0 pour tous (par défaut). |
| `lo`, `hi` | La partie de la course du curseur que couvre le contrôleur, de 0 à 1. |
| `invert` | Inverse le sens. |
| `takeover` | `jump` (par défaut), `pickup`, `scale`. Un contrôle continu d'une tranche (`@n`, `@fn`) est en `pickup` s'il n'est pas écrit. |
| `encoder` | `absolute` (par défaut), `offset` (64 +/-), `twos` (complément à deux : 1 monte, 127 descend), `sign`. |
| `momentary` | Un bouton agit à l'appui et de nouveau au relâchement. |
| `feedback` | Renvoie la valeur quand un port de retour est choisi (`true` par défaut). |

La map du fichier agit sur les messages du port du contrôleur (le port de la Session). Votre propre MIDI Map (MIDI
learn) continue d'agir sur l'entrée MIDI principale.

#### grid

| Champ | Sens |
|---|---|
| `rows`, `cols` | Taille de la grille en pads, de 1 à 16 chacun. |
| `channel` | Canal sur lequel partent les lumières (1-16). Les pads sont lus sur tous les canaux. |
| `notes` | `{ "first": n, "rowStep": s }` : le pad en bas à gauche est `first`, chaque rangée au-dessus `s` plus haut (par défaut `cols`). Ou la liste complète, une liste par rangée **depuis le haut** : `[[54, 55, ...], [70, ...]]`. |
| `colors` | La vélocité envoyée pour chaque lumière : `off`, `clip` (un clip), `playing`, `queued` (clignote en attendant de démarrer), `stopping` (clignote en attendant de s'arrêter), `recording` et `recQueued` (un clip qui enregistre, en attente d'enregistrer ; comme `stopping` sauf indication), `held` (un pas qu'une note tient dans le Piano Roll et le Tracker ; jaune pâle 15 sauf indication, un quart de la couleur en RVB). |
| `rgbColors` | Les couleurs RVB des états, `"#RRGGBB"` chacune : `clip` et `playing` (un clip d'une piste sans couleur), `queued`, `stopping`, `recording` (leurs clignotements et pulsation), `button` (un bouton inactif, blanc par défaut). Les pads, les boutons et les scripts lisent tous cette table. |
| `trackColors` | 16 vélocités, une par couleur de piste (Red, Orange, Amber, Yellow, Lime, Green, Teal, Cyan, Sky, Blue, Indigo, Violet, Magenta, Pink, Brown, Grey), `-1` pour aucune. Un clip s'allume alors dans la couleur de sa piste. |
| `pulseChannel` | Le canal sur lequel un clip qui joue est envoyé dans sa couleur (0 : aucun, `colors.playing` à la place). Les Launchpad pulsent sur le canal 3, les Push 2/3 et APC mk2 sur les canaux 7 à 11. |
| `rgb` | Lumières RVB par un message propre au contrôleur : `message` avec `{note}`, `{index}` (le pad depuis le haut à gauche, rangée par rangée, à partir de 0), `{r}`, `{g}`, `{b}` ; `max` la valeur la plus haute d'une couleur (127 par défaut) ; `batch` le nombre d'octets que les messages ont en commun au début, pour que les couleurs qui se suivent partent en un seul message (7 pour le `03h` d'un Launchpad ; 0 par défaut, un message par pad) ; `batchLength` la place d'une longueur en deux octets de 7 bits parmi ces octets `batch`, réécrite pour les couleurs réunies (5 pour le Fire ; aucune par défaut). Avec lui, un clip montre la couleur de sa piste en plein, un clip qui joue pulse au tempo, à 100 % sur le temps, puis 75, 50, 25 et 0 % au milieu du temps avant de remonter, les clips en attente clignotent. |
| `scenes` | La dernière colonne lance les scènes (les rangées). |
| `navigation` | Les six premiers pads de la rangée du haut : banque -, banque +, pistes -, pistes +, tout arrêter, arrangement. |
| `patterns` | Les pads sur des motifs entiers (**Pads: patterns**, plus bas) tant que l'utilisateur n'a rien choisi. |
| `lines` | `"track"` : dans le Tracker, chaque pad une ligne de la piste courante, rangée après rangée (le step sequencer du FLkey) ; `"tracks"` (par défaut) : une rangée une piste. |
| `buttons` | Les boutons autour de la grille, comme dans Ableton Live. `scenes` : les boutons de scène depuis le haut, `tracks` : les boutons de piste depuis la gauche, chacun une touche `"CC89"` ou `"Note82"` ; une touche pour chacun de `stop`, `mute`, `solo`, `arm` (le mode des boutons de piste), `volume`, `pan`, `sends` (les colonnes de la grille en faders), `shift`, `session` (tenu : la vue d'ensemble ; le Tracker, le Sequencer ou le Piano Roll devant : la grille en clavier ou non), `delete`, `duplicate`, `quantize`, `record`, `stopAll`, `mixer` (les boutons de scène deviennent les modes du mixeur), `device` (la page de potentiomètres en faders, Shift : tap tempo), `projects` (le projet suivant ; tenu : les projets sur la grille ; Shift : Save), `alt` (l'Alt du Fire) ; `heldOnly` vrai : Shift et Alt éteints au repos, allumés seulement tenus (le Fire) ; `dim` la vélocité d'un bouton allumé en sourdine (3 par défaut, blanc sur un Launchpad : tous les boutons à 100 % ; 0 pour les LED d'une seule couleur ; blanc en RVB) ; `on` la vélocité d'un bouton allumé (par défaut : sa couleur) ; `light` : `"cc"` allume les boutons par un CC de leur numéro à ces vélocités, jamais par le message `rgb` (les Mute/Solo du Fire). Avec des boutons, toute la grille porte des clips : `scenes` et `navigation` sont alors ignorés. Un bouton s'allume par le même genre de message qu'il envoie (ou le message `rgb`, son numéro pour `{note}`). Les boutons sont lus avant la `map` tant que le port est la grille de la Session ; la `map` garde les mêmes touches pour les autres usages du contrôleur. |

Un pad représente une case de la Session : sa colonne une piste, sa rangée un pattern de la banque affichée.

### 5.3 controller.lua

Le script est en Lua 5.4. Il définit des fonctions que STYM2149 appelle ; toutes sont facultatives.

| Fonction | Appelée |
|---|---|
| `init()` | À l'ouverture du port, après les messages `init`. |
| `exit()` | Avant la fermeture du port, avant les messages `exit`. |
| `on_midi(m)` | Pour chaque message lu sur le port. Renvoyer `true` quand le script l'a traité : la map du JSON et les pads ne le voient alors pas. |
| `on_tick()` | Environ 30 fois par seconde. |
| `on_state()` | Quand le transport, le pattern, la piste active ou les cases de la Session changent. |
| `on_lights(l)` | À la place des lumières du JSON : le script allume lui-même les pads. |
| `on_param(name, value)` | Un potentiomètre de la page ou une tranche de la banque tourné, ou une page choisie : son nom et sa valeur en textes (« Pan 3 », « -20 »), pour un écran que le `display` du JSON ne pilote pas. |

`m` (on_midi) : `m.kind` (`"note_on"`, `"note_off"`, `"cc"`, `"pb"`, `"at"`, `"poly_at"`, `"pc"`, `"sysex"`,
`"other"`), `m.channel` (1-16), `m.number` (note ou CC), `m.value` (vélocité, valeur du CC, 0-16383 pour le pitch
bend), `m.bytes` (les octets, à partir de 1).

`l` (on_lights) : `l.rows`, `l.cols`, `l.blink` (la phase du clignotement), `l.pulse` (0 à 7, l'avancée dans le
temps), et `l[i]` pour chaque pad, rangée par rangée depuis le haut à gauche, à partir de 1 : `l[i].state` (`"off"`,
`"clip"`, `"playing"`, `"queued"`, `"stopping"`, `"recording"`, `"recqueued"`), `l[i].color` (couleur de
piste 1-16, 0 pour aucune), et la couleur que le JSON lui donne : `l[i].velocity`, `l[i].channel`,
`l[i].rgb` (`0xRRGGBB`).

#### L'API `stym`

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
| `stym.session.clip(t)` | Le pattern que joue la piste `t`, -1 si elle n'en joue aucun. |
| `stym.session.state(t, p)` | `"empty"`, `"clip"`, `"playing"`, `"queued"`, `"stopping"`. (Les lumières de `on_lights` ont aussi `"recording"` et `"recqueued"`.) |
| `stym.session.bank()`, `.set_bank(b)` | La banque affichée. |
| `stym.session.rows()`, `.cols()` | Patterns et pistes affichés dans la fenêtre. |
| `stym.grid.rows()`, `.cols()` | La grille du contrôleur. |
| `stym.grid.note(c, r)` | La note d'un pad. |
| `stym.grid.press(c, r [, velocity])`, `.release(c, r)` | Agit comme ce pad (une case, une scène, la navigation) ; la vélocité 1-127, 100 si absente. |
| `stym.grid.rgb(c, r, rouge, vert, bleu)` | Allume un pad en RVB (0-255) avec le message `grid.rgb` du JSON. |
| `stym.grid.light(state, color, blink, pulse, button)` | La vélocité, le canal et le RVB (`0xRRGGBB`) d'une lumière, d'après les couleurs du JSON : les lumières d'un script comme celles du JSON. |
| `stym.grid.refresh()` | Renvoie la lumière de chaque pad après la lecture des messages (le contrôleur les a perdues, par exemple en quittant sa propre page de réglages). |
| `stym.mixer.volume(t)`, `.set_volume(t, v)` | Le fader d'une piste. |
| `stym.mixer.mute(t)`, `.set_mute(t, on)`, `.solo(t)`, `.set_solo(t, on)` | Mute et solo. |
| `stym.mixer.width()` | Les pistes de la banque sur ce contrôleur : 8, ou moins quand son ou ses faders les plus à droite règlent le Master. |
| `stym.mixer.bank()`, `.set_bank(first)` | La première piste de la banque de 8 du Mixer, que suivent les tranches `@n` et la surface Mackie. |
| `stym.keyboard(octets)` | Joue un message MIDI (une table d'octets, par exemple `m.bytes` dans `on_midi`) comme celui du clavier : notes, bends, pressions vers la piste courante, comme d'une entrée MIDI, son canal gardé : MPE activé, les notes d'un canal membre ont leurs propres bend, pression et slide (CC74, Settings > MPE slide). Un contrôleur sans grille joue de même. |
| `stym.window()` | La fenêtre que suit la grille : `"session"`, `"tracker"`, `"sequencer"`, `"pianoroll"`, `"synth"` ou `"none"`. |
| `stym.role()` | `"controller"`, ou `"screen"` pour un port ouvert pour son seul écran. |
| `stym.frame.col()`, `.row()`, `.cols()`, `.rows()` | Le cadre de la grille sur cette fenêtre : sa première colonne et sa première rangée (une piste et un pattern dans la Session ; un pas et une note dans le Piano Roll ; une entrée et une piste dans le Sequencer), sa taille. |
| `stym.frame.can_move(dx, dy)`, `.move(dx, dy)` | Si le cadre peut aller dans ce sens (une flèche à allumer), et le déplacer, de la moitié des pads comme les flèches. |
| `stym.knobs.page()`, `.set_page(n)`, `.pages()`, `.name(n)` | La page de potentiomètres (0 Sound à 5 Modulation), son nom (`name()` : la page en cours). |
| `stym.param(id)` | Le nom et la valeur d'une commande en texte, comme la bulle de STYM2149 (`"Volume 3"`, `"12"`), tous deux `""` sans commande : pour l'écran de ce que le script a bougé lui-même, `on_param` n'étant pas appelé alors. |
| `stym.song.pattern_name(p)`, `.track_name(t)` | Le nom d'un pattern et d'une piste. |
| `stym.song.pattern_used(p)` | Si un pattern contient une note, une commande ou un BPM. |
| `stym.song.track_used(t)` | Si une piste joue quelque chose : une piste du projet, allumée (On), avec une note dans l'un de ses patterns. Les scripts laissent éteints les voyants des autres. |
| `stym.frame.place(col, row)` | Place le cadre à cette colonne et cette rangée (le curseur de l'Exquis). |
| `stym.grid.hold(bouton, on)` | Tient ou relâche un bouton de la grille (`"delete"`, `"duplicate"`, `"quantize"`, `"shift"`, `"alt"`…) comme s'il était pressé, pour les pads pressés pendant ce temps. |
| `stym.can_undo()`, `stym.can_redo()` | Si Annuler et Rétablir ont quelque chose à faire. |
| `stym.song.track_color(t)` | La couleur (1-16) de la piste `t`. |
| `stym.song.note_playing()` | La note que joue la piste courante, -1 sans note. |
| `stym.song.scale()`, `.set_scale(gamme, tonique)` | La gamme de la grille et sa tonique (2.5), comme le Scale du clavier. |
| `stym.transport.tempo()`, `.set_tempo(bpm)` | Le tempo. |
| `stym.transport.metronome()` | Le métronome s'entend. |

#### Limites

- Seules les bibliothèques `string`, `table`, `math`, `utf8` et `coroutine` de Lua et les fonctions de base sont
  là. Il n'y a ni `io`, ni `os`, ni `package`, ni `debug`, ni `require`, `load`, `loadfile`, `dofile`, `pcall` ou
  `xpcall` : un script ne peut ni lire ni écrire de fichier, ni lancer de programme, ni rattraper l'erreur qui l'arrête.
  `setmetatable` refuse une métatable avec `__gc`.
- Chaque appel peut exécuter 5 millions d'instructions, et le script peut occuper 32 Mo. Au-delà, ou à la moindre
  erreur, le script s'arrête : son erreur s'affiche sur le bureau et dans *Script* (*Error* ; son menu : *Script log...*), et le JSON (map, pads,
  lumières) continue seul. Corrigez le fichier : il est relu tout seul.
- Le script tourne avec l'interface, jamais avec l'audio : un script lent ralentit l'interface, pas le son.

### 5.4 Tester un fichier

1. Copiez un fichier d'usine avec *Copy this file to my folder*, ou créez `Controllers/<nom>/controller.json`.
2. Dans Settings > Controllers, donnez au port du contrôleur le rôle Controller dans PORTS, choisissez-le sous *Settings of*, puis sa *Brand* et son
   *Model* : le vôtre finit par `*`.
3. Enregistrez le fichier : STYM2149 le relit en moins de 2 secondes et rouvre le port avec lui.
4. Un fichier illisible est listé dans *Script > Script log...* avec la raison (le champ et la valeur attendue). Une erreur de
   script donne sa ligne : `controller.lua:12: attempt to index a nil value`.
5. `print(...)` dans le script écrit dans la même liste : servez-vous-en pour voir les messages que le contrôleur
   envoie.

Une grille peut aussi lancer des motifs entiers au lieu des clips : **Pads: patterns**, dans le menu du contrôleur de la Session, met chaque pad sur un motif, rangée par rangée depuis le premier de la banque affichée. **Pads: drums** met 16 pads depuis le bas à gauche sur les 8 Chipdrums et les 8 Digidrums, comme le canal Drum pads. La grille marche aussi fenêtre Session fermée.

### 5.5 Échanger un contrôleur

Indus, 13/12/2026. **Settings > Controllers > Files > Export controller...** (cadre DEVELOPER, 1.3) écrit le contrôleur en
service dans un seul fichier, `<id>.stymctl`, à envoyer à quelqu'un : son `controller.json` (la table, la grille, les
boutons, les couleurs, y compris un fichier fait par **Learn a new grid...** ou **Learn a keyboard...**) et son script,
sous le nom et l'auteur que vous donnez. Il contient les motifs des noms de ports du contrôleur, jamais vos ports ni
leurs rôles. **Import controller...** dans le même menu, ou le fichier déposé sur la fenêtre de STYM2149, l'installe dans
votre dossier de contrôleurs et le lit aussitôt ; quand un contrôleur du même identifiant est là (d'usine aussi) :
**Replace** (le vôtre passe alors avant celui d'usine) ou **Keep both** (le nouveau sous `<id>-2`, son nom suivi de
« (2) »).

## 6. Exemples

Trois fichiers complets, à copier dans `Controllers/<nom>/` et à modifier.

### 6.1 Un clavier avec potentiomètres et faders (JSON seul)

```json
{
  "format": 1,
  "id": "my-keyboard",
  "name": "My keyboard",
  "vendor": "Me",
  "ports": { "in": ["My Keyboard"], "out": ["My Keyboard"] },
  "map": [
    { "key": "CC21", "id": "vol", "range": true },
    { "key": "CC22", "id": "ef", "range": true },
    { "key": "CC23", "id": "np", "range": true },
    { "key": "CC24", "id": "vibDepth", "range": true },
    { "key": "CC41", "id": "mixFad@0", "range": true },
    { "key": "CC42", "id": "mixFad@1", "range": true },
    { "key": "CC51", "id": "mixMute@0" },
    { "key": "CC52", "id": "mixMute@1" },
    { "key": "CC60", "id": "cmd:mixBankLeft" },
    { "key": "CC61", "id": "cmd:mixBankRight" },
    { "key": "CC115", "id": "cmd:playStop" },
    { "key": "CC117", "id": "cmd:record" }
  ]
}
```

Les potentiomètres règlent le son courant (volume, fréquence d'enveloppe, période de bruit, profondeur de vibrato),
les deux faders et boutons mute les deux premières tranches de la banque du Mixer, deux boutons la banque, deux le
transport. Les boutons mute s'allument par le port de retour.

### 6.2 Une grille avec scènes et boutons de piste (JSON seul)

```json
{
  "format": 1,
  "id": "my-grid",
  "name": "My grid",
  "ports": { "in": ["My Grid"], "out": ["My Grid"] },
  "init": ["F0 00 11 22 01 F7"],
  "exit": ["F0 00 11 22 00 F7"],
  "grid": {
    "rows": 8, "cols": 8, "channel": 1,
    "notes": { "first": 11, "rowStep": 10 },
    "colors": { "off": 0, "clip": 13, "playing": 21, "queued": 21, "stopping": 5 },
    "trackColors": [5, 9, 8, 13, 17, 21, 29, 33, 37, 41, 45, 49, 53, 57, 11, 2],
    "pulseChannel": 3,
    "buttons": {
      "scenes": ["CC89", "CC79", "CC69", "CC59", "CC49", "CC39", "CC29", "CC19"],
      "tracks": ["CC101", "CC102", "CC103", "CC104", "CC105", "CC106", "CC107", "CC108"],
      "stop": "CC8", "mute": "CC5", "solo": "CC6", "arm": "CC1",
      "shift": "CC90", "session": "CC93", "record": "CC10"
    }
  },
  "map": [
    { "key": "CC91", "id": "cmd:sessionUp" },
    { "key": "CC92", "id": "cmd:sessionDown" },
    { "key": "CC93", "id": "cmd:sessionLeft" },
    { "key": "CC94", "id": "cmd:sessionRight" },
    { "key": "CC20", "id": "cmd:playStop" }
  ]
}
```

`init` met la grille dans son mode programmeur (les octets sont ceux du fabricant), `exit` le lui rend. Les pads sont les
notes 11 à 88, une rangée 10 plus haut ; les vélocités sont celles de la palette du contrôleur. Avec `buttons`, toute
la grille porte des clips.

### 6.3 Une surface avec écran (JSON et Lua)

`controller.json`:

```json
{
  "format": 1,
  "id": "my-surface",
  "name": "My surface",
  "ports": { "in": ["My Surface"], "out": ["My Surface"] },
  "map": [
    { "key": "CC1", "id": "mixFad@0", "range": true },
    { "key": "CC2", "id": "mixFad@1", "range": true }
  ],
  "script": "controller.lua"
}
```

`controller.lua`:

```lua
-- Un écran de deux lignes (un SysEx de 16 caractères par ligne), un bouton qui change la page des
-- potentiomètres, une LED qui suit le transport.

local page = 0                      -- 0 : le son, 1 : le Mixer
local shown = {}                    -- les dernières lignes envoyées, pour n'envoyer que ce qui change

local function display(line, text)
  text = (text .. string.rep(" ", 16)):sub(1, 16)
  if shown[line] == text then return end
  shown[line] = text
  local bytes = {0xF0, 0x00, 0x11, 0x22, 0x10, line}
  for i = 1, #text do bytes[#bytes + 1] = text:byte(i) & 0x7F end
  bytes[#bytes + 1] = 0xF7
  stym.send_sysex(bytes)
end

local function refresh()
  if page == 0 then
    display(0, "Sound  track " .. (stym.song.track() + 1))
    display(1, string.format("Vol %3d%%", math.floor(stym.get("vol") * 100 + 0.5)))
  else
    display(0, "Mixer")
    display(1, string.format("Fader %3d%%", math.floor(stym.mixer.volume(stym.song.track()) * 100 + 0.5)))
  end
end

function init()
  refresh()
end

function on_midi(m)
  if m.kind == "cc" and m.number == 20 and m.value > 0 then   -- le bouton de page
    page = 1 - page
    refresh()
    return true
  end
  if m.kind == "cc" and m.number == 21 then                   -- le potentiomètre : selon la page
    local v = m.value / 127
    if page == 0 then stym.set("vol", v)
    else stym.mixer.set_volume(stym.song.track(), v) end
    refresh()
    return true
  end
  return false                                                -- la map du JSON prend le reste
end

function on_state()
  stym.send(0xB0, 30, stym.transport.playing() and 127 or 0)  -- la LED de Play
  refresh()
end

function exit()
  display(0, "")
  display(1, "")
  stym.send(0xB0, 30, 0)
end
```

Les messages de l'écran et de la LED sont ceux d'une surface imaginaire : prenez ceux de votre contrôleur dans
l'implémentation MIDI de son fabricant.


## 7. Annexes

### A. Identifiants des contrôles et des commandes

L'identifiant de chaque contrôle apparaît dans la colonne Control de la map MIDI une fois appris, et dans son
infobulle pendant le MIDI learn. Les plus utilisés :

| Identifiant | Contrôle |
|---|---|
| `vol`, `ef`, `np`, `chLevel` | le son courant : volume, fréquence d'enveloppe, période de bruit, niveau |
| `vibDepth`, `vibRate`, `glide`, `atkNoise` | profondeur et vitesse du vibrato, glide, attaque de bruit |
| `mixFad<t>`, `mixPan<t>`, `mixSend<t>` | fader, panoramique, send de la piste t (t depuis 0) |
| `mixMute<t>`, `mixSolo<t>`, `mixMono<t>` | ses boutons Mute, Solo, Mono |
| `mixFadR<t>`, `mixMuteR<t>`, `mixSoloR<t>` | le côté droit d'une piste stéréo |
| `mixMaster`, `mixMaster2`, `mixMasterPan` | les Masters |
| `mixFad@<n>` (et tout `mix...@<n>`) | la tranche n de la banque de 8 du Mixer |
| `knob@<n>` | le potentiomètre n (0-7) de la page de potentiomètres |
| `lfoRate`, `lfoDepth`, `lfo2Rate`, `lfo2Depth` | les LFO de la fenêtre Modulation |
| `mixTrk@<n>` | le bouton de piste de la tranche n : mute, solo, armement ou sélection selon le mode |
| `mixArm@<n>`, `mixSel@<n>` | la piste de la tranche n rendue courante, allumé quand elle l'est |
| `menu:<titre>/<entrée>` | une entrée de menu, par le numéro de son menu (0 Fuji, 1 File, 2 Edit...) et son libellé |

| Commande | Ce qu'elle fait |
|---|---|
| `cmd:playStop`, `cmd:stop`, `cmd:record` | le transport |
| `cmd:nextPattern`, `cmd:prevPattern` | le pattern édité, dans sa banque |
| `cmd:nextTrack`, `cmd:prevTrack` | la piste active |
| `cmd:undo`, `cmd:redo`, `cmd:panic` | annuler, rétablir, couper toutes les notes |
| `cmd:save`, `cmd:nextProject`, `cmd:prevProject` | enregistrer le projet (comme ^S), le projet ouvert suivant ou précédent |
| `cmd:sessionLeft`, `cmd:sessionRight`, `cmd:sessionUp`, `cmd:sessionDown` | les flèches de la grille (cadre, pas, entrées, octave) |
| `cmd:mixBankLeft`, `cmd:mixBankRight` | la banque du Mixer, par 8 |
| `cmd:mixModeMute`, `cmd:mixModeSolo`, `cmd:mixModeArm`, `cmd:mixModeSelect` | le mode de `mixTrk@n`, allumé quand il est choisi |
| `cmd:knobPage`, `cmd:knobPagePrev` | la page de potentiomètres, suivante ou précédente ; depuis un contrôleur, sa propre page |
| `cmd:noteRepeat`, `cmd:noteRepeatRate` | la répétition de notes en marche ou arrêtée, sa cadence suivante |
| `cmd:modeTracker`, `cmd:modePianoRoll`, `cmd:modeDrums`, `cmd:modeSession`, `cmd:modeSequencer` | la fenêtre devant et la grille avec elle, allumé dans son mode : STEP, NOTE, DRUM, PERFORM du Fire |
| `cmd:songMode`, `cmd:instruments` | le mode Song, la fenêtre Instruments |
| `cmd:modeKeys`, `cmd:mixerWindow` | le clavier sur la grille quelle que soit la fenêtre devant (mode Note de Live ; de nouveau, ou Session : la grille de la fenêtre), la fenêtre Mixer |
| `cmd:emptyPattern`, `cmd:clonePattern` | un nouveau pattern vide, le pattern cloné dans le premier vide |
| `cmd:nextInstrument`, `cmd:prevInstrument` | l'instrument suivant ou précédent de la banque chargé dans la piste courante |
| `cmd:modeChords` | le clavier d'accords sur la grille (mode Chord de Live ; de nouveau, ou Session : la grille de la fenêtre) |
| `cmd:fixedLength`, `cmd:fixedLengthNext` | la longueur fixe des clips enregistrés allumée ou éteinte, la longueur suivante (avec Shift, `cmd:fixedLength` envoie la seconde) |
| `cmd:cursor...`, `cmd:stepRecord`, `cmd:capture`, `cmd:nextWindow`, `cmd:prevWindow`, `cmd:metronome`, `cmd:loop`, `cmd:tapTempo`, `cmd:tempoUp`, `cmd:tempoDown`, `cmd:quantize`, `cmd:duplicate` | l'édition (2.8) |

### B. Couleurs des grilles

Une grille sans `rgb` s'allume par des vélocités : celles de `colors` (off, clip, playing, queued, stopping) et, avec
`trackColors`, une par couleur de piste, dans cet ordre : Rouge, Orange, Ambre, Jaune, Citron vert, Vert, Sarcelle,
Cyan, Ciel, Bleu, Indigo, Violet, Magenta, Rose, Brun, Gris. Les fichiers d'usine utilisent les palettes des
fabricants :

| Contrôleur | Clip | Lecture | Attente | Arrêt | Éteint |
|---|---|---|---|---|---|
| Launchpad MK2, Pro, X, Mini MK3, Pro MK3 ; Push 1 ; APC mini mk2 ; APC40 mkII | 13 jaune | 21 vert | 21 vert, clignotant | 5 rouge, clignotant | 0 |
| Launchpad, S, Mini MK1/MK2 | 63 ambre | 60 vert | 60 vert, clignotant | 15 rouge, clignotant | 12 |
| APC mini | 5 jaune | 1 vert | 1 vert, clignotant | 3 rouge, clignotant | 0 |
| Push 2 / 3 | 17 | 18 | 18, clignotant | 19, clignotant | 0 (palette réglée à l'ouverture) |

Sur un contrôleur RVB (`rgb`), un clip montre la couleur de sa piste à 100 %, un clip en lecture pulse au tempo :
100 % sur le temps, 75, 50, 25, 0 % au milieu du temps, puis 25, 50, 75 % ; un clip en attente clignote en
vert, un clip qui s'arrête en rouge ; un clip qui enregistre pulse du rouge sur le temps à sa couleur au milieu, un clip en attente d'enregistrement est rouge. Boutons : blancs à leur
vélocité `dim` quand ils ne sont pas actifs, dans leur couleur quand ils le sont. Un fichier change ces couleurs avec
`rgbColors`.
