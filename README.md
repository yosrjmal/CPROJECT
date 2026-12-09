# Assistant personnel — gestion de tâches et de rendez-vous (langage C)

Application console qui permet de gérer un agenda de tâches et de rendez-vous : planification, consultation par période, modification, suppression, suivi d'avancement, détection des retards et des conflits, rappels, recherche et annulation de la dernière opération.

Le projet repose sur trois structures de données dynamiques  : une **liste chaînée triée**, une **pile** et une **file**.

---

## 1. Fonctionnalités

### Modules obligatoires

| Module | Description |
|---|---|
| Tâches / rendez-vous | Ajout d'une activité (type, titre, description, date, heure, durée, priorité). Un rendez-vous dure au moins 1 minute ; une tâche peut être ponctuelle (durée 0). |
| Informations de planification | Date, heure, durée et priorité (1 = haute, 2 = moyenne, 3 = basse) pour chaque activité. |
| Consultation par période | Aujourd'hui, 7 prochains jours, un mois, un jour précis, un intervalle de dates, ou tout l'agenda. |
| Modification / suppression | Modification champ par champ (Entrée = garder la valeur courante), suppression avec confirmation. |
| Suivi d'avancement | États *À faire*, *En cours*, *Terminé*, *Annulé* ;  taux d'avancement. |
| Retards | Une activité active (À faire / En cours) dont la fin est dépassée est marquée `[RETARD]`. |
| Conflits | Détection des chevauchements entre activités actives, à la saisie et dans une liste dédiée. |

### Modules complémentaires

- **Annulation (pile)** : annule la dernière opération (ajout, suppression, modification, changement d'état), jusqu'à 50 opérations.
- **Rappels (file)** : échéances à venir dans un horizon choisi (en heures), la plus proche d'abord.
- **Recherche par mot-clé** dans le titre et la description, sans tenir compte de la casse.
- **Sauvegarde automatique** dans un fichier texte (lu au démarrage, réécrit après chaque opération).
- **Jeu de démonstration** `demo.txt`, chargé à la demande (option 12), fusionné sans doublons, et supprimable proprement (option 13).
- **Réinitialisation** complète de l'agenda (option 14).

---

## 2. Organisation du dépôt

```
.
├── assistant_personnel.c   Code source (fichier unique)
├── demo.txt                  Jeu de test chargé par l'option 12
├── agenda.txt                Sauvegarde automatique (créé à la première exécution)
└── README.md                 Ce fichier

Remarque : fichier d'interface (essai facultatif)

Un fichier d'interface (assistant_interface.c) a été ajouté au dépôt à titre d'essai uniquement. Il n'est pas demandé dans le sujet du projet et il n'est pas finalisé . Il ne fait pas partie du rendu évalué : l'application complète et fonctionnelle reste la version console décrite plus haut (assistant_personnel.c), qui ne dépend pas de ce fichier.
Organisation interne du fichier source, par sections :

1. Types et constantes
2. Dates et heures (conversion jour ↔ date, clé de tri en minutes)
3. Saisie contrôlée
4. Prédicats métier (actif, en retard, chevauchement)
5. Structure 1 : liste chaînée triée (agenda)
6. Structure 2 : pile (historique)
7. Structure 3 : file (rappels)
8. Persistance (lecture / écriture de fichier)
9. Affichage
10. Conflits et retards
11. Opérations sur l'agenda
12. Consultation, avancement, rappels, recherche
13. Démo, suppression de la démo, réinitialisation
14. Menu principal

---

## 3. Compilation et exécution

Prérequis : un compilateur C (gcc ou compatible) supportant C99.

```bash
gcc -Wall -Wextra -std=c99 -o assistant projet_final_ken_kteb.c
./assistant                 # fichier de données par défaut : agenda.txt
./assistant mon_agenda.txt  # fichier de données au choix
```

Sous Windows (MinGW) : `assistant.exe` ou `assistant.exe mon_agenda.txt`.

Pour tester rapidement : lancer le programme, choisir l'option **12** (charge `demo.txt`, qui doit être dans le dossier d'exécution), puis explorer les options 2, 6, 7, 8 et 9. L'option **13** retire ensuite uniquement les activités issues de la démo.

---

## 4. Menu

```
 1. Ajouter une activité        7. Retards
 2. Consulter (par période)     8. Conflits de planification
 3. Modifier une activité       9. Rappels (prochaines échéances)
 4. Supprimer une activité     10. Recherche par mot-clé
 5. Changer l'état (suivi)     11. Annuler la dernière opération
 6. Avancement / terminées     12. Charger la démo (demo.txt)
 0. Quitter                    13. Supprimer la démo
                               14. Réinitialiser l'agenda
```

---

## 5. Format des fichiers de données

Une activité par ligne, champs séparés par `|` :

```
id|type|année|mois|jour|heure|minute|durée|priorité|état|titre|description[|demo]
```

- `type` : 0 = tâche, 1 = rendez-vous
- `priorité` : 1 = haute, 2 = moyenne, 3 = basse
- `état` : 0 = à faire, 1 = en cours, 2 = terminé, 3 = annulé
- le dernier champ `demo` (0/1) est facultatif (absent des anciens fichiers = 0)

Exemple (`demo.txt`) :

```
7|1|2026|12|12|10|0|90|2|0|Soutenance du projet|Salle A, présenter l'application
```

Les messages du programme sont volontairement écrits sans accents pour s'afficher correctement dans toutes les consoles.

---

## 6. Contrôles d'intégrité

- Saisies validées (entiers bornés, dates réelles entre 1970 et 2200 en tenant compte des années bissextiles, heures HH:MM).
- Doublons refusés (même type, même titre sans tenir compte de la casse, même date et heure).
- Ajout ou déplacement dans le passé refusé.
- Rendez-vous d'au moins 1 minute ; un rendez-vous futur ne peut pas être « en cours » ou « terminé ».
- Une activité terminée ou annulée ne peut pas être modifiée : il faut d'abord la rouvrir.
- Conflits signalés avec demande de confirmation.
- Le caractère `|` saisi est remplacé par `/` pour préserver le format du fichier.
- Lignes invalides ou en double ignorées au chargement.
- Toutes les allocations sont vérifiées ; en cas d'échec l'opération est annulée proprement.
- Toute la mémoire est libérée à la sortie.

---

## 7. Auteur

Yosr Jmal , Rabeb Ladhari, Ons Ben Abdelkader.
