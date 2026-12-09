/*
 * ASSISTANT PERSONNEL - version INTERFACE GRAPHIQUE (GTK 3)
 *
 * Meme coeur que la version console (liste chainee triee, pile, file), mais :
 *   - plus aucune saisie/affichage console : tout passe par des fenetres GTK ;
 *   - les operations metier sont les fonctions core_xxx() (valident et renvoient un code + message).
 *
 * Compilation (MSYS2 MinGW64 / Linux) :
 *   gcc -Wall -Wextra -std=c99 -o assistant_gui assistant_gui.c $(pkg-config --cflags --libs gtk+-3.0)
 * (sous Windows, ajouter -mwindows pour cacher la console)
 */
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <limits.h>
#include <time.h>

#define TITRE_MAX       64
#define DESC_MAX        128
#define FICHIER_DEFAUT  "agenda.txt"   /* sauvegarde automatique (lu au demarrage, ecrit en continu) */
#define FICHIER_DEMO    "demo.txt"     /* jeu de test, lu uniquement par l'option 12 du menu */
#define MAX_HISTORIQUE  50      /* taille maximale de la pile d'annulation */

typedef enum { TACHE = 0, RDV = 1 } TypeActivite;
typedef enum { A_FAIRE = 0, EN_COURS = 1, TERMINE = 2, ANNULE = 3 } Etat;

typedef struct Activite {
    int id;
    TypeActivite type;
    char titre[TITRE_MAX];
    char desc[DESC_MAX];
    int annee, mois, jour;
    int heure, minute;
    int duree;              /* en minutes (0 = ponctuelle) */
    int priorite;           /* 1 = haute, 2 = moyenne, 3 = basse */
    Etat etat;
    int demo;               /* 1 = ajoutee par le chargement de la demo (option 12) */
    struct Activite *suivant;
} Activite;

/* --- Pile : historique des operations --- */
typedef enum { OP_AJOUT, OP_SUPPR, OP_MODIF, OP_ETAT } TypeOp;
typedef struct Op {
    TypeOp type;
    int id;                 /* activite concernee */
    Activite avant;         /* copie de l'activite AVANT l'operation */
    struct Op *suivant;
} Op;

/* --- File : rappels --- */
typedef struct NoeudFile {
    Activite a;             /* copie de l'activite */
    struct NoeudFile *suivant;
} NoeudFile;
typedef struct { NoeudFile *tete, *queue; int taille; } File;

static const char *LIB_ETAT[] = { "À faire", "En cours", "Terminé", "Annulé" };
static const char *LIB_PRIO[] = { "", "Haute", "Moyenne", "Basse" };
static const char *LIB_TYPE[] = { "Tâche", "RDV" };

/* ---------------- Variables globales ---------------- */
static Activite *agenda = NULL;     /* liste chainee triee */
static Op *pile = NULL;             /* sommet de la pile   */
static int taille_pile = 0;
static File rappels = { NULL, NULL, 0 };
static int prochain_id = 1;
static const char *fichier = FICHIER_DEFAUT;
static const char *MSG_MEMOIRE = "Erreur : mémoire insuffisante, opération annulée.";

/* ---------------- Dates et heures ---------------- */
static int est_bissextile(int a) { return (a % 4 == 0 && a % 100 != 0) || a % 400 == 0; }

static int jours_dans_mois(int m, int a) {
    static const int t[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return (m == 2 && est_bissextile(a)) ? 29 : t[m - 1];
}

static int date_valide(int j, int m, int a) {
    return a >= 1970 && a <= 2200 && m >= 1 && m <= 12 && j >= 1 && j <= jours_dans_mois(m, a);
}

/* nombre de jours depuis le 01/01/1970 */
static long jours_depuis_epoque(int y, int m, int d) {
    y -= (m <= 2);
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = y - era * 400;
    long doy = (153L * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void date_de_jours(long z, int *y, int *m, int *d) {
    z += 719468;
    long era = (z >= 0 ? z : z - 146096) / 146097;
    long doe = z - era * 146097;
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long yy = yoe + era * 400;
    long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yy + (*m <= 2));
}

/* cle de tri : minutes depuis le 01/01/1970 00:00 */
static long cle_de(int a, int m, int j, int h, int mi) {
    return jours_depuis_epoque(a, m, j) * 1440L + h * 60 + mi;
}
static long cle(const Activite *a) { return cle_de(a->annee, a->mois, a->jour, a->heure, a->minute); }
static long fin_reelle(const Activite *a) { return cle(a) + a->duree; }
static long fin_conflit(const Activite *a) { return cle(a) + (a->duree > 0 ? a->duree : 1); }

/* instant present (horloge de l'ordinateur) */
static long maintenant(void) {
    time_t t = time(NULL);
    struct tm *lt = localtime(&t);
    if (!lt) return 0;
    return cle_de(lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday, lt->tm_hour, lt->tm_min);
}

static void texte_cle(long k, char *out, size_t n) {
    int y, m, d;
    long j = k / 1440, r = k % 1440;
    date_de_jours(j, &y, &m, &d);
    snprintf(out, n, "%02d/%02d/%04d %02d:%02d", d, m, y, (int)(r / 60), (int)(r % 60));
}

static void date_du_jour(int *j, int *m, int *a) { date_de_jours(maintenant() / 1440, a, m, j); }

/* ---------------- Utilitaires texte ---------------- */
static void nettoyer(char *s) {          /* supprime les espaces en debut et fin */
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    size_t i = 0;
    while (s[i] && isspace((unsigned char)s[i])) i++;
    if (i) memmove(s, s + i, strlen(s + i) + 1);
}

static int contient_ci(const char *texte, const char *motif) {
    size_t n = strlen(texte), m = strlen(motif);
    if (m == 0) return 1;
    for (size_t i = 0; i + m <= n; i++) {
        size_t k = 0;
        while (k < m && tolower((unsigned char)texte[i + k]) == tolower((unsigned char)motif[k])) k++;
        if (k == m) return 1;
    }
    return 0;
}

static int memes_textes_ci(const char *a, const char *b) {
    return strlen(a) == strlen(b) && contient_ci(a, b);
}

/* ---------------- Predicats metier ---------------- */
static int actif(const Activite *a) { return a->etat == A_FAIRE || a->etat == EN_COURS; }
static int en_retard(const Activite *a, long now) { return actif(a) && fin_reelle(a) < now; }
static int chevauche(const Activite *a, const Activite *b) {
    return cle(a) < fin_conflit(b) && cle(b) < fin_conflit(a);
}

/* ---------------- Structures de donnees + persistance (inchanges) ---------------- */
/* a avant b ? : date/heure, puis priorite (haute d'abord), puis id */
static int avant(const Activite *a, const Activite *b) {
    long ka = cle(a), kb = cle(b);
    if (ka != kb) return ka < kb;
    if (a->priorite != b->priorite) return a->priorite < b->priorite;
    return a->id < b->id;
}

/* relie un noeud deja alloue a sa place dans la liste (aucune allocation) */
static void rattacher(Activite *n) {
    n->suivant = NULL;
    if (!agenda || avant(n, agenda)) { n->suivant = agenda; agenda = n; return; }
    Activite *p = agenda;
    while (p->suivant && !avant(n, p->suivant)) p = p->suivant;
    n->suivant = p->suivant;
    p->suivant = n;
}

/* sort un noeud de la liste SANS le liberer (renvoie NULL s'il n'existe pas) */
static Activite *detacher(int id) {
    Activite *prec = NULL, *p = agenda;
    while (p && p->id != id) { prec = p; p = p->suivant; }
    if (!p) return NULL;
    if (prec) prec->suivant = p->suivant; else agenda = p->suivant;
    p->suivant = NULL;
    return p;
}

/* copie src dans un nouveau noeud ; NULL si l'allocation echoue */
static Activite *inserer_trie(const Activite *src) {
    Activite *n = malloc(sizeof *n);
    if (!n) return NULL;
    *n = *src;
    rattacher(n);
    return n;
}

static int retirer(int id) {             /* detache puis libere */
    Activite *n = detacher(id);
    if (!n) return 0;
    free(n);
    return 1;
}

static Activite *chercher(int id) {
    for (Activite *p = agenda; p; p = p->suivant) if (p->id == id) return p;
    return NULL;
}

static void liberer_agenda(void) {
    while (agenda) { Activite *t = agenda; agenda = agenda->suivant; free(t); }
}

/* doublon : meme type, meme titre (sans tenir compte de la casse), meme date et heure */
static Activite *trouver_doublon(const Activite *a, int ignorer_id) {
    long k = cle(a);
    for (Activite *p = agenda; p; p = p->suivant) {
        if (cle(p) > k) break;                       /* liste triee */
        if (p->id != ignorer_id && p->type == a->type && cle(p) == k &&
            memes_textes_ci(p->titre, a->titre))
            return p;
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/*  STRUCTURE 2 : pile (historique / annulation)                       */
/* ------------------------------------------------------------------ */
static int empiler(TypeOp type, int id, const Activite *avant_op) {
    Op *o = malloc(sizeof *o);
    if (!o) return 0;
    memset(&o->avant, 0, sizeof o->avant);
    o->type = type;
    o->id = id;
    if (avant_op) o->avant = *avant_op;
    o->avant.suivant = NULL;
    o->suivant = pile;
    pile = o;
    taille_pile++;
    if (taille_pile > MAX_HISTORIQUE) {              /* on oublie l'operation la plus ancienne */
        Op *p = pile;
        while (p->suivant && p->suivant->suivant) p = p->suivant;
        free(p->suivant);
        p->suivant = NULL;
        taille_pile--;
    }
    return 1;
}

static int depiler(void) {                           /* retire et libere le sommet */
    if (!pile) return 0;
    Op *t = pile;
    pile = t->suivant;
    free(t);
    taille_pile--;
    return 1;
}

static void vider_pile(void) { while (depiler()) { } }

/* ------------------------------------------------------------------ */
/*  STRUCTURE 3 : file (rappels)                                       */
/* ------------------------------------------------------------------ */
static int enfiler(File *f, const Activite *a) {
    NoeudFile *n = malloc(sizeof *n);
    if (!n) return 0;
    n->a = *a;
    n->a.suivant = NULL;
    n->suivant = NULL;
    if (f->queue) f->queue->suivant = n; else f->tete = n;
    f->queue = n;
    f->taille++;
    return 1;
}

static int defiler(File *f, Activite *out) {
    if (!f->tete) return 0;
    NoeudFile *t = f->tete;
    *out = t->a;
    f->tete = t->suivant;
    if (!f->tete) f->queue = NULL;
    f->taille--;
    free(t);
    return 1;
}

static void vider_file(File *f) { Activite a; while (defiler(f, &a)) { } }

/* La file est remplie dans l'ordre de l'agenda trie : le plus proche sort en premier */
static int reconstruire_rappels(void) {
    long now = maintenant();
    vider_file(&rappels);
    for (Activite *p = agenda; p; p = p->suivant)
        if (actif(p) && cle(p) >= now && !enfiler(&rappels, p)) {
            vider_file(&rappels);
            return 0;
        }
    return 1;
}

/* ------------------------------------------------------------------ */
/*  Persistance                                                        */
/* ------------------------------------------------------------------ */
static void sauvegarder(void) {
    FILE *f = fopen(fichier, "w");
    if (!f) { puts("Attention : sauvegarde impossible."); return; }
    int ok = 1;
    for (Activite *a = agenda; a; a = a->suivant)
        if (fprintf(f, "%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%s|%s|%d\n", a->id, a->type, a->annee, a->mois,
                    a->jour, a->heure, a->minute, a->duree, a->priorite, a->etat, a->titre,
                    a->desc, a->demo) < 0)
            ok = 0;
    if (fclose(f) != 0) ok = 0;
    if (!ok) puts("Attention : erreur pendant la sauvegarde.");
}

/* Lit un fichier de donnees. nouveaux_id = 1 : les identifiants du fichier sont ignores et
 * de nouveaux sont attribues (fusion dans un agenda existant). Renvoie 0 si le fichier
 * n'existe pas ; sinon 1, avec le nombre de lignes ajoutees et ignorees. */
static int lire_fichier(const char *nom, int nouveaux_id, int *ajoutees, int *ignorees) {
    FILE *f = fopen(nom, "r");
    if (!f) return 0;
    char ligne[512];
    *ajoutees = 0;
    *ignorees = 0;
    while (fgets(ligne, sizeof ligne, f)) {
        Activite a;
        int t, e;
        memset(&a, 0, sizeof a);
        int pos = 0;
        sscanf(ligne, "%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%n", &a.id, &t, &a.annee, &a.mois, &a.jour,
               &a.heure, &a.minute, &a.duree, &a.priorite, &e, &pos);
        if (pos > 0) {                               /* fin de ligne : titre|description[|demo] */
            char *reste = ligne + pos;
            reste[strcspn(reste, "\r\n")] = 0;
            char *s1 = strchr(reste, '|');           /* '|' ne peut pas figurer dans un texte */
            char *s2 = s1 ? strchr(s1 + 1, '|') : NULL;
            snprintf(a.titre, sizeof a.titre, "%.*s", (int)(s1 ? (size_t)(s1 - reste) : strlen(reste)), reste);
            if (s1)
                snprintf(a.desc, sizeof a.desc, "%.*s", (int)(s2 ? (size_t)(s2 - (s1 + 1)) : strlen(s1 + 1)), s1 + 1);
            if (s2) a.demo = atoi(s2 + 1) == 1;      /* anciens fichiers : pas de champ = 0 */
        }
        nettoyer(a.titre);
        nettoyer(a.desc);
        if (pos == 0 || a.id < 1 || !date_valide(a.jour, a.mois, a.annee) || t < 0 || t > 1 ||
            e < 0 || e > 3 || a.heure < 0 || a.heure > 23 || a.minute < 0 || a.minute > 59 ||
            a.duree < 0 || a.duree > 1440 || a.priorite < 1 || a.priorite > 3 || !a.titre[0]) {
            (*ignorees)++;
            continue;
        }
        a.type = (TypeActivite)t;
        a.etat = (Etat)e;
        if (nouveaux_id) {
            if (trouver_doublon(&a, 0)) { (*ignorees)++; continue; }
            a.id = prochain_id;
            a.demo = 1;                              /* marque : activite venant de la demo */
        } else if (chercher(a.id) || trouver_doublon(&a, 0)) {
            (*ignorees)++;
            continue;
        }
        if (!inserer_trie(&a)) { puts(MSG_MEMOIRE); break; }
        (*ajoutees)++;
        if (nouveaux_id) prochain_id++;
        else if (a.id >= prochain_id) prochain_id = a.id + 1;
    }
    fclose(f);
    return 1;
}

/* chargement implicite au demarrage : fichier absent = agenda vide */
static void charger(void) {
    int ajoutees, ignorees;
    if (!lire_fichier(fichier, 0, &ajoutees, &ignorees)) return;
    if (ignorees > 0)
        printf("Chargement : %d ligne(s) invalide(s) ou en double ignoree(s).\n", ignorees);
}

static int memes_infos(const Activite *a, const Activite *b) {
    return a->type == b->type && !strcmp(a->titre, b->titre) && !strcmp(a->desc, b->desc) &&
           cle(a) == cle(b) && a->duree == b->duree && a->priorite == b->priorite;
}

/* Retire de l'historique les operations qui concernent une activite de la demo encore presente
 * (elles n'auraient plus de sens une fois l'activite supprimee). */
static void purger_pile_demo(void) {
    Op *prec = NULL, *o = pile;
    while (o) {
        Activite *p = chercher(o->id);
        Op *suiv = o->suivant;
        if (p && p->demo) {
            if (prec) prec->suivant = suiv; else pile = suiv;
            free(o);
            taille_pile--;
        } else prec = o;
        o = suiv;
    }
}

/* ================================================================== */
/*  COEUR : operations sans aucune saisie / affichage console          */
/*  Chacune valide, agit, et renvoie un code (R_xxx) + un message.     */
/* ================================================================== */
enum { RES_OK = 0, RES_PASSE, RES_DOUBLON, RES_CONFLIT, RES_MEMOIRE, RES_REFUSE, RES_RIEN };

/* nombre d'activites en conflit avec a ; remplit out avec les 5 premieres (si out != NULL) */
static int liste_conflits_de(const Activite *a, char *out, size_t n) {
    int c = 0;
    if (out && n) out[0] = 0;
    if (!actif(a)) return 0;
    for (Activite *p = agenda; p; p = p->suivant) {
        if (p->id == a->id || !actif(p) || !chevauche(a, p)) continue;
        if (out && n && c < 5) {
            size_t l = strlen(out);
            snprintf(out + l, n - l, "• #%d %s (%02d/%02d/%04d %02d:%02d)\n", p->id, p->titre,
                     p->jour, p->mois, p->annee, p->heure, p->minute);
        }
        c++;
    }
    return c;
}

static int en_conflit(const Activite *p) {
    if (!actif(p)) return 0;
    for (Activite *q = agenda; q; q = q->suivant)
        if (q != p && actif(q) && chevauche(p, q)) return 1;
    return 0;
}

static int compter_retards(void) {
    long now = maintenant();
    int n = 0;
    for (Activite *p = agenda; p; p = p->suivant) if (en_retard(p, now)) n++;
    return n;
}

static int compter_conflits(void) {                 /* nombre de paires en conflit */
    int n = 0;
    for (Activite *p = agenda; p; p = p->suivant) {
        if (!actif(p)) continue;
        for (Activite *q = p->suivant; q; q = q->suivant) {
            if (cle(q) >= fin_conflit(p)) break;    /* liste triee */
            if (actif(q) && chevauche(p, q)) n++;
        }
    }
    return n;
}

static int compter_demo(void) {
    int n = 0;
    for (Activite *p = agenda; p; p = p->suivant) if (p->demo) n++;
    return n;
}

static int core_ajouter(Activite *a, int forcer, char *msg, size_t n) {
    if (cle(a) < maintenant()) {
        snprintf(msg, n, "La date et l'heure sont dans le passé.");
        return RES_PASSE;
    }
    Activite *d = trouver_doublon(a, 0);
    if (d) {
        snprintf(msg, n, "Doublon de l'activité #%d (même type, titre, date et heure).", d->id);
        return RES_DOUBLON;
    }
    a->id = prochain_id;
    a->etat = A_FAIRE;
    a->demo = 0;
    a->suivant = NULL;
    if (!forcer && liste_conflits_de(a, msg, n) > 0) return RES_CONFLIT;   /* msg = liste des conflits */
    if (!inserer_trie(a)) { snprintf(msg, n, "%s", MSG_MEMOIRE); return RES_MEMOIRE; }
    if (!empiler(OP_AJOUT, a->id, NULL)) {
        retirer(a->id);
        snprintf(msg, n, "%s", MSG_MEMOIRE);
        return RES_MEMOIRE;
    }
    prochain_id++;
    sauvegarder();
    snprintf(msg, n, "Activité #%d ajoutée.", a->id);
    return RES_OK;
}

static int core_modifier(int id, const Activite *nouv, int forcer, char *msg, size_t n) {
    Activite *p = chercher(id);
    if (!p) { snprintf(msg, n, "Activité introuvable."); return RES_REFUSE; }
    if (!actif(p)) {
        snprintf(msg, n, "Une activité terminée ou annulée ne peut pas être modifiée.\n"
                         "Rouvrez-la d'abord (état « À faire »).");
        return RES_REFUSE;
    }
    Activite ancienne = *p, nv = *nouv;
    ancienne.suivant = NULL;
    nv.suivant = NULL;
    nv.id = id; nv.etat = p->etat; nv.demo = p->demo;
    if (memes_infos(&ancienne, &nv)) { snprintf(msg, n, "Aucune modification."); return RES_RIEN; }
    if (cle(&nv) != cle(&ancienne) && cle(&nv) < maintenant()) {
        snprintf(msg, n, "La nouvelle date et heure sont dans le passé.");
        return RES_PASSE;
    }
    Activite *d = trouver_doublon(&nv, id);
    if (d) { snprintf(msg, n, "Cela ferait un doublon de l'activité #%d.", d->id); return RES_DOUBLON; }
    if (!forcer && liste_conflits_de(&nv, msg, n) > 0) return RES_CONFLIT;
    if (!empiler(OP_MODIF, id, &ancienne)) { snprintf(msg, n, "%s", MSG_MEMOIRE); return RES_MEMOIRE; }
    Activite *x = detacher(id);                      /* modification en place : aucune allocation */
    *x = nv;
    rattacher(x);
    sauvegarder();
    snprintf(msg, n, "Activité #%d modifiée.", id);
    return RES_OK;
}

static int core_supprimer(int id, char *msg, size_t n) {
    Activite *p = chercher(id);
    if (!p) { snprintf(msg, n, "Activité introuvable."); return RES_REFUSE; }
    Activite copie = *p;
    copie.suivant = NULL;
    if (!empiler(OP_SUPPR, id, &copie)) { snprintf(msg, n, "%s", MSG_MEMOIRE); return RES_MEMOIRE; }
    retirer(id);
    sauvegarder();
    snprintf(msg, n, "Activité #%d supprimée (annulable).", id);
    return RES_OK;
}

static int core_changer_etat(int id, Etat ne, char *msg, size_t n) {
    Activite *p = chercher(id);
    if (!p) { snprintf(msg, n, "Activité introuvable."); return RES_REFUSE; }
    if (ne == p->etat) { snprintf(msg, n, "État inchangé."); return RES_RIEN; }
    if (!actif(p) && ne != A_FAIRE) {
        snprintf(msg, n, "Une activité terminée ou annulée ne peut être que rouverte (état « À faire »).");
        return RES_REFUSE;
    }
    if (p->type == RDV && (ne == EN_COURS || ne == TERMINE) && cle(p) > maintenant()) {
        snprintf(msg, n, "Un rendez-vous ne peut pas être en cours ou terminé avant son heure de début.");
        return RES_REFUSE;
    }
    Activite avant_op = *p;
    avant_op.suivant = NULL;
    if (!empiler(OP_ETAT, id, &avant_op)) { snprintf(msg, n, "%s", MSG_MEMOIRE); return RES_MEMOIRE; }
    p->etat = ne;
    sauvegarder();
    snprintf(msg, n, "Activité #%d : état → %s.", id, LIB_ETAT[ne]);
    return RES_OK;
}

static int core_annuler(char *msg, size_t n) {
    Op *op = pile;                                   /* sommet de la pile, sans le retirer */
    if (!op) { snprintf(msg, n, "Historique vide : rien à annuler."); return RES_RIEN; }
    switch (op->type) {
    case OP_AJOUT:
        retirer(op->id);
        snprintf(msg, n, "Annulé : ajout de #%d.", op->id);
        break;
    case OP_SUPPR:
        if (chercher(op->id) || trouver_doublon(&op->avant, op->id)) {
            snprintf(msg, n, "Annulation impossible : elle créerait un doublon.");
            return RES_REFUSE;
        }
        if (!inserer_trie(&op->avant)) { snprintf(msg, n, "%s", MSG_MEMOIRE); return RES_MEMOIRE; }
        snprintf(msg, n, "Annulé : suppression de #%d (activité restaurée).", op->id);
        break;
    case OP_MODIF:
    case OP_ETAT: {
        if (trouver_doublon(&op->avant, op->id)) {
            snprintf(msg, n, "Annulation impossible : elle créerait un doublon.");
            return RES_REFUSE;
        }
        Activite *x = detacher(op->id);
        if (x) { *x = op->avant; x->suivant = NULL; rattacher(x); }
        snprintf(msg, n, op->type == OP_MODIF ? "Annulé : modification de #%d."
                                              : "Annulé : changement d'état de #%d.", op->id);
        break;
    }
    }
    depiler();
    sauvegarder();
    return RES_OK;
}

static int core_demo(char *msg, size_t n) {
    int aj, ig;
    if (!lire_fichier(FICHIER_DEMO, 1, &aj, &ig)) {
        snprintf(msg, n, "Fichier de démo introuvable (%s).\nPlacez-le dans le dossier du programme.",
                 FICHIER_DEMO);
        return RES_REFUSE;
    }
    if (aj > 0) sauvegarder();
    snprintf(msg, n, "Démo : %d activité(s) ajoutée(s), %d ignorée(s) (doublon ou ligne invalide).", aj, ig);
    return RES_OK;
}

static int core_supprimer_demo(void) {               /* renvoie le nombre supprime */
    int n = compter_demo();
    if (n == 0) return 0;
    purger_pile_demo();
    Activite *prec = NULL, *p = agenda;
    while (p) {
        Activite *suiv = p->suivant;
        if (p->demo) {
            if (prec) prec->suivant = suiv; else agenda = suiv;
            free(p);
        } else prec = p;
        p = suiv;
    }
    sauvegarder();
    return n;
}

static void core_reinitialiser(void) {
    liberer_agenda();
    vider_pile();
    vider_file(&rappels);
    prochain_id = 1;
    sauvegarder();
}

/* ================================================================== */
/*  INTERFACE GTK                                                      */
/* ================================================================== */
#define CB_PARAMS GtkWidget *w G_GNUC_UNUSED, gpointer d G_GNUC_UNUSED

enum { COL_ID, COL_TYPE, COL_DATE, COL_HEURE, COL_DUREE, COL_PRIO, COL_ETAT, COL_TITRE, COL_DESC,
       COL_COULEUR, COL_FONDPRIO, NB_COL };
enum { F_TOUT, F_AUJ, F_7J, F_MOIS, F_INTERVALLE, F_RETARD, F_CONFLIT, F_RAPPELS };

static GtkWidget *fen, *tree, *lbl_statut, *combo_filtre, *champ_recherche;
static GtkListStore *store;
static int filtre = F_TOUT;
static long f_debut = LONG_MIN, f_fin = LONG_MAX;      /* filtre "intervalle de dates" */
static int reset_combo = 0;                            /* evite la recursion du signal "changed" */

/* ---------------- petites boites de dialogue ---------------- */
static void info_gui(GtkWidget *parent, GtkMessageType type, const char *msg) {
    GtkWidget *dlg = gtk_message_dialog_new(GTK_WINDOW(parent), GTK_DIALOG_MODAL, type,
                                            GTK_BUTTONS_OK, "%s", msg);
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

static int confirmer_gui(const char *question, const char *detail) {
    GtkWidget *dlg = gtk_message_dialog_new(GTK_WINDOW(fen), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                            GTK_BUTTONS_YES_NO, "%s", question);
    if (detail && detail[0]) gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dlg), "%s", detail);
    int r = gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
    return r == GTK_RESPONSE_YES;
}

static void texte_valide(GtkWidget *entree, const char *s) {   /* ancien fichier non UTF-8 : on nettoie */
    char *v = g_utf8_make_valid(s, -1);
    gtk_entry_set_text(GTK_ENTRY(entree), v);
    g_free(v);
}

static void couper_utf8(char *s) {                    /* retire un caractere UTF-8 coupe en fin de chaine */
    const char *fin;
    if (!g_utf8_validate(s, -1, &fin)) s[fin - s] = 0;
}

static void ligne_grille(GtkWidget *grille, int ligne, const char *texte, GtkWidget *w) {
    GtkWidget *l = gtk_label_new(texte);
    gtk_widget_set_halign(l, GTK_ALIGN_END);
    gtk_widget_set_valign(l, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grille), l, 0, ligne, 1, 1);
    gtk_widget_set_hexpand(w, TRUE);
    gtk_grid_attach(GTK_GRID(grille), w, 1, ligne, 1, 1);
}

/* ---------------- formulaire d'une activite (ajout ET modification) ---------------- */
/* a contient les valeurs de depart ; renvoie 1 si l'utilisateur valide (a est alors mis a jour). */
static int dialogue_activite(const char *titre_fen, Activite *a) {
    GtkWidget *dlg = gtk_dialog_new_with_buttons(titre_fen, GTK_WINDOW(fen), GTK_DIALOG_MODAL,
                                                 "Annuler", GTK_RESPONSE_CANCEL,
                                                 "Valider", GTK_RESPONSE_OK, NULL);
    GtkWidget *grille = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grille), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grille), 12);
    gtk_container_set_border_width(GTK_CONTAINER(grille), 14);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dlg))), grille);

    GtkWidget *w_type = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w_type), "Tâche");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w_type), "Rendez-vous");
    gtk_combo_box_set_active(GTK_COMBO_BOX(w_type), a->type);

    GtkWidget *w_titre = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(w_titre), TITRE_MAX - 1);
    texte_valide(w_titre, a->titre);

    GtkWidget *w_desc = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(w_desc), DESC_MAX - 1);
    texte_valide(w_desc, a->desc);

    GtkWidget *w_cal = gtk_calendar_new();
    gtk_calendar_select_month(GTK_CALENDAR(w_cal), a->mois - 1, a->annee);
    gtk_calendar_select_day(GTK_CALENDAR(w_cal), a->jour);

    GtkWidget *w_h = gtk_spin_button_new_with_range(0, 23, 1);
    GtkWidget *w_mi = gtk_spin_button_new_with_range(0, 59, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(w_h), a->heure);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(w_mi), a->minute);
    GtkWidget *boite_h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_pack_start(GTK_BOX(boite_h), w_h, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(boite_h), gtk_label_new(":"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(boite_h), w_mi, FALSE, FALSE, 0);

    GtkWidget *w_duree = gtk_spin_button_new_with_range(0, 1440, 5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(w_duree), a->duree);

    GtkWidget *w_prio = gtk_combo_box_text_new();
    for (int i = 1; i <= 3; i++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(w_prio), LIB_PRIO[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(w_prio), a->priorite - 1);

    ligne_grille(grille, 0, "Type", w_type);
    ligne_grille(grille, 1, "Titre", w_titre);
    ligne_grille(grille, 2, "Description", w_desc);
    ligne_grille(grille, 3, "Date", w_cal);
    ligne_grille(grille, 4, "Heure", boite_h);
    ligne_grille(grille, 5, "Durée (min, 0 = ponctuelle)", w_duree);
    ligne_grille(grille, 6, "Priorité", w_prio);
    gtk_widget_show_all(dlg);

    int ok = 0;
    while (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        Activite t = *a;
        guint an, mo, jo;
        t.suivant = NULL;
        t.type = (TypeActivite)gtk_combo_box_get_active(GTK_COMBO_BOX(w_type));
        snprintf(t.titre, sizeof t.titre, "%s", gtk_entry_get_text(GTK_ENTRY(w_titre)));
        snprintf(t.desc, sizeof t.desc, "%s", gtk_entry_get_text(GTK_ENTRY(w_desc)));
        couper_utf8(t.titre);
        couper_utf8(t.desc);
        nettoyer(t.titre);
        nettoyer(t.desc);
        for (char *p = t.titre; *p; p++) if (*p == '|') *p = '/';    /* '|' = separateur du fichier */
        for (char *p = t.desc; *p; p++) if (*p == '|') *p = '/';
        gtk_calendar_get_date(GTK_CALENDAR(w_cal), &an, &mo, &jo);
        t.annee = (int)an; t.mois = (int)mo + 1; t.jour = (int)jo;
        t.heure = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w_h));
        t.minute = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w_mi));
        t.duree = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(w_duree));
        t.priorite = gtk_combo_box_get_active(GTK_COMBO_BOX(w_prio)) + 1;

        if (!t.titre[0]) { info_gui(dlg, GTK_MESSAGE_WARNING, "Le titre est obligatoire."); continue; }
        if (!date_valide(t.jour, t.mois, t.annee)) {
            info_gui(dlg, GTK_MESSAGE_WARNING, "Date invalide (entre 1970 et 2200).");
            continue;
        }
        if (t.type == RDV && t.duree < 1) {
            info_gui(dlg, GTK_MESSAGE_WARNING, "Un rendez-vous doit durer au moins 1 minute.");
            continue;
        }
        *a = t;
        ok = 1;
        break;
    }
    gtk_widget_destroy(dlg);
    return ok;
}

/* ---------------- remplissage de la liste ---------------- */
static void ajouter_ligne(const Activite *a, long now) {
    char id[16], date[16], heure[8], duree[16];
    snprintf(id, sizeof id, "%d", a->id);
    snprintf(date, sizeof date, "%02d/%02d/%04d", a->jour, a->mois, a->annee);
    snprintf(heure, sizeof heure, "%02d:%02d", a->heure, a->minute);
    if (a->duree > 0) snprintf(duree, sizeof duree, "%d min", a->duree); else strcpy(duree, "-");
    static const char *couleur_etat[] = { "#2e86de", "#e67e22", "#1e9e5a", "#95a5a6" };
    static const char *fond_prio[] = { "", "#ffb3ba", "#ffe0a3", "#baf0c8" };
    const char *couleur = en_retard(a, now) ? "#e11d48" : couleur_etat[a->etat];
    char *titre = g_utf8_make_valid(a->titre, -1);
    char *desc = g_utf8_make_valid(a->desc, -1);
    GtkTreeIter it;
    gtk_list_store_append(store, &it);
    gtk_list_store_set(store, &it, COL_ID, id, COL_TYPE, LIB_TYPE[a->type], COL_DATE, date,
                       COL_HEURE, heure, COL_DUREE, duree, COL_PRIO, LIB_PRIO[a->priorite],
                       COL_ETAT, LIB_ETAT[a->etat], COL_TITRE, titre, COL_DESC, desc,
                       COL_COULEUR, couleur, COL_FONDPRIO, fond_prio[a->priorite], -1);
    g_free(titre);
    g_free(desc);
}

static int mot_ok(const Activite *a, const char *mot) {
    return !mot[0] || contient_ci(a->titre, mot) || contient_ci(a->desc, mot);
}

static void rafraichir(void) {
    long now = maintenant();
    const char *mot = gtk_entry_get_text(GTK_ENTRY(champ_recherche));
    int n = 0;
    gtk_list_store_clear(store);

    if (filtre == F_RAPPELS) {                       /* FILE : la plus proche echeance sort en premier */
        if (!reconstruire_rappels()) {
            info_gui(fen, GTK_MESSAGE_ERROR, MSG_MEMOIRE);
        } else {
            Activite a;
            while (rappels.tete && cle(&rappels.tete->a) - now <= 48 * 60L) {
                defiler(&rappels, &a);
                if (mot_ok(&a, mot)) { ajouter_ligne(&a, now); n++; }
            }
            vider_file(&rappels);
        }
    } else {
        int j, m, an;
        date_du_jour(&j, &m, &an);
        long auj = jours_depuis_epoque(an, m, j), debut = LONG_MIN, fin = LONG_MAX;
        switch (filtre) {
        case F_AUJ: debut = auj * 1440; fin = (auj + 1) * 1440; break;
        case F_7J:  debut = auj * 1440; fin = (auj + 7) * 1440; break;
        case F_MOIS: {
            int m2 = m == 12 ? 1 : m + 1, a2 = m == 12 ? an + 1 : an;
            debut = jours_depuis_epoque(an, m, 1) * 1440;
            fin = jours_depuis_epoque(a2, m2, 1) * 1440;
            break;
        }
        case F_INTERVALLE: debut = f_debut; fin = f_fin; break;
        default: break;
        }
        for (Activite *p = agenda; p; p = p->suivant) {
            long k = cle(p);
            if (k < debut || k >= fin) continue;
            if (filtre == F_RETARD && !en_retard(p, now)) continue;
            if (filtre == F_CONFLIT && !en_conflit(p)) continue;
            if (!mot_ok(p, mot)) continue;
            ajouter_ligne(p, now);
            n++;
        }
    }

    char t[32], buf[256];
    texte_cle(now, t, sizeof t);
    snprintf(buf, sizeof buf, "%s   |   %d affichée(s)   |   %d en retard   |   %d conflit(s)", t, n,
             compter_retards(), compter_conflits());
    gtk_label_set_text(GTK_LABEL(lbl_statut), buf);
}

static int id_selectionne(void) {
    GtkTreeModel *model;
    GtkTreeIter it;
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(tree));
    if (!gtk_tree_selection_get_selected(sel, &model, &it)) return 0;
    char *txt;
    gtk_tree_model_get(model, &it, COL_ID, &txt, -1);
    int id = atoi(txt);
    g_free(txt);
    return id;
}

static int selection_ou_message(void) {
    int id = id_selectionne();
    if (!id) info_gui(fen, GTK_MESSAGE_INFO, "Sélectionnez d'abord une activité dans la liste.");
    return id;
}

/* ---------------- actions des boutons ---------------- */
static void on_ajouter(CB_PARAMS) {
    Activite a;
    char msg[600];
    memset(&a, 0, sizeof a);
    a.type = TACHE; a.heure = 9; a.priorite = 2; a.etat = A_FAIRE;
    date_du_jour(&a.jour, &a.mois, &a.annee);
    for (;;) {
        if (!dialogue_activite("Nouvelle activité", &a)) return;
        int r = core_ajouter(&a, 0, msg, sizeof msg);
        if (r == RES_CONFLIT) {
            if (!confirmer_gui("Conflit de planification. Ajouter quand même ?", msg)) continue;
            r = core_ajouter(&a, 1, msg, sizeof msg);
        }
        if (r == RES_OK) break;
        info_gui(fen, GTK_MESSAGE_WARNING, msg);     /* on rouvre le formulaire avec les memes valeurs */
    }
    rafraichir();
}

static void on_modifier(CB_PARAMS) {
    int id = selection_ou_message();
    if (!id) return;
    Activite *p = chercher(id);
    if (!p) return;
    if (!actif(p)) {
        info_gui(fen, GTK_MESSAGE_WARNING, "Une activité terminée ou annulée ne peut pas être modifiée.\n"
                                           "Rouvrez-la d'abord (bouton « Changer l'état »).");
        return;
    }
    Activite a = *p;
    char msg[600];
    a.suivant = NULL;
    for (;;) {
        if (!dialogue_activite("Modifier l'activité", &a)) return;
        int r = core_modifier(id, &a, 0, msg, sizeof msg);
        if (r == RES_CONFLIT) {
            if (!confirmer_gui("Conflit de planification. Modifier quand même ?", msg)) continue;
            r = core_modifier(id, &a, 1, msg, sizeof msg);
        }
        if (r == RES_OK || r == RES_RIEN) break;
        info_gui(fen, GTK_MESSAGE_WARNING, msg);
    }
    rafraichir();
}

static void on_ligne_activee(GtkTreeView *tv G_GNUC_UNUSED, GtkTreePath *chemin G_GNUC_UNUSED,
                             GtkTreeViewColumn *col G_GNUC_UNUSED, gpointer d G_GNUC_UNUSED) {
    on_modifier(NULL, NULL);                         /* double-clic = modifier */
}

static void on_supprimer(CB_PARAMS) {
    int id = selection_ou_message();
    char msg[300];
    if (!id) return;
    if (!confirmer_gui("Confirmer la suppression ?", "Vous pourrez l'annuler avec « Annuler dernière opération ».")) return;
    int r = core_supprimer(id, msg, sizeof msg);
    if (r != RES_OK) info_gui(fen, GTK_MESSAGE_WARNING, msg);
    rafraichir();
}

static void on_etat(CB_PARAMS) {
    int id = selection_ou_message();
    if (!id) return;
    Activite *p = chercher(id);
    if (!p) return;

    GtkWidget *dlg = gtk_dialog_new_with_buttons("Changer l'état", GTK_WINDOW(fen), GTK_DIALOG_MODAL,
                                                 "Annuler", GTK_RESPONSE_CANCEL,
                                                 "Valider", GTK_RESPONSE_OK, NULL);
    GtkWidget *zone = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    GtkWidget *combo = gtk_combo_box_text_new();
    for (int i = 0; i < 4; i++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), LIB_ETAT[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(combo), p->etat);
    gtk_container_set_border_width(GTK_CONTAINER(zone), 14);
    gtk_box_pack_start(GTK_BOX(zone), combo, TRUE, TRUE, 0);
    gtk_widget_show_all(dlg);
    int rep = gtk_dialog_run(GTK_DIALOG(dlg));
    int choix = gtk_combo_box_get_active(GTK_COMBO_BOX(combo));
    gtk_widget_destroy(dlg);
    if (rep != GTK_RESPONSE_OK || choix < 0) return;

    char msg[300];
    int r = core_changer_etat(id, (Etat)choix, msg, sizeof msg);
    if (r != RES_OK) info_gui(fen, r == RES_RIEN ? GTK_MESSAGE_INFO : GTK_MESSAGE_WARNING, msg);
    rafraichir();
}

static void on_annuler(CB_PARAMS) {
    char msg[300];
    int r = core_annuler(msg, sizeof msg);
    if (r != RES_OK) info_gui(fen, r == RES_RIEN ? GTK_MESSAGE_INFO : GTK_MESSAGE_WARNING, msg);
    rafraichir();
}

static void on_avancement(CB_PARAMS) {
    int cpt[4] = { 0, 0, 0, 0 }, total = 0, taches = 0, rdvs = 0;
    for (Activite *p = agenda; p; p = p->suivant) {
        cpt[p->etat]++; total++;
        if (p->type == TACHE) taches++; else rdvs++;
    }
    int utiles = total - cpt[ANNULE];
    char txt[600], barre[64];
    snprintf(txt, sizeof txt,
             "Total : %d activité(s)  (%d tâche(s), %d rendez-vous)\n\n"
             "%s : %d\n%s : %d\n%s : %d\n%s : %d\n\nEn retard : %d     Conflits : %d",
             total, taches, rdvs, LIB_ETAT[0], cpt[0], LIB_ETAT[1], cpt[1], LIB_ETAT[2], cpt[2],
             LIB_ETAT[3], cpt[3], compter_retards(), compter_conflits());
    if (utiles > 0)
        snprintf(barre, sizeof barre, "Avancement : %d %% (%d terminée(s) sur %d)",
                 cpt[TERMINE] * 100 / utiles, cpt[TERMINE], utiles);
    else
        snprintf(barre, sizeof barre, "Avancement : -");

    GtkWidget *dlg = gtk_dialog_new_with_buttons("Suivi de l'avancement", GTK_WINDOW(fen), GTK_DIALOG_MODAL,
                                                 "Fermer", GTK_RESPONSE_CLOSE, NULL);
    GtkWidget *zone = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
    gtk_container_set_border_width(GTK_CONTAINER(zone), 14);
    gtk_box_set_spacing(GTK_BOX(zone), 12);
    GtkWidget *lbl = gtk_label_new(txt);
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    GtkWidget *pb = gtk_progress_bar_new();
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(pb), utiles > 0 ? (double)cpt[TERMINE] / utiles : 0.0);
    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(pb), TRUE);
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(pb), barre);
    gtk_box_pack_start(GTK_BOX(zone), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(zone), pb, FALSE, FALSE, 0);
    gtk_widget_show_all(dlg);
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

/* ---------------- filtres de consultation ---------------- */
static int dialogue_intervalle(void) {
    GtkWidget *dlg = gtk_dialog_new_with_buttons("Intervalle de dates", GTK_WINDOW(fen), GTK_DIALOG_MODAL,
                                                 "Annuler", GTK_RESPONSE_CANCEL,
                                                 "Valider", GTK_RESPONSE_OK, NULL);
    GtkWidget *grille = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grille), 16);
    gtk_grid_set_row_spacing(GTK_GRID(grille), 6);
    gtk_container_set_border_width(GTK_CONTAINER(grille), 14);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dlg))), grille);
    GtkWidget *c1 = gtk_calendar_new(), *c2 = gtk_calendar_new();
    gtk_grid_attach(GTK_GRID(grille), gtk_label_new("Du"), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grille), gtk_label_new("Au (inclus)"), 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grille), c1, 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grille), c2, 1, 1, 1, 1);
    gtk_widget_show_all(dlg);

    int ok = 0;
    while (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_OK) {
        guint a1, m1, j1, a2, m2, j2;
        gtk_calendar_get_date(GTK_CALENDAR(c1), &a1, &m1, &j1);
        gtk_calendar_get_date(GTK_CALENDAR(c2), &a2, &m2, &j2);
        long d1 = jours_depuis_epoque((int)a1, (int)m1 + 1, (int)j1);
        long d2 = jours_depuis_epoque((int)a2, (int)m2 + 1, (int)j2);
        if (d2 < d1) {
            info_gui(dlg, GTK_MESSAGE_WARNING, "La date de fin précède la date de début.");
            continue;
        }
        f_debut = d1 * 1440;
        f_fin = (d2 + 1) * 1440;
        ok = 1;
        break;
    }
    gtk_widget_destroy(dlg);
    return ok;
}

static void on_filtre(CB_PARAMS) {
    if (reset_combo) return;
    int nouveau = gtk_combo_box_get_active(GTK_COMBO_BOX(combo_filtre));
    if (nouveau < 0) return;
    if (nouveau == F_INTERVALLE && !dialogue_intervalle()) {   /* annule : on revient au filtre precedent */
        reset_combo = 1;
        gtk_combo_box_set_active(GTK_COMBO_BOX(combo_filtre), filtre);
        reset_combo = 0;
        return;
    }
    filtre = nouveau;
    rafraichir();
}

static void on_recherche(CB_PARAMS) { rafraichir(); }

/* ---------------- menu "Plus" ---------------- */
static void on_demo(CB_PARAMS) {
    char msg[400];
    int r = core_demo(msg, sizeof msg);
    info_gui(fen, r == RES_OK ? GTK_MESSAGE_INFO : GTK_MESSAGE_WARNING, msg);
    rafraichir();
}

static void on_supprimer_demo(CB_PARAMS) {
    int n = compter_demo();
    char msg[300];
    if (n == 0) { info_gui(fen, GTK_MESSAGE_INFO, "Aucune activité de la démo dans l'agenda."); return; }
    snprintf(msg, sizeof msg, "%d activité(s) venant de la démo seront supprimées (même modifiées).\n"
                              "Vos autres activités ne sont pas touchées.", n);
    if (!confirmer_gui("Supprimer la démo ?", msg)) return;
    n = core_supprimer_demo();
    snprintf(msg, sizeof msg, "Démo supprimée : %d activité(s) retirée(s).", n);
    info_gui(fen, GTK_MESSAGE_INFO, msg);
    rafraichir();
}

static void on_reinitialiser(CB_PARAMS) {
    if (!agenda) { info_gui(fen, GTK_MESSAGE_INFO, "L'agenda est déjà vide."); return; }
    if (!confirmer_gui("Réinitialiser l'agenda ?",
                       "Toutes les activités seront supprimées définitivement,\n"
                       "et l'historique d'annulation sera effacé.")) return;
    core_reinitialiser();
    rafraichir();
}

/* ---------------- construction de la fenetre ---------------- */
static void ajouter_bouton(GtkWidget *boite, const char *texte, GCallback cb, const char *classe) {
    GtkWidget *b = gtk_button_new_with_label(texte);
    gtk_style_context_add_class(gtk_widget_get_style_context(b), classe);
    g_signal_connect(b, "clicked", cb, NULL);
    gtk_box_pack_start(GTK_BOX(boite), b, FALSE, FALSE, 0);
}

static void ajouter_item(GtkWidget *menu, const char *texte, GCallback cb) {
    GtkWidget *it = gtk_menu_item_new_with_label(texte);
    g_signal_connect(it, "activate", cb, NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
}


/* ---------------- theme colore (CSS GTK) ---------------- */
static void appliquer_style(void) {
    const char *css =
        "* { font-family: 'Segoe UI', 'Cantarell', sans-serif; }"
        "window { background-color: #f6f3ff; }"
        "dialog, messagedialog { background-color: #f6f3ff; }"
        ".entete { background-image: linear-gradient(120deg, #7f00ff, #e100ff 55%, #ff6a88);"
        "          border-radius: 18px; padding: 16px 24px; }"
        ".entete-titre { color: white; font-size: 26px; font-weight: 800; }"
        ".entete-sous { color: rgba(255,255,255,0.9); font-size: 13px; }"
        "button { border-radius: 12px; padding: 7px 16px; font-weight: 700; border: none;"
        "         text-shadow: none; color: white; box-shadow: 0 2px 4px rgba(0,0,0,0.18); }"
        "button:hover { box-shadow: 0 4px 10px rgba(0,0,0,0.30); }"
        "button.suggested-action { background-image: linear-gradient(135deg, #11998e, #38ef7d); }"
        "button.destructive-action { background-image: linear-gradient(135deg, #f5576c, #ff8a5c); }"
        "button.btn-bleu { background-image: linear-gradient(135deg, #2193b0, #6dd5ed); }"
        "button.btn-orange { background-image: linear-gradient(135deg, #f7971e, #ffd200); color: #3d2b00; }"
        "button.btn-violet { background-image: linear-gradient(135deg, #8e2de2, #c471ed); }"
        "button.btn-turquoise { background-image: linear-gradient(135deg, #0ba360, #3cba92); }"
        "entry { border-radius: 12px; padding: 6px 10px; background: white; color: #333; }"
        "combobox button { background-image: none; background-color: white; color: #5b2a86;"
        "                  box-shadow: none; border: 1px solid #d6c8f5; }"
        "treeview { font-size: 14px; background-color: white; }"
        "treeview:selected { background-color: #7f00ff; color: white; }"
        "treeview header button { background-image: linear-gradient(135deg, #7f00ff, #4a00e0);"
        "                         color: white; border-radius: 0; box-shadow: none; padding: 8px 10px; }"
        "scrolledwindow { border-radius: 14px; border: 2px solid #d6c8f5; }"
        ".statut { background-image: linear-gradient(90deg, #ede7ff, #ffe7f3); color: #4a1a8c;"
        "          border-radius: 12px; padding: 8px 14px; font-weight: 700; }"
        ".legende { color: #6b5b8a; font-size: 12px; }";
    GtkCssProvider *prov = gtk_css_provider_new();
    gtk_css_provider_load_from_data(prov, css, -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(prov),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(prov);
}

static GtkWidget *etiquette_style(const char *texte, const char *classe) {
    GtkWidget *l = gtk_label_new(texte);
    gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(l), classe);
    return l;
}

int main(int argc, char **argv) {
    gtk_init(&argc, &argv);
    if (argc > 1 && argv[1][0]) fichier = argv[1];   /* ./assistant_gui autre.txt */
    charger();
    appliquer_style();

    fen = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(fen), "Assistant personnel — tâches et rendez-vous");
    gtk_window_set_default_size(GTK_WINDOW(fen), 1050, 560);
    g_signal_connect(fen, "destroy", G_CALLBACK(gtk_main_quit), NULL);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 10);
    gtk_container_add(GTK_CONTAINER(fen), vbox);

    /* banniere */
    GtkWidget *entete = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_style_context_add_class(gtk_widget_get_style_context(entete), "entete");
    gtk_box_pack_start(GTK_BOX(entete), etiquette_style("Assistant personnel", "entete-titre"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(entete), etiquette_style("Vos tâches et rendez-vous, en couleur", "entete-sous"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), entete, FALSE, FALSE, 0);

    /* ligne 1 : boutons d'action */
    GtkWidget *barre = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_pack_start(GTK_BOX(vbox), barre, FALSE, FALSE, 0);
    ajouter_bouton(barre, "Ajouter", G_CALLBACK(on_ajouter), "suggested-action");
    ajouter_bouton(barre, "Modifier", G_CALLBACK(on_modifier), "btn-bleu");
    ajouter_bouton(barre, "Supprimer", G_CALLBACK(on_supprimer), "destructive-action");
    ajouter_bouton(barre, "Changer l'état", G_CALLBACK(on_etat), "btn-orange");
    ajouter_bouton(barre, "Annuler dernière opération", G_CALLBACK(on_annuler), "btn-violet");
    ajouter_bouton(barre, "Avancement", G_CALLBACK(on_avancement), "btn-turquoise");

    GtkWidget *menu_btn = gtk_menu_button_new();
    gtk_button_set_label(GTK_BUTTON(menu_btn), "Plus ▾");
    GtkWidget *menu = gtk_menu_new();
    ajouter_item(menu, "Charger la démo (demo.txt)", G_CALLBACK(on_demo));
    ajouter_item(menu, "Supprimer la démo", G_CALLBACK(on_supprimer_demo));
    ajouter_item(menu, "Réinitialiser l'agenda", G_CALLBACK(on_reinitialiser));
    gtk_widget_show_all(menu);
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(menu_btn), menu);
    gtk_box_pack_end(GTK_BOX(barre), menu_btn, FALSE, FALSE, 0);

    /* ligne 2 : filtre par période + recherche */
    GtkWidget *ligne2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(vbox), ligne2, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ligne2), gtk_label_new("Afficher :"), FALSE, FALSE, 0);
    combo_filtre = gtk_combo_box_text_new();
    const char *filtres[] = { "Tout l'agenda", "Aujourd'hui", "7 prochains jours", "Ce mois-ci",
                              "Intervalle de dates…", "En retard", "En conflit", "Rappels (48 h)" };
    for (int i = 0; i < 8; i++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo_filtre), filtres[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(combo_filtre), 0);
    g_signal_connect(combo_filtre, "changed", G_CALLBACK(on_filtre), NULL);
    gtk_box_pack_start(GTK_BOX(ligne2), combo_filtre, FALSE, FALSE, 0);
    champ_recherche = gtk_search_entry_new();
    gtk_widget_set_hexpand(champ_recherche, TRUE);
    g_signal_connect(champ_recherche, "search-changed", G_CALLBACK(on_recherche), NULL);
    gtk_box_pack_start(GTK_BOX(ligne2), champ_recherche, TRUE, TRUE, 0);

    /* liste des activités */
    store = gtk_list_store_new(NB_COL, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                               G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                               G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    tree = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);                           /* la vue garde sa propre reference */
    gtk_tree_view_set_grid_lines(GTK_TREE_VIEW(tree), GTK_TREE_VIEW_GRID_LINES_HORIZONTAL);
    const char *titres[] = { "ID", "Type", "Date", "Heure", "Durée", "Priorité", "État", "Titre", "Description" };
    for (int i = 0; i < 9; i++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        GtkTreeViewColumn *c;
        g_object_set(r, "ypad", 7, "xpad", 8, NULL);
        if (i == COL_PRIO) {                         /* pastille de priorite : fond colore, texte centre */
            g_object_set(r, "foreground", "#1b2631", "xalign", 0.5, NULL);
            c = gtk_tree_view_column_new_with_attributes(titres[i], r, "text", i,
                                                         "background", COL_FONDPRIO, NULL);
        } else {                                     /* texte colore selon l'etat / retard */
            c = gtk_tree_view_column_new_with_attributes(titres[i], r, "text", i,
                                                         "foreground", COL_COULEUR, NULL);
        }
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tree), c);
    }
    g_signal_connect(tree, "row-activated", G_CALLBACK(on_ligne_activee), NULL);
    GtkWidget *defil = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(defil), tree);
    gtk_box_pack_start(GTK_BOX(vbox), defil, TRUE, TRUE, 0);

    /* barre d'état */
    lbl_statut = etiquette_style("", "statut");
    gtk_box_pack_start(GTK_BOX(vbox), lbl_statut, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox),
        etiquette_style("Couleurs : bleu = à faire · orange = en cours · vert = terminé · gris = annulé · "
                        "rouge = en retard   |   Priorité : rouge = haute, jaune = moyenne, vert = basse", "legende"),
        FALSE, FALSE, 0);

    rafraichir();
    gtk_widget_show_all(fen);
    gtk_main();

    sauvegarder();
    liberer_agenda();
    vider_pile();
    vider_file(&rappels);
    return 0;
}
