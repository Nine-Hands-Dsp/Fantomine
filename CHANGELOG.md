# Fantomine - historique des modifications

## 2.5.1 (25 déc. 2026)
- Une taille de fenêtre changée à la main (menu Plugin Size ou coin tiré à la souris) vaut tant que la session est ouverte, même si la fenêtre est fermée puis rouverte. Elle n'est plus enregistrée : à la réouverture du projet, la fenêtre est à la taille par défaut.

## 2.5.0 (25 déc. 2026)
- La fenêtre s'ouvre tout de suite à la bonne taille : la taille par défaut choisie, jamais une autre avant.
- Une taille changée dans une fenêtre (menu Plugin Size ou coin tiré à la souris) est gardée, à la taille exacte, et enregistrée avec le projet.
- Default Size : une taille par défaut pour ce plugin (This Plugin) ou pour tous les plugins NINE HANDS | DSP (All My Plugins). Le dernier choix gagne : il s'applique à toutes les fenêtres, dans tous les projets.
- Un preset rappelé ou une annulation ne change jamais la taille d'une fenêtre.

## 2.4.0 (25 déc. 2026)
- Presets dans un dossier : Load User Preset, Save User Preset et Preset Folder (clic sur la barre de presets ou clic droit) enregistrent et chargent autant de presets que voulu dans le dossier choisi, sous-dossiers compris. Un dossier par pédale, ou un seul pour toutes les pédales.
- Les anciens presets User 1 à 9 sont repris automatiquement dans ce dossier.
- Barre de presets : les flèches ◀ ▶ restent toujours affichées, même pendant un réglage, et parcourent les presets d'usine puis ceux du dossier.
- Le menu des presets s'ouvre centré sur la barre.
- L'écran des presets n'est plus jamais vide : le nom du preset reste affiché, suivi de « * » dès qu'un réglage a changé.
- Taille par défaut de la fenêtre : elle est gardée dans tous les cas (projet rouvert, chaîne ou preset rappelé), et les fenêtres déjà ouvertes la suivent.
- Potards toujours nets en rotation (plus de flou).
- Menus communs avec une majuscule à chaque mot.

## 2.3.0 (24 déc. 2026)

Suivi de note
- Nouveau suivi de hauteur : plus de sauts d'octave ni de fausses notes au moment de l'attaque, quand l'ancienne note sonne encore sous la nouvelle, ni en fin de note.
- Accordages graves : suivi jusqu'au Do1 ; riffs rapides sur une 7 cordes suivis sans erreur.
- Une note jouée sans coup de médiator (hammer-on, pull-off, glissé) est reconnue sans être confondue avec son octave.
- Quand la hauteur n'est pas sûre, la voix garde sa note au lieu de chanter une fausse note.

Tirés, vibrato, tige de vibrato
- Tirés et vibrato des doigts suivis en continu, sans GLIDE : la voix colle au geste.
- Tige de vibrato pendant la tenue de la note : suivie jusqu'à la fin du son, plongeons d'une octave compris ; un coup de tige n'est plus pris pour une nouvelle note.
- La voix anticipe le mouvement de la main : elle n'est plus en retard sur un vibrato large.
- Ronflette d'un micro simple bobinage : elle ne fige plus la voix pendant un vibrato en fin de note.

Trémolo au médiator
- Rejouer la même note pendant son sustain ne relance plus la note : ni glissando, ni vibrato qui repart de zéro.
- Trémolo avec tiré : la voix suit la hauteur à chaque coup.

MIDI et pédales
- Un CC agit tout de suite sur le son, à l'endroit exact où il arrive, aussi pendant un rendu hors ligne du DAW.
- Pédales PITCH et OCTAVE : course réelle apprise automatiquement (0 et 100 % atteints même si la pédale n'envoie pas 0 à 127), mouvement sans paliers. Clic droit > Settings > « Reset pitch pedal range » / « Reset octave pedal range ».
- Les réglages de la pédale d'octave s'appellent désormais « Octave Pedal » et « Octave Pedal Range » dans le DAW ; dans un projet existant, sa plage revient à « -1 > +1 oct ».

Interface
- Potards nets : plus de flou de mouvement.
- Ligne d'état : elle remplace le nom du preset sans superposer les deux textes.

## 2.2.2 (20 déc. 2026)
- Nom de fabricant « Nine Hands DSP » au lieu de « NINE HANDS | DSP » : REAPER range désormais le plugin dans le dossier « Nine Hands DSP » (il coupait l'ancien nom au « | » et affichait « NINE HANDS »). Les projets existants retrouvent le plugin normalement.

## 2.2.1 (30 nov. 2026)
- Taille de la fenetre : a chaque ouverture d'un projet, d'une chaine ou d'un preset, la fenetre s'ouvre a la taille par defaut choisie (clic droit > Plugin size > Default size). Une taille choisie pour une seule fenetre reste valable jusqu'a la fermeture de REAPER.

