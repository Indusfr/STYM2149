# ymVST, YM520, Plogue chipsounds, AYUNA et STYM2149 (Synth, Player) : comparatif complet

Indus / PRISM · état au 8 décembre 2026 (les autres produits évoluent : vérifiez leurs versions actuelles)

ymVST, YM520, Plogue chipsounds, AYUNA, VST, Launchpad, Push, APC, Akai Fire, Maschine, Komplete Kontrol, Launchkey, FLkey, Mackie Control et les autres noms cités sont des marques de leurs propriétaires respectifs.

## Verdict

STYM2149 est devant les quatre autres sur la fidélité à l’Atari, la composition et les fichiers. **Plogue chipsounds** est le plus sérieux des quatre : vendu et suivi depuis 2009, natif sur Apple Silicon, il réunit quinze puces dans un plugin. Mais son YM2149 n’est qu’une voix parmi d’autres : 2 MHz seulement, six sources, ni STE, ni séquenceur, ni fichier Atari.

Plogue classe toutefois chipsounds « legacy ». **ymVST** (gwEm, 2003) reste le pionnier, abandonné depuis la v1.0. **YM520** garde la légèreté (une DLL de 336 Ko) et trois raccourcis : le timbre en un bouton, les accords en un clic, la grille Patch Bank.

**AYUNA** (NEZUDEX, sorti le 12/11/2026) est le plus récent et, à 8,99 $, le moins cher des payants : un VST3 Windows qui joue les trois canaux de la puce par une table de pas (volume, hauteur, bruit, enveloppe), sans effets, sans fichiers et sans mode Atari.

STYM2149 ouvre trois terrains où aucun concurrent ne va : l’automation du morceau (courbes libres dans tous les modes, valeurs par entrée du Song en Authentic, pistes d’automation sous leur piste), la vue Session avec les contrôleurs à grille (Launchpad, Push 1 à 3, APC, Akai Fire, Maschine, AQ64L, Exquis), et le Multi-PSG rejoué par plusieurs Atari ou émulateurs reliés en MIDI. Il apporte aussi une page de mastering, 13 blocs d’effets par piste, la polymétrie jusque dans la routine 68000, qui joue désormais aussi l’arpège, le YM Pad et la courbe Period du SLD, la lecture et l’import des PT3, VGM et Quartet, un import qui écrit peu d’instruments, le gel d’une piste en échantillon DMA, un MIDI learn complet, des contrôleurs décrits par fichiers JSON et Lua, le Mixer sur une surface Mackie Control, la sauvegarde automatique, des raccourcis modifiables, le zoom de 50 à 200 %, le mode Color façon TOS 4 du Falcon, et des installeurs pour le Synth et la Suite.

**Méthode.** chipsounds est décrit d’après sa page plogue.com, sa fiche KVR (v1.981) et son guide v1.877 de 2015, sans lancer le plugin ; YM520 v1.3 a été analysé d’après son binaire, puis lancé par Indus le 07/12/2026, ce qui a confirmé ce comparatif ; ymVST v1.0 a été analysé sans lancer son binaire ; AYUNA est décrit d’après sa page nezudex.com et la capture de son écran au 03/12/2026, sans l’acheter ni le lancer ; STYM2149 est décrit d’après son code source au 08/12/2026 (version 0.9.0). **Avantage** compare la famille STYM2149 au meilleur des quatre autres ; un « Égal » nomme ceux qui sont à égalité.

## La famille STYM2149

Quatre paquets sortent des mêmes sources : trois programmes, chacun avec le moteur et l’interface GEM de STYM2149, et un installeur Windows qui les réunit.

| Produit | Ce que c’est | Formats | Paquets | Copies |
| --- | --- | --- | --- | --- |
| STYM2149 | Synthé, séquenceur (Piano Roll, Tracker, Song, fenêtre Sequencer avec pistes d’automation, vue Session, polymétrie), mixeur et lecteur, en vues Synth, Studio et Player | VST3, VST2, CLAP, LV2 (Linux), AU (macOS), application autonome ; AAX compilé par la CI mais ni signé ni livré | Installeur Windows x64 + x86 ; Linux tar.gz, DEB, RPM ; zip universel macOS | Plusieurs à la fois ; dans l’application, plusieurs projets par copie, avec le menu Projects et une icône par projet sur le bureau |
| STYM2149 Synth | La vue Synth seule, compacte par défaut : mêmes sons, 1024 sons d’usine, Instruments, Patches, Arpeggiator, Modulation, Track FX, Master FX ; ni séquenceur, ni Song, ni Tracker, ni Mixer, ni lecteur ; fichiers de contrôleurs pour les claviers Novation Launchkey, FLkey et NI Komplete Kontrol | VST3, VST2, CLAP, LV2 sous Linux, AU sous macOS, application autonome ; pas d’AAX | Installeur Windows x64 ; Linux tar.gz, DEB et RPM stym2149-synth ; zip universel macOS | Plusieurs à la fois |
| STYM2149 Player | La vue Player seule : YM, SNDH, SC68, PT3, VGM, modules et projets, liste de lecture, export audio | Application autonome ; stym2149-player-cli en ligne de commande | Installeur et zip Windows x64 ; Linux tar.gz, DEB, RPM ; zip universel macOS ; associations de fichiers | Une seule ; un double clic ouvre le fichier dans celle qui tourne |
| STYM2149 Suite | Un seul installeur Windows pour les trois : une page pour choisir les programmes, puis une page par programme à plugins, en arbre (plugins 32 et 64 bits > VST2, VST3, CLAP ; application), et une icône de bureau par application ; il désinstalle d’abord leurs installations séparées | Ceux des trois programmes | STYM2149-Suite-version-windows-setup.exe | Sans objet |

Les projets passent d’un produit à l’autre : un projet de STYM2149 Synth s’ouvre dans STYM2149 en vue Synth, et un projet de STYM2149 s’ouvre dans STYM2149 Synth avec ses motifs gardés mais muets. Chaque projet porte en tête de fichier son titre, ses auteurs, son année et son groupe, remplis à l’import d’un SNDH ou d’un SC68. Les trois programmes partagent le mode de couleur, Monochrome (ST) ou Color (Falcon), le mixage YM (Measured ou modèle Hatari), un dossier Assets lu au démarrage (polices, icônes, démos, sons d’usine, contrôleurs) et le manuel FR et EN, livré en PDF avec chaque installeur et paquet. Sous Windows, chaque programme a son installeur, et celui de la Suite les réunit ; sous Linux, chaque programme a ses paquets.

## Plateforme

| Domaine | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 | Synth · Player | Avantage |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Formats de plugin | VST2 seul | VST3 seul (l’écran annonce VST2 et AU, absents du zip) | VST3, CLAP, AU, AAX, application autonome, NKS ; VST2 32 et 64 bits dans le guide de 2015 | VST3 seul (instrument) | VST2, VST3, CLAP, LV2 (Linux), AU (macOS), application autonome ; AAX compilé par la CI mais ni signé ni livré | Synth : VST2, VST3, CLAP, LV2, AU, application · Player : application, et stym2149-player-cli en ligne de commande | Égal entre STYM et chipsounds (AAX et NKS livrés chez chipsounds ; VST2 et LV2 chez STYM) |
| Systèmes | Windows 32 bits seulement | Windows 32 et 64 bits | Windows 10 x64, macOS 10.13 et plus (Intel, Apple Silicon natif), Linux | Windows ; architecture non précisée | Windows 64 et 32 bits, Linux 64 bits, macOS 11 et plus (universel : Apple Silicon et Intel) | Synth : Windows x64 et x86, Linux, macOS · Player : Windows x64, Linux, macOS | Égal entre STYM et chipsounds |
| Installation | DLL de 670 Ko à copier | DLL à copier | Installeur ; licence en image PNG à charger | Non précisée ; achat par Polar | Installeur Windows x64 + x86 avec choix des dossiers VST2/VST3 ; Linux tar.gz, DEB, RPM ; installeur Suite pour les trois, avec le choix des programmes, puis des plugins en arbre, et une icône de bureau par application ; macOS : un zip de bundles universels par programme, à copier, signés ad hoc mais pas notarisés | Synth : installeur Windows sans zip, tar.gz, DEB, RPM · Player : installeur, zip, tar.gz, DEB, RPM, associations de fichiers | STYM |
| Technique | SynthEdit, v1.0, plus de mise à jour prévue | MinGW, Win32 GDI, SDK VST3 3.8.1, DLL de 336 Ko | Moteur ARIA de Plogue (synthèse et échantillons), skins XML | Non précisée | C++20, JUCE 8, cœur sans JUCE, thread audio sans allocation ni verrou ; plugin allégé : l’application Linux passe de 42,1 à 28,9 Mo, 11,8 Mo d’instruments vides retirés ; polices, icônes, démos, sons d’usine, routines 68000 et contrôleurs lus dans un dossier Assets au lieu d’être compilés, encore 1 Mo de moins ; affichage à 60 images par seconde, fenêtres déplacées par copie de pixels, temps de trame mesurables | Mêmes sources, cibles CMake à part | STYM (YM520 plus léger) |
| Validation | Aucune ; ne marchait pas dans Studio One ni Sk@le selon des utilisateurs | Aucune connue | Aucune publiée ; vendu depuis 2009 | Aucune publiée ; sorti le 12/11/2026 | pluginval niveau 10, clap-validator, validateur VST3 de Steinberg, hôte de test VST2, ASan et UBSan, TSan, RealtimeSanitizer, tests visuels ; intégration continue verte sous Windows et Linux le 07/12 ; sous macOS, auval, pluginval niveau 10 et clap-validator sur les Mac hébergés de GitHub, pour STYM2149 et le Synth ; revues de bugs, d’optimisation et de non-régression | Synth : les mêmes validateurs en CI | STYM |
| Licence | Gratuit, fermé ; interdit de le modifier ou de le vendre | Gratuit, code fermé | Payant (75 $ selon KVR), code fermé, licence non transférable | Payant (8,99 $, 14,99 $ barré), tous droits réservés | AGPLv3 ; routine 68000 sous MIT ; morceaux de démo sous CC BY-NC-SA 4.0 | Les mêmes | STYM |
| Documentation | Une FAQ en ligne | Aucune livrée | Guide PDF de 62 pages en anglais (v1.877, 2015) | Aucune en ligne | Manuel FR et EN en Markdown et en PDF, pages man sous Linux ; infobulles en 6 langues ; raccourcis listés dans Fuji > Shortcuts | Chapitres 1.4 (Player) et 1.5 (Synth) du manuel ; man stym2149-player-cli | STYM |
| CPU | Non mesuré | Non mesuré | Non mesuré | Non mesuré (« Low CPU usage » selon l'éditeur) | 0,69 % d’un cœur en 3 ch, 1,58 % en 16 ch, 1,81 % en 64 ch (ymbench 48 kHz HQ, Xeon 2,1 GHz, 12/11) ; coût de l’affichage chiffré le 20/11 : 0,3 ms par trame en temps normal, 8,6 à 23,7 ms pour redessiner tout le bureau selon sa taille | Même moteur | Inconnu (seul STYM mesuré) |

## Moteur et voix

| Domaine | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 | Synth · Player | Avantage |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Émulation | « Pretty close » selon l’auteur ; repliement audible sur le carré, bruit juste à 85 %, formes matérielles quantifiées en linéaire | Horloge fixe 2 MHz, case « Chip-Accurate Pitch » | Modèle de 2009, puces enregistrées et analysées par Plogue ; DAC 4 bits logarithmique | « Accurate » selon l'éditeur ; aucun détail publié | Cycle-exacte et mesurée : LFSR 17 bits, enveloppe 32 niveaux, DAC mesuré, timers MFP, sinc sans repliement ; recoupée avec MiSTer et Hatari ; mixage YM Measured ou modèle Hatari au choix | Même moteur dans les deux | STYM |
| Horloges | Non précisée | 2 MHz | AY à plusieurs horloges, YM2149 à 2 MHz seulement | Non précisées | Atari ST 2,0053 MHz, Atari STE 2 002 653 Hz (schéma du STE), ST 2 MHz, ZX, CPC, Custom ; défaut selon la machine | Synth : les mêmes · Player : celle du fichier | STYM |
| Autres puces | Aucune | Aucune | 14 autres dans le même plugin : 2A03, SID, POKEY, SN76489, TIA, VIC, TED et d’autres | Aucune | Aucune : le YM2149 et l’AY seuls | Les mêmes | chipsounds |
| Polyphonie | Une voix par instance ; l’auteur conseille 3 instances au plus | Un seul son ; MONO, CHIP-3, POLY-8 | 8 slots par instance (puces ou instruments), polyphonie réglable par slot, 1 par défaut ; le guide conseille 4 ou 5 voix à la fois | Les 3 canaux pilotés par MIDI, un onglet par canal ; polyphonie non précisée | Authentic 3ch ; Multi-PSG de 2 à 16 YM, chacun ST ou STE, Master stéréo avec chaque PSG à gauche, à droite ou au milieu ; 16 à 64 pistes ; 8 notes par pas | Synth : Voices Authentic YM (un vrai YM, une note à la fois) ou Extended YM (jusqu’à 6 voix au clavier) | STYM |
| Fidélité au vrai ST | Enveloppe manuelle ou forme matérielle, pas les deux | Non affichée | Aucun mode Atari ; le guide rappelle qu’une seule enveloppe matérielle sert aux trois voies | Aucun mode Atari affiché | Modes Authentic stricts : un DMA par STE, chaîne de sortie verrouillée sur la machine, effets modernes grisés | Synth : la même en Authentic | STYM |
| Son STE | Aucun | Aucun | Aucun | Aucun | DMA STE, LMC1992 complet (volumes, mix, basses et aigus par Microwire), filtres du STE seulement sur STE | Synth : oui · Player : passe seul en STE pour un titre à DMA | STYM |
| Tick VBL | Vitesse de la grille d’enveloppe, sans tick VBL | 50, 60, 71, 100, 200, 400 Hz | Aucun ; séquenceur d’ondes de 10 à 500 BPM ou au tempo de l’hôte | Non précisé ; vitesse Speed de la table de pas | 50, 59,96, 60, 70, 71,2, 100, 200 Hz et Custom de 1 à 1000 Hz au centième | Synth : les mêmes · Player : vitesses VBL du ST au centième | STYM |

## Source sonore

STYM2149 Synth garde toute la source sonore de STYM2149 ; le Player la joue sans l’éditer.

| Domaine | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 et Synth | Avantage |
| --- | --- | --- | --- | --- | --- | --- |
| Générateurs | Carré, bruit, formes matérielles dent de scie et triangle | 8 formes : Square, Noise, Square+Noise, Buzzer, Buzz+Square, SID-Voice, Sync-Buzzer, Digi-Wave | 6 sources par touches de clavier : Square, Long Noise, Hard Wave 1 à 3 (boucles d’enveloppe), Sync Buzzer | Carré, bruit et enveloppe matérielle, cochés pas à pas (Tone, Noise, Env) ; Drum Mode | Chip Voice, SID Voice, Sync Buzzer, Buzzer, FM Voice, Chipdrum, Digidrum, DMA STE ; menu Generators | STYM |
| Sync Buzzer | Sync-buzzer « Angel », « le moins bien émulé » selon l’auteur | Une forme Sync-Buzzer | Une source Sync Buzzer ; le CC71 règle l’instant de relance | Aucun affiché | 16 pas, pas Hold, FM de buzzer en demi-tons, Timer B qui relance l’enveloppe avec sa propre forme ; désaccord du Timer B par pas, commande dxx | STYM |
| SID Voice | Bouton SID (carré + carré logiciel) | Forme SID-Voice | Aucune | Aucune affichée | SID par timer, onde abaissée par le volume comme sur l’Atari, profondeur SID pas à pas et commande sxx | STYM |
| Carré synchronisé | Aucun | Aucun | Aucun | Aucun | Sync square du Chip Voice, relancé par un timer | STYM |
| Timbre | Aucun réglage | Un bouton Timbre modulable (largeur, forme, formant) | Aucun sur l’AY (carré à 50 % seulement) | Aucun réglage | Formes R13, EP, Hz, Tuning, Timer Wave, SID wave, ratios ou demi-tons FM | STYM (YM520 plus direct) |
| Bruit | Une seule fréquence à la fois, Bend du bruit | Noise Period, Noise Length | Long Noise ; le mélange carré, bruit et enveloppe est annoncé « en cours » dans le guide | Noise Freq par pas ; mode Fixed Noise | Period et Attack (bruit au début de la note) dans SOURCE | Égal entre STYM et YM520 |
| Sous-oscillateur | Aucun | -1 ou -2 octaves | Aucun ; couches possibles avec plusieurs slots | Aucun | -1 ou -2 octaves dans GENERATOR, de 16 à 64 pistes | Égal entre STYM et YM520 |
| Échantillons | Aucun | Digi-Wave interne | Instruments SFZ importés dans un slot ; échantillonneur 4 bits par le volume | Aucun | Digidrums et DMA STE chargés depuis des fichiers, 255 + 255 ; un canal ST par Digidrum, commande Hxx ; Sample Editor des Digidrums et du DMA (import MP3 compris) avec poignées, zoom, passages à zéro, boucle propre, Trim, filtres, aperçu avec le son Microwire, Delete unused, Compact, Fit memory ; une piste gelée en échantillon DMA à 25 033 Hz depuis le Mixer, rejouée par une piste DMA | STYM (SFZ chez chipsounds) |
| Instruments du projet | Un son | Un son | 8 slots par instance | Un réglage par canal, 3 canaux | Jusqu’à 4096 ; fenêtre Instruments avec écoute à Alt + clic, Remove unused, copie, échange et glisser, annulation, fichier de banque, recherche, étiquettes | STYM |

## Hauteur, enveloppe et modulation

| Domaine | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 et Synth | Avantage |
| --- | --- | --- | --- | --- | --- | --- |
| Enveloppe de volume | Grille de faders façon tracker, 16 niveaux, vitesse réglable ; sensible à la vélocité | ADSR 16 niveaux au tick VBL, vélocité en % | Amplitude EG sur 16 pas de volume | Volume de 0 à 15 à chaque pas de la table | ADSR Chip (ticks) ou Smooth (ms), courbes de vélocité | STYM |
| Enveloppe matérielle | Buzzers durs et doux | Forme R13, Buzz Octave/Fine, HW Decay en ms | Trois boucles d’enveloppe en sources (montante, descendante, aller-retour) ; pas de forme R13 réglable | Env Shape et Env Freq à chaque pas | Forme R13, EP, Hz, durée d’une rampe en ms | Égal entre STYM et YM520 |
| Hauteur | Portamento, Bend | Coarse, Fine, Glide, Pitch Sweep | Pitch EG, portamento, Pitch Bend sur ±2 octaves, accordages Scala | Pitch à chaque pas | Cadre PITCH : Glide, Sweep, Time ; Tuning A4 ; molettes Pitch et Mod sur les claviers à l’écran, qui bougent toutes avec celle qu’on joue | STYM (Scala chez chipsounds) |
| Vibrato | Par le LFO | Profondeur, vitesse, délai | Par les LFO de l’onglet Modulation | Aucun réglage affiché | Vibrato avec Delay ; vibrato de puce à cycle propre (1 à 32 pas, en unités de période), Free run ou repris à chaque note, Vxx à partir d’un pas donné | STYM |
| LFO | Un LFO synchronisé à l’hôte | Modulation du Timbre seulement | LFO de l’onglet Modulation | Aucun affiché | Deux LFO par son, LFO 2 sur le LFO 1, cible Cutoff, phase, Sync, Retrig ; cible Track FX, l’un des 24 réglages des effets de la piste ; LFO joué aussi par la routine 68000 | STYM |
| Table de Modulation | Aucune | Aucune | Séquenceur d’ondes : grille façon tableur, 12 séquences par instance, 10 à 500 BPM ou au tempo de l’hôte | Table de pas par canal : Tone, Noise, Env, Pan, Volume, Pitch, Noise Freq, Env Shape, Env Freq ; Length et Speed réglables | 128 pas, ±96 demi-tons, lignes VOL, ENV, EPR, SDP, BFM, TMR ; banque de tables de hauteur du projet choisies par Mxx ; SLD avec courbe Period ; point de boucle, partie jouée au relâchement, NSE et VOL à longueur et vitesse propres, écoute, outils de ligne, bibliothèque | STYM (chipsounds proche) |
| Arpège | 3 ou 4 notes synchronisées à l’hôte, premier pas trop court (bogue connu) | 30 modes d’accords en un clic, vitesse en ticks | Arpégiateur (boucle, une fois, dernière note tenue, 1 à 3 octaves, Sync), arpèges du séquenceur d’ondes, MIDI Delay | Aucun affiché | Arpégiateur à 39 accords, mode Table, tempo jusqu’à 1/64 ; sons Factory « Arp » sur l’arpégiateur ; Latch, gate, swing, Key sync, modes Converge, Diverge et Walk, 1 à 4 octaves vers le haut, le bas ou les deux, volume, gate et ratchet par pas, bibliothèque ; l’arpège de la piste joué aussi par la routine 68000 et le Replay BIN, les modes au hasard joués vers le haut, sans gate, ratchet ni swing | STYM (YM520 plus direct) |

## Effets

STYM2149 Synth a les fenêtres Track FX et Master FX ; les lignes d’effets par pas restent dans STYM2149, qui seul a le séquenceur. La colonne chipsounds suit le guide de 2015 : une version récente peut avoir plus.

| Domaine | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 et Synth | Avantage |
| --- | --- | --- | --- | --- | --- | --- |
| Ordre des effets | Aucun effet | Fixe | Un seul effet en envoi | Aucun effet annoncé | Cadre CHAIN : 13 blocs par piste, dont Gate, EQ 3 bandes, Bitcrusher, Delay et Width ; Chorus, Reverb et Delay au Master ; Bypass, Mix du Compressor, bypass et solo par bloc, presets, copier-coller, vumètres In/Out en couleur ; deux effets échangés par un glisser ; B et S sur chaque place de la chaîne du Master | STYM |
| Routage | Aucun | Une chaîne pour le son | Envoi par slot ; sorties multiples en VST et AU | Panoramique à chaque pas ; sorties multiples | TRACK FX et MASTER FX, Insert et Send par piste, bus d’envoi ; effets par pas (lignes FX et SND) dans STYM2149 ; Master FX grisé en Authentic et Multi-PSG ; page Mastering au Master (EQ, multibande, Width et basses mono, limiteur true-peak) dans l’ordre choisi, second bus d’envoi (Reverb B), analyseur à spectre avec la courbe de l’EQ et les bandes du multibande éditables dessus, goniomètre, A/B à volume égal | STYM |
| Drive | Aucun | Drive du filtre | Aucun | Aucun | DRIVE : Saturation, Overdrive, Distortion, Fuzz | STYM |
| Filtre | Aucun | LP12, BP12, HP12, LP24, résonance, enveloppe, suivi de clavier | Aucun sur l’AY (seulement sur la puce M5232) | Aucun | Off, LP12, LP24, BP12, HP12, Notch, Comb ; enveloppe et suivi de clavier par piste | STYM |
| Phaser, Flanger | Aucun | Absents | Aucun | Aucun | Phaser et Flanger, Sync au tempo | STYM |
| Saturation Tape | Aucune | Tape | Aucune | Aucune | Tape : Drive, Wow | Égal entre STYM et YM520 |
| Chorus | Aucun | Juno I, II, I+II, Ensemble | Aucun | Aucun | Free, Slow, Fast, Slow+Fast, Ensemble, Sync au tempo | Égal entre STYM et YM520 (couleurs YM520 plus connues) |
| Echo et Delay | Aucun | Delay synchronisé, ping-pong, tonalité | MIDI Delay : échos par notes rejouées, Sync | Aucun | Echo de piste, actif aussi en Authentic ; Delay ping-pong dans le bus d’envoi ; Echo joué aussi par la routine 68000 | STYM |
| Réverbération | Aucune | Plaque : Mix, Size, Damping | Ambience | Aucune | Reverb stéréo dans le bus d’envoi ; une seconde, Reverb B | Égal entre STYM, YM520 et chipsounds |
| Compresseur | Aucun | Punch, vumètre de réduction | Aucun | Aucun | Threshold, Ratio, Attack, Release, Makeup ; réduction en barre ou à aiguille ; clé externe prise sur une autre piste, niveaux en couleur | STYM |

## Sons, presets et morceaux de démo

| Domaine | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 | Synth · Player | Avantage |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Sons d’usine | Aucun ; banque FXP de 30 sons publiée à part par un magazine | 128 (Init + 127) par familles | Snapshots d’usine (réglages multi-slots) et préréglages du séquenceur d’ondes ; nombre non publié | Système de presets ; nombre non publié | 1024 sons originaux, palette des 4 générateurs mélodiques, sous-menu par générateur ; une * marque ceux que l’Authentic ne joue pas en entier ; lus depuis le dossier Assets | Synth : les 1024 | STYM |
| Programmes de l’hôte | Aucun | Liste « Factory Sounds » | Snapshots .aria ; format NKS de Native Instruments | Non précisé | Liste de programmes VST2, VST3, CLAP, LV2 | Synth : la même | Égal entre STYM, YM520 et chipsounds (NKS en plus chez chipsounds) |
| Navigation | Aucune | Grille Patch Bank, Précédent, Suivant | Liste Snapshot visible dans tous les onglets | Preset précédent et suivant, Save, Load, Copy, Paste | Fenêtre Patches, bouton Factory ; Edit > Sound : Previous, Next ; écoute sans charger, Compare, catégories, favoris, recherche au clavier, tri, Duplicate et annulation | Synth : la même | STYM (grille YM520 plus rapide) |
| Init et hasard | Aucun | Init, Random | Non documentés | Aucun affiché | Init, Randomize borné et annulable | Synth : les mêmes | Égal entre STYM et YM520 |
| Morceaux de démo | Aucun | Aucun | Aucun | Trois démos audio sur sa page, hors du plugin | Six titres, File > Demo songs : Jade Lancer, Frost Moon (ST pur), Red Quartz (STE) et Binary Star (Multi-PSG, ST et STE) en Authentic YM, Neon Tide et Pulse Engine en Extended YM (16 ch) ; joués aussi par la boîte d’information, dans un ordre au hasard ; pistes nommées et en couleur, et automation : filtre du Master qui s’ouvre et se ferme, chœurs en fondu, vibrato qui s’ouvre, panoramique qui va et vient | Synth : non, il n’a pas de séquenceur ; textes défilants propres au Synth et au Player | STYM |

## Composition

La composition est le domaine où les quatre concurrents n’ont rien, sinon le séquenceur d’ondes de chipsounds. Elle reste dans STYM2149 seul, avec l’automation du morceau, la vue Session et la polymétrie.

| Domaine | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 | Synth · Player | Avantage |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Piano Roll | Aucun | Aucun | Aucun | Aucun | 256 motifs en 32 banques, Song ; Repeat, Mutate, Random dans la gamme, rampes à Alt + glisser, zoom 64 à 256 pas ; aperçu du motif, sous-menu GEN ; colonne clavier qui fait entendre et choisit la hauteur, copie par Ctrl + glisser, Legato, longueur fixe, rétrograde, inversion, étirer ×2 et ÷2, transposition par degré, humaniser, Fold sur la gamme ou les notes utilisées, noms d’accords et degrés I à VII, accord en arpège écrit, boucle de la sélection, note fantôme qui ouvre sa piste ; grille et vue d’ensemble sur toute la largeur, motifs voisins visibles en Centered | Synth : non · Player : joue les projets | STYM |
| Générateur euclidien | Aucun | Aucun | Aucun | Aucun | Fenêtre Euclid flottante à 4 couches et 64 pas, cercle d’aperçu, probabilité et courbe d’accents, une couleur par couche, écoute au tempo du motif, OK et Cancel | Synth : non | STYM |
| Polymétrie | Aucune | Aucune | Aucune | Aucune | Chaque piste à sa longueur (jusqu’à 256 pas) et à sa division ; fenêtre Polymetry avec longueur en pas, temps ou mesures, phase, point de reprise, presets, favoris, réalignement, écoute et progression de chaque boucle ; jouée aussi par la routine 68000 | Synth : non | STYM |
| Commandes de pas | Aucune | Aucune | Aucune | Aucune | bxx, txx, gxx, lxx, rxx, mxx pour le son STE ; sxx profondeur SID, dxx désaccord du Timer B, uxx Strum, vxx Step volume (Subtracted ou Scaled), Mxx table de hauteur, Vxx pas du vibrato de puce ; boîte Commands à cases GEM ; menu FX « abréviation - code - explication », Jxx pour l’arpège | Synth : non | STYM |
| Tracker | Aucun (écran repris de Music Mon 2) | Aucun | Aucun | Aucun | 8 notes par pas, jusqu’à 8 colonnes d’effets, raccourcis des trackers, enregistrement en jouant, blocs, INS sur 3 chiffres ; rechercher et remplacer, fondus et VOL du bloc en %, inversion, paste flood, Alt + molette sur les valeurs, aller à la ligne et marque-pages, liste d’ordre du Song, aide des commandes, cloner un motif, rendre un bloc en échantillon DMA ; vumètres, Octave et Step, infobulles des colonnes, boutons < > ; repli d’une piste à sa colonne de notes ; curseur fixe en Centered, avec les motifs voisins du Song de chaque côté ; réglages de l’entrée du Song dans l’en-tête de piste et colonnes AUTO des courbes ; colonnes aux couleurs des pistes ; colonne d’ordre Song/Session ; colonnes Digidrum et DMA cachées tant qu’aucun échantillon n’est chargé ; Audition Off, Track ou Row ; notes de l’hôte montrées en direct et Capture host dans un plugin | Synth : non | STYM |
| Arrangement | Aucun | Aucun | Aucun | Aucun | Fenêtre Sequencer (Ctrl+H) : le Song sur une ligne de temps ; multi-sélection et lasso, édition au clavier, zone de boucle, repères, zoom, vumètres et couleurs de pistes, menus de piste et de bloc ; Play qui reprend où il s’est arrêté ; pistes d’automation sous leur piste ou toutes en bas, bouton pour les montrer ou les cacher, Value... sur un point, clic dans Bars pour sauter pendant la lecture ; vue d’ensemble de tout le Song ; Loop from Loop point ou Start, gardé dans le projet ; curseurs BPM et TK dans les en-têtes de lignes ; fenêtre Song : durées et positions, multi-sélection, transposition par entrée (A1+3), noms et couleurs des motifs, sections et boucle de sélection, usages et remplacement, glisser depuis la liste, rendu WAV d’une plage, défilement et zoom, ascenseur GEM au-delà de six rangées de blocs ; variations d’un motif par piste | Synth : non | STYM |
| Automation du morceau | Par l’hôte seulement | Par l’hôte seulement | Par l’hôte, premier slot seulement | Non précisée | Courbes dans le temps du Song pour tout réglage et le tempo, segments Linear, Smooth (spline monotone), Hold ou Curve. En Authentic 3ch et Multi-PSG : valeurs par entrée du Song (tempo, volume, GAT, SRC, vibrato, enveloppe, son STE…) et courbes limitées aux réglages que la routine 68000 joue, une valeur par pas, reportées dans les lignes du motif à l’export. La commande du pas l’emporte sur la courbe, montrée en pointillés ; pistes d’automation dans la fenêtre Sequencer | Synth : automation de l’hôte seulement | STYM |
| Vue Session | Aucune | Aucune | Aucune | Aucune | Fenêtre Session (Ctrl+W) : une colonne par piste, une ligne par scène, chaque clip un motif ; lancement par scène, Stop all, Quantize, Record, Follow Song, bouton Song ; cases de quatre tailles, autant de pistes et de motifs que la fenêtre en tient, clip qui se remplit en jouant dans la couleur de sa piste. Contrôleurs à grille : Launchpad (dont le Pro MK3), Push 1 à 3, APC, Akai Fire, Maschine MK3, AQ64L, Exquis, pads aux couleurs des pistes, sur les motifs même Session fermée, ou sur les Chipdrums et Digidrums ; curseurs BPM et TK dans sa barre, jouée au clavier de l’ordinateur, couleurs des pistes dans l’Order | Synth : non | STYM |
| Saisie | Faders de la grille | Clavier MIDI | Clavier à l’écran, MIDI, keyswitches pour changer de source | Clavier à l'écran (C2 à C6), MIDI | Clavier ou pads sous le Piano Roll et le Tracker, molettes Pitch et Mod, Oct - / Oct +, Latch, Layer, clavier d’ordinateur, accords MIDI ; métronome ; décompte de 1 ou 2 mesures avant d’enregistrer ; touches blanches sur les motifs et noires sur les banques, sur tout clavier MIDI | Synth : clavier et pads de la fenêtre principale | STYM |
| Plusieurs morceaux | Aucun | Aucun | Aucun | Aucun | Plusieurs Songs par projet ; import de plusieurs sous-morceaux, un Song chacun ; plusieurs projets dans l’application ; menu Projects et une icône par projet sur le bureau, à glisser sur une disquette pour l’enregistrer ou sur la corbeille pour le fermer | Synth : non | STYM |
| Format cible | Sans objet | Sans objet | Sans objet | Sans objet | Projet limité à ce que maxYMiser, TTrak, YM-Tracker ou Arkos Tracker savent exporter | Synth : non | STYM |

## Fichiers

| Domaine | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 | Synth · Player | Avantage |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Import | Aucun | Aucun | Instruments SFZ, accordages Scala ; aucun fichier de musique | Aucun annoncé | YM, SNDH, SC68, MIDI, maxYMiser, YM-Tracker, TTrak, Arkos Tracker, XM, MOD, S3M, OKT, Quartet (partition .4v et échantillons .set, et SNDH convertis de Quartet), en motifs éditables ; modules PT3 (Pro Tracker 3, Vortex Tracker II) et fichiers VGM d’un AY ou d’un YM2149 ; relecture d’un Replay BIN ou d’un module .SYR écrit par STYM2149, pistes DMA et Digidrum comprises ; commande U de maxYMiser complète avec volume et balance du Master ; titre, auteur, année, ripper et convertisseur repris dans l’en-tête du projet, qui prend le nom du morceau ; ni VTX ni AY | Synth : Preset et Drum kit seulement · Player : ouvre ces fichiers pour les jouer | STYM |
| Fidélité des imports | Sans objet | Sans objet | Sans objet | Sans objet | SNDH : 99,994 % des trames exactes sur 11 758 sous-morceaux ; SC68 à sa cadence ou 50 Hz ; groove pour les pas fractionnaires ; tempo, résolution et mesure estimés à l’import, justes pour 100 des 118 titres jugés à l’écoute (85 %) et 91 % au-dessus du seuil de confiance ; nombre d’instruments plafonné au choix, Tous, 128, 64 ou 32, et moins d’instruments écrits : vibratos, glissés et figures de hauteur confiés au vibrato de puce, à la banque de tables de hauteur avec Mxx, aux N trames sur M et au volume tenu sur les pas liés, le tout joué par la routine 68000 ; legato sur les grilles fractionnaires seulement si la lecture reste identique ; boucles trouvées par une capture jusqu’à 10 minutes, malgré un vibrato de phase différente, point de boucle sur un pas ; PT3 et VGM vérifiés seulement sur des fichiers synthétiques | Sans objet | STYM |
| Export de morceaux | Aucun | Aucun | Rendu audio d’un fichier MIDI dans l’application | Aucun annoncé | YM, YM3, YM6, SNDH (en-têtes gardés dans le projet), SC68, MIDI, maxYMiser, YM-Tracker, TTrak, Arkos Tracker 3 ; WAV, stems, registres ; Song en WAV, FLAC ou MP3 avec Length en Time ou Loops, Loop from et Fade out ; rendu WAV d’une plage du Song ; automation reportée par pas dans les lignes du motif pour les exports Authentic ; charge du 68000 estimée en TIK et en % de VBL d’un ST à 8 MHz pour SNDH, SC68 et Replay BIN ; en-têtes SNDH, SC68 et YM6 tirés de Projects > Project info | Synth : Recorder · Player : WAV, FLAC, MP3, aussi en ligne de commande | STYM |
| Replay sur vrai ST | Aucun | Aucun | Aucun | Aucun | Routine 68000 STYMREPL (module .SYR, MIT), 4 variantes avec ou sans Digidrums et DMA, embarquée dans l’export SNDH ; export Replay BIN en un bloc, les parties de la routine choisies par cases GEM ; la routine joue aussi Echo, LFO, SLD avec sa courbe Period, RTG, le YM Pad, l’arpège de la piste, le vibrato de puce, la banque de tables de hauteur, le Step volume et l’automation par entrée du Song, chaque partie sous son EQU ; Multi-PSG sur plusieurs ST ou STE, ou émulateurs (Hatari, Steem, Aranym, MiST, MiSTer FPGA, ...), reliés en MIDI : le PSG 0 envoie un octet de synchro par trame, les autres jouent leur trame à la réception ; export complet (table de pointeurs, PSG choisi sur chaque Atari) ou spécifique (un seul PSG, pour un 520 ST) ; polymétrie sous l’EQU POLY ; Export grisé sans le timer MFP dont le morceau a besoin | Synth : non | STYM |

## Lecteur

La vue Player de STYM2149 et l’application STYM2149 Player partagent le même code : chaque ligne vaut pour les deux, sauf la dernière. STYM2149 Synth n’a pas de lecteur. chipsounds ne lit que des fichiers MIDI. STYM2149 lit aussi les VGM d’un AY ou d’un YM2149.

| Domaine | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | Vue Player et STYM2149 Player | Avantage |
| --- | --- | --- | --- | --- | --- | --- |
| Fichiers lus | Aucun | Aucun | Fichiers MIDI standard, dans l’application seulement | Aucun | YM, SNDH, SC68 (machine AtariAudio et replays de sc68 intégrés, 1 174 fichiers Atari sur 1 182 du corpus modland), modules MOD, XM, S3M, OKT, morceaux Quartet (joués comme sur le ST, mixés pour le YM), projets STYM2149 (titre et compositeur de leur en-tête), listes M3U ; modules PT3 et fichiers VGM d’un AY ou d’un YM2149, vérifiés sur des fichiers synthétiques seulement | STYM |
| Lecture | Aucune | Aucune | Play, Stop, barre de progression | Aucune | Transport, position, Speed (vitesses VBL du ST au centième, Custom de 25 à 400 %), Pitch, Volume et Mute ; voix A, B, C et DMA, et VOICES pour le Multi-PSG (PSG au choix) et de 16 à 64 canaux avec repères T/N/E/D ; vumètre des Digidrums ; oscilloscope ; moniteur de registres ; haut-parleur de moniteur Atari ; passage seul en STE pour un titre à DMA ; mixage YM Measured ou Hatari ; douze outils d’écoute, dont M et S par voix A, B, C et DMA ; Loop from et boucle A-B pendant l’écoute, dans la fenêtre comme dans la vue ; analyseur de spectre en stéréo avec L et R sur STE ; To Studio importe le titre joué dans le Studio ; titres et listes déposés sur le bureau deviennent des raccourcis ; en Color, voyants en relief et oscilloscopes à phosphore vert | STYM |
| Liste de lecture | Aucune | Aucune | Aucune | Aucune | Dossiers récursifs, sous-morceaux, Random par sous-morceau, tris, Move up/down d’un sous-morceau seul, cross-fade, Fade out/in, point de boucle, M3U | STYM |
| Export audio | Aucun | Aucun | Enregistreur audio et rendu hors ligne d’un MIDI | Aucun | WAV, FLAC, MP3 tagués (titre, auteur, genre), Length en Time ou en boucles entières, puis le fondu ; Record all de toute la liste | STYM |
| Application STYM2149 Player | Sans objet | Sans objet | Sans objet | Sans objet | Vue compacte par défaut, icône à pastille Play, réglages à part ; une seule copie, un double clic ouvre le fichier dans celle qui tourne ; associations de fichiers sous Windows et Linux ; stym2149-player-cli joue, liste ou exporte sans fenêtre, avec sous-morceau, boucles, vitesse, machine, table de volume et fondu ; plein écran qui garde la vue Player | STYM |

## MIDI, mélange et interface

| Domaine | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 | Synth · Player | Avantage |
| --- | --- | --- | --- | --- | --- | --- | --- |
| MIDI | Contrôleurs sur tous les réglages, « jamais testés » selon l’auteur | Pitch Bend, Mod Wheel, Sustain | Un canal MIDI par slot, keyswitches, CC sur les réglages | Les 3 canaux pilotés par MIDI ; le reste non précisé | MPE, aftertouch, pédale, Program Change, contrôleurs Launchkey, moniteur MIDI ; MIDI learn complet, avec fenêtre MIDI map, canal, plage et sens, reprise en douceur, encodeurs relatifs, CC 14 bits et NRPN, boutons à bascule, retour vers le contrôleur, menus et commandes appris ; presets Akai Fire, Maschine MK3, Push 1 à 3 et Launchpad ; contrôleurs décrits par un fichier controller.json et un script Lua, relus dès qu’ils changent, dont le Yamaha RS7000 ; moniteur MIDI qui copie et exporte en texte | Synth : le même, avec des fichiers pour les claviers Launchkey, FLkey et Komplete Kontrol | STYM |
| Automation | Paramètres SynthEdit | Environ 56 paramètres | Par CC MIDI ; l’hôte n’automatise que le premier slot (guide de 2015) | Non précisée | 2 285 paramètres d’hôte à identifiants stables, effets compris ; en plus, l’automation propre au Song et ses pistes dans la fenêtre Sequencer (voir Composition) | Synth : les mêmes | STYM |
| Mélange | Aucun | Volume, vumètres L/R en dB | Onglet Mixer : 8 slots, volume, envoi ; sorties multiples | Pan et volume à chaque pas ; sorties multiples | Mixer stéréo par piste, une tranche par PSG en Multi-PSG, Output, Mono, bouton FX ; Master stéréo et sortie L, R ou L+R par PSG ; tranches teintées de la couleur de la piste, solo exclusif et M/S d’un geste, crêtes en dB, renommer, tranches étroites, Send avant le fader, LUFS ; niveaux en couleur ; voix YM en Mono, ABC ou ACB sur le Master, par PSG en Multi-PSG ; oscilloscopes de piste et oscilloscope stéréo, curseur Width ; fenêtre Master Scope ; spectre par piste ; Mixer piloté par une surface Mackie Control (X-Touch, iCON, QCon, FaderPort…) ou par le mode Remote des Motif ES, XS, XF, MOX et MOXF ; gel d’une piste en échantillon DMA | Synth : pas de Mixer · Player : Volume et Mute | STYM |
| Style | Écran de Music Mon 2 (Atari), sans boutons rotatifs | Pastiche GEM, Floppy et Trash | Lecteur ARIA de Plogue, skins XML | Un écran à panneaux bleus, onglets Channel 1 à 3, aperçu de l'onde | Bureau GEM d’après le TOS, police EmuTOS, icônes TOS 1.04, alertes GEM, réglages audio et MIDI en GEM, ascenseurs du GEM ; Color mode, Monochrome (ST) par défaut ou Color (Falcon), le gris en relief du TOS 4 sur le bureau cyan du Falcon ; claviers, molettes, voyants, analyseurs à segments et oscilloscopes à phosphore vert en Color ; barre de menus Fuji, File, Projects, Generators, Edit, Options, Windows ; fenêtres réduites en icônes et icônes de projets sur le bureau ; cases à cocher GEM pour tous les choix Oui/Non | Les mêmes, Color mode compris | STYM |
| Taille et vues | Écran fixe | Écran fixe 1080 × 700 | Cinq onglets (Mixer, Controls, Modulation, Effects, Settings), petite skin au choix | Un seul écran ; taille réglable non précisée | Bureau réglable, vues Synth, Studio et Player, vue compacte ; Settings en onglets, Tracker et Piano Roll redimensionnables ; plein écran par F11 ; Options > Zoom de 50 à 200 %, retenu à part en fenêtre et en plein écran ; Shortcuts en onglets et raccourcis Ctrl modifiables ; OK et Cancel dans les fenêtres d’édition ; animations à 60 images par seconde ; une fenêtre plus haute que l’écran défile ; touches et molettes dessinées d’après des images du dossier Assets | Synth et Player : vue compacte par défaut | STYM |
| Sauvegarde | Par l’hôte seulement | Par l’hôte seulement | Snapshots ; sauvegarde automatique non documentée | Par l'hôte ; presets Save et Load | L’application enregistre le projet toutes les 1 à 10 minutes (5 par défaut) et le propose au démarrage suivant après un plantage ; dans un plugin, l’hôte s’en charge | Synth : la même dans l’application | STYM |
| Langues | Anglais | Anglais | Anglais | Anglais | Infobulles en EN, FR, DE, ES, PT, IT | Les mêmes | STYM |
| Aperçu dans l’hôte | Aucun | Image Snapshot VST3 | NKS | Non précisé | Image Snapshot VST3 | Synth : non vérifié | Égal entre STYM et YM520 (image Snapshot VST3) |

## Points forts de ymVST

- L’esprit tracker de l’Atari : écran repris de Music Mon 2, enveloppe en grille de faders sur 16 niveaux, sans boutons rotatifs.
- Effets typiques du ST : SID, buzzers durs et doux, sync-buzzer, arpège synchronisé à l’hôte.
- Gratuit, sans protection, très léger : une DLL de 670 Ko, sans installateur.
- Réputé fidèle pour son époque : un utilisateur de KVR le juge « probablement un des plus exacts ».

## Points faibles de ymVST

- Abandonné depuis 2003 : v1.0, l’auteur dit qu’il n’y aura « probablement pas » de nouvelle version.
- Windows 32 bits et VST2 seulement ; ne marche plus dans certains hôtes (Studio One, Sk@le).
- Une voix par instance, une seule fréquence de bruit.
- Émulation approximative de l’aveu de l’auteur : bruit juste à 85 %, repliement audible, formes matérielles linéaires.
- Ni effets, ni sons d’usine, ni fichiers.
- Bogues connus : premier pas d’arpège trop court, contrôleurs MIDI jamais testés.

## Points forts de YM520

- Prise en main immédiate : un seul son, tous les réglages sur un seul écran, aucune notion de piste, de mode ou de fenêtre. STYM2149 Synth vise ce même usage.
- Timbre en un bouton : un seul réglage dont le libellé change selon la forme (largeur, forme, formant), avec sa modulation.
- Arpèges d’accord en un clic : 30 modes nommés (OCT, MAJ, MIN…), sans passer par un arpégiateur.
- Couleurs de chorus connues : Juno I, II, I+II.
- Grille Patch Bank : 128 sons visibles d’un coup, un clic pour charger.
- Légèreté et disponibilité : une DLL de 336 Ko, à télécharger dès aujourd’hui.

## Points faibles de YM520

- Windows et VST3 seulement, alors que l’écran annonce VST2 et AU.
- Fidélité non démontrée : horloge fixe de 2 MHz, justesse exacte en simple case à cocher.
- Mono-timbral : un seul son par instance, une seule puce, aucun son STE.
- Aucune composition et aucun fichier : ni séquenceur, ni import, ni export, ni lecteur, ni replay sur vrai ST.
- Pas de vrais échantillons : Digi-Wave est interne.
- Effets en une chaîne fixe : ni Phaser, ni Flanger, ni Drive à types, ni bus d’envoi, ni effets par piste.
- Modulation pauvre : un vibrato et la modulation du Timbre.
- MIDI basique : pas de MPE, d’aftertouch, de Program Change ni de MIDI learn.
- Interface fixe de 1080 × 700, en anglais seulement ; code fermé, sans documentation.

## Points forts de Plogue chipsounds

- Quinze puces dans un seul plugin, avec leurs variantes : on mêle un YM2149 à une NES, un SID ou un POKEY dans la même instance.
- Puces enregistrées et analysées sur le matériel par Plogue ; DAC 4 bits logarithmique.
- Sync Buzzer et trois Hard Waves prêts à jouer au clavier, la relance du Sync Buzzer réglable par le CC71.
- Séquenceur d’ondes (12 séquences en grille façon tableur), arpégiateur et MIDI Delay pour les tours de la chip music.
- Produit commercial vendu et suivi depuis 2009 : Windows, macOS natif sur Apple Silicon, Linux ; VST3, CLAP, AU, AAX, NKS.

## Points faibles de Plogue chipsounds

- Classé « legacy » par Plogue.
- YM2149 à 2 MHz seulement ; aucun mode Atari, aucun son STE ni DMA.
- Six sources pour l’AY ; le mélange carré, bruit et enveloppe des musiciens AY est annoncé « en cours » depuis 2009.
- Ni SID Voice, ni Digidrums, ni timers, ni table de modulation propre au YM.
- Aucune composition ni fichier Atari : ni séquenceur, ni import ou export YM ou SNDH, ni replay sur ST ; un simple lecteur de fichiers MIDI.
- Une réverbération pour seul effet sur l’AY (guide de 2015).
- Payant, code fermé, licence non transférable ; l’hôte n’automatise que le premier slot (guide de 2015).

## Points forts d’AYUNA

- Le moins cher des payants : 8,99 $ (14,99 $ barré), contre 75 $ pour chipsounds.
- Une table de pas par canal, à la manière d’un tracker : chaque pas règle son, bruit, enveloppe, panoramique, volume, hauteur, fréquence du bruit, forme et fréquence de l’enveloppe ; longueur et vitesse réglables.
- Les trois canaux de la puce, chacun dans son onglet et piloté par MIDI ; sorties multiples.
- Drum Mode et Fixed Noise pour les batteries ; presets avec Save, Load, Copy et Paste ; clavier à l’écran.
- Tout neuf : sorti le 12/11/2026, avec trois démos en ligne, dont un Tetris (MSX).

## Points faibles d’AYUNA

- Windows et VST3 seulement ; ni application autonome, ni macOS, ni Linux annoncés.
- Fidélité non documentée : ni horloges, ni table de volumes, ni machine annoncées ; aucun mode Atari, aucun son STE.
- Sources de base : carré, bruit et enveloppe ; ni Sync Buzzer, ni SID Voice, ni échantillons, ni timbre.
- Ni effets, ni LFO, ni arpégiateur annoncés.
- Aucune composition et aucun fichier : ni séquenceur, ni import, ni export, ni lecteur, ni replay sur ST.
- Ni manuel, ni licence, ni numéro de version publiés ; tous droits réservés.

## Points forts de la famille STYM2149

- Trois programmes sur un même code : STYM2149 complet, STYM2149 Synth pour qui veut un instrument simple, STYM2149 Player pour écouter et exporter ; les projets passent de l’un à l’autre, et la Suite les installe d’un coup sous Windows, programme par programme et plugin par plugin.
- Fidélité mesurée et recoupée : émulation cycle-exacte vérifiée contre AtariAudio, ym2149-rs, MiSTer et Hatari ; horloges ST et STE du schéma ; modes Authentic stricts ; mixage Hatari au choix.
- De 1 à 16 puces : Authentic 3ch, Multi-PSG ST/STE mélangés avec Master stéréo, jusqu’à 64 pistes en studio, pour 1,81 % d’un cœur en 64 ch ; et le Multi-PSG rejoué par de vrais Atari ou des émulateurs reliés en MIDI.
- Son STE complet : DMA, LMC1992 avec volumes, mix, basses et aigus, filtres du STE ; une piste peut même être gelée en échantillon DMA.
- Générateurs poussés : Sync Buzzer à 16 pas avec FM et Timer B, SID avec profondeur pas à pas, Sync square, FM Voice, Digidrums et DMA avec leurs éditeurs.
- Synthé moderne en studio : filtre à 7 types, sous-oscillateur, Drive, deux LFO qui modulent aussi les effets de piste, chaîne d’effets réordonnable à 13 blocs (Gate, EQ, Bitcrusher, Width compris), deux bus d’envoi, page de mastering avec un analyseur où l’on édite l’EQ, effets par pas.
- 1024 sons d’usine visibles dans l’hôte, et six morceaux de démo, avec pistes nommées, couleurs et automation, qui montrent l’Authentic YM (ST, STE, Multi-PSG) et l’Extended YM.
- Composition complète : Piano Roll avec ses outils musicaux (degrés, Fold, accords en arpège, humaniser), Tracker et ses outils (rechercher et remplacer, fondus, marque-pages, rendu en DMA), polymétrie par piste avec sa fenêtre, générateur euclidien à 4 couches, Song et fenêtre Sequencer avec boucle, repères, sections, variations par piste et pistes d’automation.
- Seul des cinq à automatiser le morceau lui-même : courbes dans tous les modes, fidèles à la routine 68000 en Authentic ; et une vue Session pilotée par une dizaine de contrôleurs à grille, pads aux couleurs des pistes.
- Le contrôle le plus large : MIDI learn complet (NRPN, CC 14 bits, encodeurs relatifs, retour vers le contrôleur), contrôleurs décrits par des fichiers JSON et Lua que chacun peut écrire, Mixer sur une surface Mackie Control, claviers Novation, NI et Yamaha prêts à l’emploi.
- Écosystème Atari : import et export YM, SNDH, SC68, maxYMiser, YM-Tracker, TTrak, Arkos Tracker ; import des PT3, VGM et Quartet ; SNDH exact à 99,994 %, importé avec peu d’instruments ; tempo et boucles trouvés à l’import ; routine 68000 qui joue aussi Echo, LFO, SLD, RTG, le YM Pad, l’arpège, le vibrato de puce, les tables de hauteur, l’automation et la polymétrie ; Replay BIN relu en projet ; charge du 68000 chiffrée à l’export ; en-tête du projet (titre, auteurs, année) repris dans les exports.
- Lecteur complet, intégré et autonome, qui lit aussi le SC68, le PT3, le VGM et Quartet, montre les voix de chaque puce en Multi-PSG et de 16 à 64 canaux, avec douze outils d’écoute, boucle A-B, To Studio, export audio tagué, associations de fichiers et ligne de commande.
- Large diffusion : cinq formats de plugin (VST2, VST3, CLAP, LV2 sous Linux, AU sous macOS) et une application autonome, Windows 64 et 32 bits, Linux en DEB et RPM, et macOS universel (Apple Silicon et Intel) pour les trois programmes ; plugin allégé, ressources dans un dossier Assets à part.
- Ouvert et validé : AGPLv3, manuels FR et EN en PDF et pages man, infobulles en six langues, pluginval niveau 10, sanitizers, intégration continue sous Windows et Linux.
- Confort de travail : sauvegarde automatique et reprise après un plantage, raccourcis modifiables, zoom de 50 à 200 %, plusieurs projets en icônes sur le bureau.
- Deux modes de couleur : le GEM monochrome du ST, ou le gris en relief du TOS 4 du Falcon sur son bureau cyan.

## Points faibles de la famille STYM2149

- Un seul type de puce, le YM2149 et l’AY : ni SID, ni NES, ni POKEY, que chipsounds réunit dans un plugin.
- Courbe d’apprentissage encore plus raide avec l’automation, la vue Session, la polymétrie, le MIDI learn complet et des fenêtres d’édition encore enrichies : modes, Multi-PSG, générateurs, lignes de commandes, fenêtres. STYM2149 Synth réduit l’écran, mais garde tous les réglages de la vue Synth.
- Pas de timbre en un bouton ; les accords passent par l’arpégiateur (39 accords) ou par l’accord en arpège écrit du Piano Roll, pas par un seul bouton comme sur YM520.
- Effets modernes absents en Authentic et Multi-PSG, par choix de fidélité ; là, les courbes d’automation se limitent aux réglages que joue la routine, à une valeur par pas.
- Même allégé, bien plus lourd que les DLL de 336 Ko (YM520) et 670 Ko (ymVST) : l’application pèse encore près de 30 Mo.
- Imports incomplets : 0,006 % des trames SNDH fausses, 8 fichiers SC68 sur 1 182 qui ne jouent pas, dont 4 que sc68 joue ; PT3 et VGM vérifiés sur des fichiers synthétiques seulement ; ni VTX, ni AY.
- Sous macOS, ni installeur ni notarisation : les bundles se copient à la main et la quarantaine se retire avant le premier lancement.
- VST2 juridiquement gris : SDK refait en « clean room », marque VST de Steinberg.

## Sources

- ymVST : [page d'origine et FAQ (preromanbritain.com)](http://preromanbritain.com/ymvst/), [MyAtari, décembre 2003](https://ftp.pigwa.net/upload/Russ's%20Shared%20Atari%20Files/ST/Online%20Magazines/dec2003/atarivst.htm), [KVR Audio](https://kvraudio.com/product/ymvst_by_gwem), [plugins4free](https://plugins4free.com/plugin/260/)
- Plogue chipsounds : [page produit (plogue.com)](https://www.plogue.com/products/chipsounds.html), [fiche KVR Audio](https://www.kvraudio.com/product/chipsounds-by-plogue), [guide v1.877 (PDF)](https://s3.amazonaws.com/chipsounds/chipsounds_guide.pdf)
- AYUNA : [page produit (nezudex.com)](https://www.nezudex.com/ayuna), [actualités NEZUDEX](https://www.nezudex.com/news), lues le 03/12/2026
- YM520 : le zip v1.3, analysé, puis lancé le 07/12/2026 (comparatif confirmé)
- STYM2149 : son code source au 08/12/2026 (version 0.9.0)
